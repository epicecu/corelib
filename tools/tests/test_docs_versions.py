import json
import sys
from pathlib import Path
import tempfile
import unittest
from unittest import mock


sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from docs_versions import (  # noqa: E402
    ReleaseConsistencyError,
    Version,
    build_versioned_site,
    normalise_project_base,
    normalise_site_origin,
    output_path,
    parse_stable_tag,
    release_consistency_errors,
    select_compatible_versions,
    select_latest_patch,
    validate_release,
    verify_release_site,
    version_entries,
)


class DocumentationVersionsTest(unittest.TestCase):
    @staticmethod
    def release_files(version: str = "1.2.3") -> dict[str, str]:
        return {
            "CMakeLists.txt": f"project(corelib VERSION {version} LANGUAGES C CXX)\n",
            "library.properties": f"name=Corelib\nversion={version}\n",
            "package.json": json.dumps({"version": version}),
            "package-lock.json": json.dumps(
                {"version": version, "packages": {"": {"version": version}}}
            ),
            "CHANGELOG.md": f"# Changelog\n\n## {version}\n\n- Release.\n",
            "docs/.vitepress/config.mts": "export default {}\n",
            "tools/docs_versions.py": "# release documentation builder\n",
        }

    def test_parses_only_numeric_stable_semver_tags(self) -> None:
        self.assertEqual(parse_stable_tag("1.2.3"), Version(1, 2, 3, "1.2.3"))
        for tag in ("v1.2.3", "1.2", "1.2.3-beta.1", "01.2.3", "update1"):
            self.assertIsNone(parse_stable_tag(tag))

    def test_retains_latest_patch_for_each_minor_line(self) -> None:
        selected = select_latest_patch(
            ["1.2.4", "1.2.5", "1.3.0", "2.0.0", "2.0.1", "update1"]
        )
        self.assertEqual(
            [version.tag for version in selected], ["2.0.1", "1.3.0", "1.2.5"]
        )

    def test_sorts_versions_numerically(self) -> None:
        selected = select_latest_patch(["1.9.9", "1.10.0", "10.0.0", "2.0.0"])
        self.assertEqual(
            [version.tag for version in selected],
            ["10.0.0", "2.0.0", "1.10.0", "1.9.9"],
        )

    def test_excludes_versions_without_the_documentation_toolchain(self) -> None:
        compatible = select_compatible_versions(
            ["0.3.0", "1.0.0", "1.0.1"], lambda tag: tag == "1.0.0"
        )
        self.assertEqual([version.tag for version in compatible], ["1.0.0"])

    def test_accepts_consistent_release_metadata(self) -> None:
        self.assertEqual(
            release_consistency_errors("1.2.3", self.release_files()), []
        )

    def test_reports_missing_documentation_inputs(self) -> None:
        files = self.release_files()
        del files["docs/.vitepress/config.mts"]
        errors = release_consistency_errors("1.2.3", files)
        self.assertIn(
            "docs/.vitepress/config.mts is missing from tag 1.2.3.", errors
        )

    def test_reports_every_mismatched_release_version(self) -> None:
        errors = release_consistency_errors("1.2.4", self.release_files("1.2.3"))
        self.assertEqual(
            sum("update it to 1.2.4 before tagging" in error for error in errors),
            5,
        )

    def test_reports_missing_changelog_entry(self) -> None:
        files = self.release_files()
        files["CHANGELOG.md"] = "# Changelog\n"
        errors = release_consistency_errors("1.2.3", files)
        self.assertIn(
            "CHANGELOG.md is missing a '## 1.2.3' release entry.", errors
        )

    def test_requires_candidate_tag_in_version_discovery(self) -> None:
        with (
            mock.patch("docs_versions.tag_exists", return_value=True),
            mock.patch(
                "docs_versions.tag_file_contents", return_value=self.release_files()
            ),
            mock.patch("docs_versions.discover_versions", return_value=[]),
        ):
            with self.assertRaisesRegex(
                ReleaseConsistencyError,
                "not selected by the documentation version manifest",
            ):
                validate_release(Path("."), "1.2.3")

    def test_validates_release_candidate(self) -> None:
        release = Version(1, 2, 3, "1.2.3")
        with (
            mock.patch("docs_versions.tag_exists", return_value=True),
            mock.patch(
                "docs_versions.tag_file_contents", return_value=self.release_files()
            ),
            mock.patch("docs_versions.discover_versions", return_value=[release]),
        ):
            self.assertEqual(validate_release(Path("."), "1.2.3"), release)

    def test_builds_latest_and_release_urls(self) -> None:
        entries = version_entries(
            [Version(1, 2, 5, "1.2.5")],
            "https://epicecu.github.io",
            normalise_project_base("corelib"),
        )
        self.assertEqual(
            entries,
            [
                {"label": "Latest", "url": "https://epicecu.github.io/corelib/"},
                {
                    "label": "1.2.5",
                    "url": "https://epicecu.github.io/corelib/1.2.5/",
                },
            ],
        )

    def test_validates_origins_and_output_paths(self) -> None:
        self.assertEqual(normalise_site_origin("https://example.com/"), "https://example.com")
        with self.assertRaises(ValueError):
            normalise_site_origin("example.com")
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            self.assertEqual(output_path(root, "build/docs/site"), root / "build/docs/site")
            for unsafe in ("build", "docs/site"):
                with self.assertRaises(ValueError):
                    output_path(root, unsafe)

    def test_assembles_latest_and_each_selected_version(self) -> None:
        versions = [Version(2, 0, 1, "2.0.1"), Version(1, 2, 5, "1.2.5")]
        builds: list[tuple[str, str, str]] = []

        def fake_build(
            checkout: Path,
            output: Path,
            base: str,
            label: str,
            source_ref: str,
            entries: object,
        ) -> None:
            del checkout, entries
            output.mkdir(parents=True, exist_ok=True)
            (output / "index.html").write_text(label, encoding="utf-8")
            builds.append((base, label, source_ref))

        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            output = root / "build" / "docs" / "site"
            stale = output / "1.2.4" / "index.html"
            stale.parent.mkdir(parents=True)
            stale.write_text("stale", encoding="utf-8")
            with (
                mock.patch("docs_versions.discover_versions", return_value=versions),
                mock.patch("docs_versions.build_checkout", side_effect=fake_build),
                mock.patch("docs_versions.run"),
            ):
                selected = build_versioned_site(
                    root, output, "https://epicecu.github.io", "/corelib/"
                )

            self.assertEqual(selected, versions)
            self.assertFalse(stale.exists())
            self.assertEqual(
                builds,
                [
                    ("/corelib/", "Latest", "main"),
                    ("/corelib/2.0.1/", "2.0.1", "2.0.1"),
                    ("/corelib/1.2.5/", "1.2.5", "1.2.5"),
                ],
            )
            manifest = json.loads((output / "versions.json").read_text())
            self.assertEqual(
                [entry["label"] for entry in manifest],
                ["Latest", "2.0.1", "1.2.5"],
            )

    def test_verifies_release_in_built_site_and_manifest(self) -> None:
        release = Version(1, 2, 3, "1.2.3")
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary)
            release_index = output / release.tag / "index.html"
            release_index.parent.mkdir(parents=True)
            release_index.write_text("release", encoding="utf-8")
            (output / "versions.json").write_text(
                json.dumps([{"label": release.tag, "url": "/1.2.3/"}]),
                encoding="utf-8",
            )
            verify_release_site(output, release, [release])

            (output / "versions.json").write_text("[]", encoding="utf-8")
            with self.assertRaisesRegex(
                ReleaseConsistencyError, "does not include release 1.2.3"
            ):
                verify_release_site(output, release, [release])


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
"""Discover and assemble versioned VitePress documentation."""

from __future__ import annotations

import argparse
import json
import os
from dataclasses import dataclass
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from typing import Callable, Iterable, Mapping, Sequence


STABLE_TAG = re.compile(r"^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$")
VERSIONED_DOCS_FILES = (
    "docs/.vitepress/config.mts",
    "package-lock.json",
    "tools/docs_versions.py",
)
RELEASE_FILES = (
    "CMakeLists.txt",
    "library.properties",
    "package.json",
    "CHANGELOG.md",
    *VERSIONED_DOCS_FILES,
)


@dataclass(frozen=True, order=True)
class Version:
    major: int
    minor: int
    patch: int
    tag: str


class ReleaseConsistencyError(RuntimeError):
    """Report a release tag that cannot publish stable documentation."""


def parse_stable_tag(tag: str) -> Version | None:
    """Parse the repository's numeric stable SemVer tag convention."""
    match = STABLE_TAG.fullmatch(tag)
    if match is None:
        return None
    return Version(*(int(component) for component in match.groups()), tag=tag)


def select_latest_patch(tags: Iterable[str]) -> list[Version]:
    """Retain the highest patch version for each major/minor release line."""
    selected: dict[tuple[int, int], Version] = {}
    for tag in tags:
        version = parse_stable_tag(tag)
        if version is None:
            continue
        key = (version.major, version.minor)
        if key not in selected or version.patch > selected[key].patch:
            selected[key] = version
    return sorted(selected.values(), reverse=True)


def select_compatible_versions(
    tags: Iterable[str], compatible: Callable[[str], bool]
) -> list[Version]:
    """Select retained versions that contain the documentation toolchain."""
    return select_latest_patch(tag for tag in tags if compatible(tag))


def run(
    command: Sequence[str],
    *,
    cwd: Path,
    env: dict[str, str] | None = None,
    capture_output: bool = False,
) -> subprocess.CompletedProcess[str]:
    """Run one checked documentation command."""
    return subprocess.run(
        command,
        cwd=cwd,
        env=env,
        check=True,
        text=True,
        capture_output=capture_output,
    )


def repository_root() -> Path:
    """Return the current Git repository root."""
    result = subprocess.run(
        ["git", "rev-parse", "--show-toplevel"],
        check=True,
        text=True,
        capture_output=True,
    )
    return Path(result.stdout.strip()).resolve()


def git_tags(root: Path) -> list[str]:
    """List repository tags."""
    result = run(["git", "tag", "--list"], cwd=root, capture_output=True)
    return [tag for tag in result.stdout.splitlines() if tag]


def tag_exists(root: Path, tag: str) -> bool:
    """Test whether a tag resolves to a commit."""
    result = subprocess.run(
        ["git", "rev-parse", "--verify", "--quiet", f"refs/tags/{tag}^{{commit}}"],
        cwd=root,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        check=False,
    )
    return result.returncode == 0


def tag_file_contents(root: Path, tag: str) -> dict[str, str]:
    """Read release metadata and documentation inputs from a tag."""
    files: dict[str, str] = {}
    for path in RELEASE_FILES:
        result = subprocess.run(
            ["git", "show", f"{tag}:{path}"],
            cwd=root,
            text=True,
            capture_output=True,
            check=False,
        )
        if result.returncode == 0:
            files[path] = result.stdout
    return files


def declared_release_versions(files: Mapping[str, str]) -> dict[str, str]:
    """Extract release versions from each supported package source."""
    versions: dict[str, str] = {}

    cmake = files.get("CMakeLists.txt")
    if cmake is not None:
        match = re.search(
            r"project\s*\(\s*corelib\s+VERSION\s+([^\s\)]+)", cmake, re.IGNORECASE
        )
        if match is not None:
            versions["CMakeLists.txt"] = match.group(1)

    arduino = files.get("library.properties")
    if arduino is not None:
        match = re.search(r"^version=(\S+)\s*$", arduino, re.MULTILINE)
        if match is not None:
            versions["library.properties"] = match.group(1)

    package_text = files.get("package.json")
    if package_text is not None:
        try:
            package = json.loads(package_text)
        except json.JSONDecodeError:
            package = None
        if isinstance(package, dict) and isinstance(package.get("version"), str):
            versions["package.json"] = package["version"]

    lock_text = files.get("package-lock.json")
    if lock_text is not None:
        try:
            package_lock = json.loads(lock_text)
        except json.JSONDecodeError:
            package_lock = None
        if isinstance(package_lock, dict):
            if isinstance(package_lock.get("version"), str):
                versions["package-lock.json"] = package_lock["version"]
            packages = package_lock.get("packages")
            root_package = packages.get("") if isinstance(packages, dict) else None
            if isinstance(root_package, dict) and isinstance(
                root_package.get("version"), str
            ):
                versions['package-lock.json packages[""]'] = root_package["version"]

    return versions


def release_consistency_errors(
    tag: str, files: Mapping[str, str]
) -> list[str]:
    """Return every release consistency problem for one numeric tag."""
    if parse_stable_tag(tag) is None:
        return [
            f"Tag {tag!r} is not a numeric semantic version such as 1.2.3."
        ]

    errors: list[str] = []
    for path in RELEASE_FILES:
        if path not in files:
            errors.append(f"{path} is missing from tag {tag}.")

    expected_sources = (
        "CMakeLists.txt",
        "library.properties",
        "package.json",
        "package-lock.json",
        'package-lock.json packages[""]',
    )
    versions = declared_release_versions(files)
    for source in expected_sources:
        actual = versions.get(source)
        if actual is None:
            errors.append(f"{source} does not declare a readable release version.")
        elif actual != tag:
            errors.append(
                f"{source} declares {actual}; update it to {tag} before tagging."
            )

    changelog = files.get("CHANGELOG.md", "")
    if re.search(rf"^##\s+{re.escape(tag)}\s*$", changelog, re.MULTILINE) is None:
        errors.append(f"CHANGELOG.md is missing a '## {tag}' release entry.")

    return errors


def validate_release(root: Path, tag: str) -> Version:
    """Validate a tagged release before versioned documentation is built."""
    version = parse_stable_tag(tag)
    if version is None:
        raise ReleaseConsistencyError(
            f"Corelib release tag {tag!r} must use numeric SemVer such as 1.2.3."
        )
    if not tag_exists(root, tag):
        raise ReleaseConsistencyError(
            f"Corelib release tag {tag} does not exist in this checkout. Fetch tags "
            "before running the release check."
        )

    errors = release_consistency_errors(tag, tag_file_contents(root, tag))
    discovered = {candidate.tag for candidate in discover_versions(root)}
    if tag not in discovered:
        errors.append(
            f"Tag {tag} is not selected by the documentation version manifest. "
            "Restore the required documentation inputs or use the latest patch tag "
            "for this release line."
        )
    if errors:
        details = "\n".join(f"- {error}" for error in errors)
        raise ReleaseConsistencyError(
            f"Corelib release tag {tag} failed consistency checks:\n{details}\n"
            "Correct the release files on a new commit and create a new numeric tag; "
            "do not move a published tag."
        )

    return version


def tag_contains(root: Path, tag: str, path: str) -> bool:
    """Test whether a tag contains a required path."""
    result = subprocess.run(
        ["git", "cat-file", "-e", f"{tag}:{path}"],
        cwd=root,
        text=True,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        check=False,
    )
    return result.returncode == 0


def compatible_tag(root: Path, tag: str) -> bool:
    """Test whether a tag can build versioned documentation."""
    return all(tag_contains(root, tag, path) for path in VERSIONED_DOCS_FILES)


def discover_versions(root: Path) -> list[Version]:
    """Discover retained, documentation-capable release versions."""
    return select_compatible_versions(
        git_tags(root), lambda tag: compatible_tag(root, tag)
    )


def normalise_project_base(value: str) -> str:
    """Normalise a VitePress project base path."""
    base = f"/{value.strip('/')}" if value.strip("/") else ""
    return f"{base}/"


def normalise_site_origin(value: str) -> str:
    """Validate and normalise a documentation site origin."""
    origin = value.rstrip("/")
    if not origin.startswith(("https://", "http://")):
        raise ValueError("site origin must start with https:// or http://")
    return origin


def output_path(root: Path, value: str) -> Path:
    """Resolve and validate a documentation output below build/."""
    output = (
        (root / value).resolve()
        if not Path(value).is_absolute()
        else Path(value).resolve()
    )
    build_root = (root / "build").resolve()
    try:
        relative = output.relative_to(build_root)
    except ValueError as error:
        raise ValueError(
            "documentation output must be beneath the repository build directory"
        ) from error
    if relative == Path("."):
        raise ValueError("documentation output cannot be the complete build directory")
    return output


def version_entries(
    versions: Sequence[Version], site_origin: str, project_base: str
) -> list[dict[str, str]]:
    """Build the version-selector entries."""
    root_url = f"{site_origin}{project_base}"
    entries = [{"label": "Latest", "url": root_url}]
    entries.extend(
        {"label": version.tag, "url": f"{root_url}{version.tag}/"}
        for version in versions
    )
    return entries


def build_checkout(
    checkout: Path,
    output: Path,
    base: str,
    label: str,
    source_ref: str,
    entries: Sequence[dict[str, str]],
) -> None:
    """Build documentation for one checkout."""
    environment = os.environ.copy()
    environment.update(
        {
            "CORELIB_DOCS_VERSION": label,
            "CORELIB_DOCS_SOURCE_REF": source_ref,
            "CORELIB_DOCS_VERSIONS": json.dumps(entries, separators=(",", ":")),
        }
    )
    run(
        [
            "task",
            "docs:build",
            f"DOCS_BASE={base}",
            f"DOCS_OUT_DIR={output}",
        ],
        cwd=checkout,
        env=environment,
    )


def build_versioned_site(
    root: Path, output: Path, site_origin: str, project_base: str
) -> list[Version]:
    """Build Latest and all retained stable documentation revisions."""
    versions = discover_versions(root)
    entries = version_entries(versions, site_origin, project_base)

    if output.exists():
        shutil.rmtree(output)
    output.mkdir(parents=True)

    build_checkout(root, output, project_base, "Latest", "main", entries)

    for version in versions:
        with tempfile.TemporaryDirectory(
            prefix=f"corelib-docs-{version.tag}-"
        ) as temporary:
            checkout = Path(temporary) / "source"
            run(
                ["git", "worktree", "add", "--detach", str(checkout), version.tag],
                cwd=root,
            )
            try:
                build_checkout(
                    checkout,
                    output / version.tag,
                    f"{project_base}{version.tag}/",
                    version.tag,
                    version.tag,
                    entries,
                )
            finally:
                run(
                    ["git", "worktree", "remove", "--force", str(checkout)],
                    cwd=root,
                )

    expected = [output / "index.html"]
    expected.extend(output / version.tag / "index.html" for version in versions)
    missing = [str(path) for path in expected if not path.is_file()]
    if missing:
        raise RuntimeError(f"documentation builds are missing: {', '.join(missing)}")

    (output / "versions.json").write_text(
        json.dumps(entries, indent=2) + "\n", encoding="utf-8"
    )
    return versions


def verify_release_site(
    output: Path, release: Version, versions: Sequence[Version]
) -> None:
    """Prove that a release is present in the generated documentation site."""
    selected = {version.tag for version in versions}
    if release.tag not in selected:
        raise ReleaseConsistencyError(
            f"Release {release.tag} was not selected for the documentation build."
        )

    release_index = output / release.tag / "index.html"
    if not release_index.is_file():
        raise ReleaseConsistencyError(
            f"Release documentation is missing: {release_index}"
        )

    manifest_path = output / "versions.json"
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (FileNotFoundError, json.JSONDecodeError) as error:
        raise ReleaseConsistencyError(
            f"Documentation version manifest is missing or invalid: {manifest_path}"
        ) from error
    labels = {
        entry.get("label")
        for entry in manifest
        if isinstance(entry, dict) and isinstance(entry.get("label"), str)
    }
    if release.tag not in labels:
        raise ReleaseConsistencyError(
            f"Documentation version manifest does not include release {release.tag}."
        )


def list_versions(root: Path) -> int:
    """Print deployable documentation revisions."""
    versions = discover_versions(root)
    if versions:
        print("Deployable documentation versions:")
        for version in versions:
            print(f"  {version.tag}")
    else:
        print("No compatible release tags; only Latest will be deployed.")
    return 0


def main() -> int:
    """Run the selected version-documentation command."""
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    subparsers.add_parser("list", help="List retained compatible release tags")
    check_parser = subparsers.add_parser(
        "check-release", help="Validate one numeric release tag"
    )
    check_parser.add_argument("--tag", default=os.environ.get("CORELIB_RELEASE_TAG"))
    build_parser = subparsers.add_parser("build", help="Build the versioned site")
    build_parser.add_argument("--output", default="build/docs/site")
    build_parser.add_argument(
        "--site-origin", default="https://epicecu.github.io"
    )
    build_parser.add_argument("--project-base", default="/corelib/")
    build_parser.add_argument(
        "--release-tag", default=os.environ.get("CORELIB_RELEASE_TAG")
    )
    arguments = parser.parse_args()

    root = repository_root()
    if arguments.command == "list":
        return list_versions(root)

    if arguments.command == "check-release":
        if not arguments.tag:
            parser.error(
                "check-release requires --tag or the CORELIB_RELEASE_TAG "
                "environment variable"
            )
        try:
            validate_release(root, arguments.tag)
        except ReleaseConsistencyError as error:
            print(error, file=sys.stderr)
            return 1
        print(f"Corelib release tag {arguments.tag} is consistent.")
        return 0

    output = output_path(root, arguments.output)
    site_origin = normalise_site_origin(arguments.site_origin)
    project_base = normalise_project_base(arguments.project_base)
    try:
        release = (
            validate_release(root, arguments.release_tag)
            if arguments.release_tag
            else None
        )
        versions = build_versioned_site(root, output, site_origin, project_base)
        if release is not None:
            verify_release_site(output, release, versions)
    except ReleaseConsistencyError as error:
        print(error, file=sys.stderr)
        return 1
    print(f"Built Latest and {len(versions)} retained release version(s) in {output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

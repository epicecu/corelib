#include "corelib/receipt.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

namespace {
using Bytes = std::vector<uint8_t>;
using Status = std::array<uint8_t, CORELIB_RECEIPT_STATUS_SIZE>;

// Observe provider boundaries independently of the SHA-256 provider a board uses.
struct Provider {
  Bytes bytes;
  uint8_t digest{0xa5};
  int begins{};
  int clears{};
  int fail{};

  corelib_receipt_hash_t callbacks() {
    return {this,
            [](void *opaque) {
              auto &self = *static_cast<Provider *>(opaque);
              ++self.begins;
              self.bytes.clear();
              return self.fail != 1;
            },
            [](void *opaque, const uint8_t *data, size_t size) {
              auto &self = *static_cast<Provider *>(opaque);
              self.bytes.insert(self.bytes.end(), data, data + size);
              return self.fail != 2;
            },
            [](void *opaque, uint8_t digest[32]) {
              auto &self = *static_cast<Provider *>(opaque);
              std::fill_n(digest, 32, self.digest);
              return self.fail != 3;
            },
            [](void *opaque) { ++static_cast<Provider *>(opaque)->clears; }};
  }
};

Bytes command(uint8_t code, uint8_t operation, uint8_t offset, uint8_t id = 1) {
  Bytes result{'P', 'F', 'W', '1', code, id};
  result.resize(29);
  result[21] = operation;
  result[25] = offset;
  return result;
}

Bytes begin(uint8_t size, uint8_t id = 1) {
  auto result = command(1, 1, 0, id);
  result.insert(result.end(), {0xe9, 3, 0, 0, size, 0, 0, 0});
  result.resize(69, 0xa5);
  return result;
}

Bytes write(uint8_t operation, uint8_t offset, uint8_t count) {
  auto result = command(2, operation, offset);
  result.resize(29u + count, 0x7b);
  return result;
}

class ReceiptTest : public testing::Test {
protected:
  Provider hash;
  corelib::Receipt service;

  void SetUp() override { ASSERT_TRUE(service.init(1001, hash.callbacks())); }
  corelib_receipt_result_t send(const Bytes &bytes) { return service.publish(bytes.data(), bytes.size()); }

  Status status() {
    Status response{};
    EXPECT_EQ(service.status(response.data(), response.size()), response.size());
    return response;
  }
};

TEST_F(ReceiptTest, RequiresProviderAndCompleteStorage) {
  corelib::Receipt inactive;
  Status response{};
  EXPECT_EQ(inactive.status(response.data(), response.size()), 0u);
  EXPECT_FALSE(inactive.init(0, hash.callbacks()));
  auto provider = hash.callbacks();
  provider.finish = nullptr;
  EXPECT_FALSE(inactive.init(1001, provider));
  EXPECT_FALSE(corelib_receipt_init(nullptr, 1001, hash.callbacks()));
  EXPECT_EQ(corelib_receipt_publish(nullptr, nullptr, 0), CORELIB_RECEIPT_MALFORMED);
  EXPECT_EQ(service.status(response.data(), response.size() - 1), 0u);
  EXPECT_EQ(service.status(nullptr, response.size()), 0u);
  const Status idle{'P', 'F', 'W', '1', 0, 0, 128, 0, 0xe9, 3};
  EXPECT_EQ(status(), idle);
}

TEST_F(ReceiptTest, RejectsInvalidEnvelopeProductAndLength) {
  EXPECT_EQ(send({}), CORELIB_RECEIPT_MALFORMED);
  EXPECT_EQ(send(begin(1, 0)), CORELIB_RECEIPT_MALFORMED);
  EXPECT_EQ(send(command(5, 1, 0)), CORELIB_RECEIPT_MALFORMED);
  EXPECT_EQ(send(command(1, 1, 0)), CORELIB_RECEIPT_MALFORMED);
  EXPECT_EQ(send(command(4, 0, 0)), CORELIB_RECEIPT_MALFORMED);
  auto frame = begin(1);
  frame[0] = 0;
  EXPECT_EQ(send(frame), CORELIB_RECEIPT_MALFORMED);
  frame = begin(1);
  frame[29] = 0;
  EXPECT_EQ(send(frame), CORELIB_RECEIPT_PRODUCT);
  EXPECT_EQ(send(begin(0)), CORELIB_RECEIPT_LENGTH);
  frame = begin(1);
  frame[35] = 16;
  EXPECT_EQ(send(frame), CORELIB_RECEIPT_LENGTH);
  EXPECT_EQ(hash.begins, 0);
  EXPECT_EQ(status()[4], CORELIB_RECEIPT_IDLE);
  frame[33] = 0;
  EXPECT_EQ(send(frame), CORELIB_RECEIPT_OK);
  EXPECT_EQ(status()[38], 16);
}

TEST_F(ReceiptTest, RequiresSequentialChunksAndAcknowledgesExactRetriesOnce) {
  EXPECT_EQ(send(write(2, 0, 128)), CORELIB_RECEIPT_CONFLICT);
  EXPECT_EQ(send(begin(129)), CORELIB_RECEIPT_OK);
  EXPECT_EQ(send(begin(129)), CORELIB_RECEIPT_OK);
  EXPECT_EQ(hash.begins, 1);
  EXPECT_EQ(send(begin(130)), CORELIB_RECEIPT_CONFLICT);
  EXPECT_EQ(send(begin(130, 2)), CORELIB_RECEIPT_BUSY);
  EXPECT_EQ(send(command(3, 2, 0)), CORELIB_RECEIPT_LENGTH);
  EXPECT_EQ(send(write(2, 1, 128)), CORELIB_RECEIPT_CONFLICT);
  EXPECT_EQ(send(write(3, 0, 128)), CORELIB_RECEIPT_CONFLICT);
  EXPECT_EQ(send(write(2, 0, 127)), CORELIB_RECEIPT_LENGTH);
  EXPECT_EQ(send(write(2, 0, 129)), CORELIB_RECEIPT_LENGTH);
  const auto first = write(2, 0, 128);
  EXPECT_EQ(send(first), CORELIB_RECEIPT_OK);
  auto different = first;
  different.back() ^= 1;
  EXPECT_EQ(send(different), CORELIB_RECEIPT_CONFLICT);
  EXPECT_EQ(send(first), CORELIB_RECEIPT_OK);
  EXPECT_EQ(hash.bytes.size(), 128u);
  EXPECT_EQ(send(write(3, 128, 1)), CORELIB_RECEIPT_OK);
  EXPECT_EQ(send(write(4, 129, 1)), CORELIB_RECEIPT_LENGTH);
  EXPECT_EQ(hash.bytes, Bytes(129, 0x7b));
  const auto finish = command(3, 4, 129);
  EXPECT_EQ(send(finish), CORELIB_RECEIPT_OK);
  EXPECT_EQ(send(finish), CORELIB_RECEIPT_OK);
  EXPECT_EQ(hash.clears, 1);
  Status expected{'P', 'F', 'W', '1', 2, 0, 128, 0, 0xe9, 3, 0, 0, 1};
  expected[28] = 4;
  expected[32] = 129;
  expected[36] = 129;
  std::fill(expected.begin() + 40, expected.end(), 0xa5);
  EXPECT_EQ(status(), expected);
  EXPECT_EQ(send(begin(129)), CORELIB_RECEIPT_CONFLICT);
  EXPECT_EQ(send(begin(2, 2)), CORELIB_RECEIPT_OK);
  EXPECT_EQ(status()[40], 0);
}

TEST_F(ReceiptTest, AbortRequiresMatchingIdentityAndFreshRestart) {
  EXPECT_EQ(send(begin(2)), CORELIB_RECEIPT_OK);
  EXPECT_EQ(send(command(4, 2, 0, 2)), CORELIB_RECEIPT_CONFLICT);
  EXPECT_EQ(send(command(4, 2, 0)), CORELIB_RECEIPT_OK);
  EXPECT_EQ(send(command(4, 2, 0)), CORELIB_RECEIPT_OK);
  EXPECT_EQ(status()[4], CORELIB_RECEIPT_ABORTED);
  EXPECT_EQ(hash.clears, 1);
  EXPECT_EQ(send(begin(2, 2)), CORELIB_RECEIPT_OK);
}

TEST_F(ReceiptTest, DigestMismatchFailsAndRetainsActualDigest) {
  hash.digest = 0xff;
  EXPECT_EQ(send(begin(1)), CORELIB_RECEIPT_OK);
  EXPECT_EQ(send(write(2, 0, 1)), CORELIB_RECEIPT_OK);
  EXPECT_EQ(send(command(3, 3, 1)), CORELIB_RECEIPT_DIGEST);
  EXPECT_EQ(send(command(3, 3, 1)), CORELIB_RECEIPT_DIGEST);
  EXPECT_EQ(status()[4], CORELIB_RECEIPT_FAILED);
  EXPECT_EQ(status()[40], 0xff);
  EXPECT_EQ(hash.clears, 1);
}

TEST_F(ReceiptTest, FailsClosedAndClearsProviderErrors) {
  for (int failure = 1; failure <= 3; ++failure) {
    hash.fail = failure;
    ASSERT_TRUE(service.init(1001, hash.callbacks()));
    auto outcome = send(begin(1));
    if (failure >= 2) {
      ASSERT_EQ(outcome, CORELIB_RECEIPT_OK);
      outcome = send(write(2, 0, 1));
    }
    if (failure == 3) {
      ASSERT_EQ(outcome, CORELIB_RECEIPT_OK);
      outcome = send(command(3, 3, 1));
    }
    EXPECT_EQ(outcome, CORELIB_RECEIPT_DIGEST);
    EXPECT_EQ(status()[4], CORELIB_RECEIPT_FAILED);
    EXPECT_EQ(status()[40], 0);
    EXPECT_EQ(hash.clears, failure);
  }
}
} // namespace

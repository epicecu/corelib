/**
 * @file receipt.hpp
 * @brief C++14 wrapper for the optional test-only receipt receiver.
 */
#ifndef CORELIB_RECEIPT_HPP
#define CORELIB_RECEIPT_HPP

#include "corelib/receipt.h"

namespace corelib {

/** One non-copyable receiver per independent simulated or bench endpoint. */
class Receipt {
public:
  /** @brief Construct an inactive receiver. Call init before use. */
  Receipt() = default;
  /** Receivers exclusively own their provider context. */
  Receipt(const Receipt &) = delete;
  /** Receivers cannot share provider context by assignment. */
  Receipt &operator=(const Receipt &) = delete;

  /** @brief Initialise once. @param product Nonzero product. @param hash Borrowed provider. @return True on success. */
  bool init(uint32_t product, corelib_receipt_hash_t hash) { return corelib_receipt_init(&storage_, product, hash); }

  /** @brief Consume one publication. @param bytes Borrowed command. @param size Command length. @return Latest outcome. */
  corelib_receipt_result_t publish(const uint8_t *bytes, size_t size) { return corelib_receipt_publish(&storage_, bytes, size); }

  /** @brief Read without advancing. @param output Response storage. @param capacity Available bytes. @return Encoded size or zero on failure. */
  size_t status(uint8_t *output, size_t capacity) const { return corelib_receipt_status(&storage_, output, capacity); }

private:
  corelib_receipt_t storage_{}; /**< Fixed state independent of device or gateway context. */
};
} // namespace corelib
#endif

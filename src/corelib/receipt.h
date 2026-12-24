/**
 * @file receipt.h
 * @brief Optional Common 2 receipt-v1 bench service. No staging, flash or boot authority.
 */
#ifndef CORELIB_RECEIPT_H
#define CORELIB_RECEIPT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Size limits of the test-only receipt profile. */
enum {
  CORELIB_RECEIPT_CHUNK = 128,       /**< Largest Write body. */
  CORELIB_RECEIPT_MAX_COMMAND = 157, /**< Header and largest Write body. */
  CORELIB_RECEIPT_STATUS_SIZE = 72   /**< Fixed Common 2 response length. */
};

/** Streaming SHA-256 provider. Callbacks run synchronously and must not re-enter the receiver. */
typedef struct {
  void *state;                                                   /**< Exclusive caller-owned storage valid until reset or completion. */
  bool (*begin)(void *state);                                    /**< Initialise a new hash. False fails the transfer. */
  bool (*write)(void *state, const uint8_t *bytes, size_t size); /**< Consume 1 to 128 borrowed bytes before returning. */
  bool (*finish)(void *state, uint8_t digest[32]);               /**< Write exactly 32 bytes on success. */
  void (*clear)(void *state);                                    /**< Discard state on abort, failure or completion. */
} corelib_receipt_hash_t;

/** Progress of a volatile, restart-only transfer. */
typedef enum {
  CORELIB_RECEIPT_IDLE = 0,
  CORELIB_RECEIPT_RECEIVING = 1,
  CORELIB_RECEIPT_VERIFIED = 2,
  CORELIB_RECEIPT_ABORTED = 3,
  CORELIB_RECEIPT_FAILED = 4
} corelib_receipt_phase_t;

/** Result of the latest publication, observed through a separate status request. */
typedef enum {
  CORELIB_RECEIPT_OK = 0,
  CORELIB_RECEIPT_MALFORMED = 1,
  CORELIB_RECEIPT_BUSY = 2,
  CORELIB_RECEIPT_CONFLICT = 3,
  CORELIB_RECEIPT_LENGTH = 4,
  CORELIB_RECEIPT_DIGEST = 5,
  CORELIB_RECEIPT_PRODUCT = 6
} corelib_receipt_result_t;

/** Private state in caller-owned storage. Initialise once before dispatch. */
typedef struct {
  corelib_receipt_hash_t hash;                   /**< Borrowed provider. */
  uint32_t product;                              /**< Provisioned product code. */
  corelib_receipt_phase_t phase;                 /**< Current phase. */
  corelib_receipt_result_t result;               /**< Latest outcome. */
  uint8_t id[16];                                /**< Opaque transfer identifier. */
  uint32_t operation;                            /**< Last accepted serial number. */
  uint32_t received;                             /**< Bytes accepted into the volatile hash. */
  uint32_t length;                               /**< Declared total byte count. */
  uint8_t expected[32];                          /**< Declared SHA-256. */
  uint8_t actual[32];                            /**< Calculated SHA-256, zero until Finish. */
  uint8_t previous[CORELIB_RECEIPT_MAX_COMMAND]; /**< One command for exact retry comparison. Cleared on termination. */
  size_t previous_size;                          /**< Number of valid bytes in previous. */
} corelib_receipt_t;

/**
 * @brief Initialise an idle receiver without changing Corelib device storage.
 * @param[out] receiver Storage owned exclusively by this device.
 * @param[in] product Product identifier expected in Begin, nonzero.
 * @param[in] hash SHA-256 callbacks copied by value. The context must outlive the receiver.
 * @return True if all arguments and provider callbacks are present.
 */
bool corelib_receipt_init(corelib_receipt_t *receiver, uint32_t product, corelib_receipt_hash_t hash);

/**
 * @brief Handle one Common 2 publication on a supervised test endpoint.
 * @param[in,out] receiver Initialised receiver, accessed serially.
 * @param[in] bytes Borrowed command, consumed before return.
 * @param[in] size Byte count. No chunk exceeds CORELIB_RECEIPT_CHUNK.
 * @return Latest outcome. Repeating the last accepted command does not hash it twice.
 */
corelib_receipt_result_t corelib_receipt_publish(corelib_receipt_t *receiver, const uint8_t *bytes, size_t size);

/**
 * @brief Answer a Common 2 request with a fresh snapshot. Verified means received, never installed.
 * @param[in] receiver Initialised receiver.
 * @param[out] output Caller-owned response storage.
 * @param[in] capacity Available output bytes.
 * @return CORELIB_RECEIPT_STATUS_SIZE on success, zero for invalid state or insufficient storage.
 */
size_t corelib_receipt_status(const corelib_receipt_t *receiver, uint8_t *output, size_t capacity);

#ifdef __cplusplus
}
#endif
#endif

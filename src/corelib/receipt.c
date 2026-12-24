#include "corelib/receipt.h"

#include <string.h>

/** Exact receipt-v1 discriminator. */
static const uint8_t magic[4] = {0x50u, 0x46u, 0x57u, 0x31u};

/** Wire field offsets follow the receipt-v1 Common 2 command format. */
enum { RECEIPT_HEADER = 29,
       RECEIPT_BEGIN = 1,
       RECEIPT_WRITE = 2,
       RECEIPT_FINISH = 3,
       RECEIPT_ABORT = 4 };

/** Load an unaligned little-endian word after checking the enclosing length. */
static uint32_t read_word(const uint8_t *bytes) {
  return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8u) | ((uint32_t)bytes[2] << 16u) | ((uint32_t)bytes[3] << 24u);
}

/** Store a little-endian word without relying on native packing. */
static void write_word(uint8_t *bytes, uint32_t value) {
  bytes[0] = (uint8_t)value;
  bytes[1] = (uint8_t)(value >> 8u);
  bytes[2] = (uint8_t)(value >> 16u);
  bytes[3] = (uint8_t)(value >> 24u);
}

bool corelib_receipt_init(corelib_receipt_t *receiver, uint32_t product, corelib_receipt_hash_t hash) {
  if (receiver == NULL || product == 0u || hash.state == NULL || hash.begin == NULL || hash.write == NULL || hash.finish == NULL || hash.clear == NULL) {
    return false;
  }
  (void)memset(receiver, 0, sizeof(*receiver));
  receiver->product = product;
  receiver->hash = hash;
  return true;
}

/** A rejected Begin must leave an existing transfer or terminal receipt intact. */
static corelib_receipt_result_t begin_receipt(corelib_receipt_t *receiver, const uint8_t *bytes, uint32_t operation, uint32_t offset) {
  const uint32_t length = read_word(&bytes[33]);
  if ((memcmp(receiver->id, &bytes[5], 16u) == 0) || operation != 1u || offset != 0u) {
    return CORELIB_RECEIPT_CONFLICT;
  }
  if (receiver->phase == CORELIB_RECEIPT_RECEIVING) {
    return CORELIB_RECEIPT_BUSY;
  }
  if (read_word(&bytes[29]) != receiver->product) {
    return CORELIB_RECEIPT_PRODUCT;
  }
  if (length == 0u || length > UINT32_C(1048576)) {
    return CORELIB_RECEIPT_LENGTH;
  }
  receiver->received = 0u;
  receiver->length = length;
  (void)memcpy(receiver->id, &bytes[5], 16u);
  (void)memcpy(receiver->expected, &bytes[37], 32u);
  (void)memset(receiver->actual, 0, 32u);
  receiver->phase = receiver->hash.begin(receiver->hash.state) ? CORELIB_RECEIPT_RECEIVING : CORELIB_RECEIPT_FAILED;
  return CORELIB_RECEIPT_OK;
}

/** Consume each accepted chunk exactly once and release hash state on every terminal transition. */
static corelib_receipt_result_t advance_receipt(corelib_receipt_t *receiver, const uint8_t *bytes, size_t size) {
  const uint32_t operation = read_word(&bytes[21]);
  const uint32_t offset = read_word(&bytes[25]);
  const bool same_id = memcmp(receiver->id, &bytes[5], 16u) == 0;
  if (same_id && operation == receiver->operation) {
    if (size != receiver->previous_size || memcmp(receiver->previous, bytes, size) != 0) {
      return CORELIB_RECEIPT_CONFLICT;
    }
    return receiver->phase == CORELIB_RECEIPT_FAILED ? CORELIB_RECEIPT_DIGEST : CORELIB_RECEIPT_OK;
  }
  if (bytes[4] == RECEIPT_BEGIN) {
    const corelib_receipt_result_t result = begin_receipt(receiver, bytes, operation, offset);
    if (result != CORELIB_RECEIPT_OK) {
      return result;
    }
  } else if (receiver->phase != CORELIB_RECEIPT_RECEIVING || !same_id || operation != (receiver->operation + 1u) || offset != receiver->received) {
    return CORELIB_RECEIPT_CONFLICT;
  } else if (bytes[4] == RECEIPT_WRITE) {
    const uint32_t remaining = receiver->length - offset;
    const uint32_t count = remaining < CORELIB_RECEIPT_CHUNK ? remaining : CORELIB_RECEIPT_CHUNK;
    if (count == 0u || (size - RECEIPT_HEADER) != count) {
      return CORELIB_RECEIPT_LENGTH;
    }
    if (receiver->hash.write(receiver->hash.state, &bytes[RECEIPT_HEADER], count)) {
      receiver->received += count;
    } else {
      // A provider failure did not acknowledge this write. Drop the last
      // payload too, so no raw data remains once reception terminates.
      receiver->phase = CORELIB_RECEIPT_FAILED;
      receiver->hash.clear(receiver->hash.state);
      (void)memset(receiver->previous, 0, sizeof(receiver->previous));
      receiver->previous_size = 0u;
      return CORELIB_RECEIPT_DIGEST;
    }
  } else if (bytes[4] == RECEIPT_FINISH) {
    if (receiver->received != receiver->length) {
      return CORELIB_RECEIPT_LENGTH;
    }
    if (!receiver->hash.finish(receiver->hash.state, receiver->actual)) {
      (void)memset(receiver->actual, 0, 32u);
      receiver->phase = CORELIB_RECEIPT_FAILED;
    } else {
      receiver->phase = memcmp(receiver->actual, receiver->expected, 32u) == 0 ? CORELIB_RECEIPT_VERIFIED : CORELIB_RECEIPT_FAILED;
    }
  } else {
    receiver->phase = CORELIB_RECEIPT_ABORTED;
  }
  receiver->operation = operation;
  (void)memset(receiver->previous, 0, sizeof(receiver->previous));
  if (receiver->phase != CORELIB_RECEIPT_RECEIVING) {
    receiver->hash.clear(receiver->hash.state);
  }
  (void)memcpy(receiver->previous, bytes, size);
  receiver->previous_size = size;
  return receiver->phase == CORELIB_RECEIPT_FAILED ? CORELIB_RECEIPT_DIGEST : CORELIB_RECEIPT_OK;
}

corelib_receipt_result_t corelib_receipt_publish(corelib_receipt_t *receiver, const uint8_t *bytes, size_t size) {
  static const uint8_t zero[16] = {0};
  if (receiver == NULL || receiver->product == 0u) {
    return CORELIB_RECEIPT_MALFORMED;
  }
  if (bytes == NULL || size < RECEIPT_HEADER || memcmp(bytes, magic, sizeof(magic)) != 0 || bytes[4] < RECEIPT_BEGIN || bytes[4] > RECEIPT_ABORT ||
      memcmp(&bytes[5], zero, sizeof(zero)) == 0 || read_word(&bytes[21]) == 0u ||
      ((bytes[4] == RECEIPT_BEGIN) && (size != 69u)) || ((bytes[4] >= RECEIPT_FINISH) && (size != RECEIPT_HEADER))) {
    receiver->result = CORELIB_RECEIPT_MALFORMED;
  } else if (size > CORELIB_RECEIPT_MAX_COMMAND) {
    receiver->result = CORELIB_RECEIPT_LENGTH;
  } else {
    receiver->result = advance_receipt(receiver, bytes, size);
  }
  return receiver->result;
}

size_t corelib_receipt_status(const corelib_receipt_t *receiver, uint8_t *output, size_t capacity) {
  if (receiver == NULL || receiver->product == 0u || output == NULL || capacity < CORELIB_RECEIPT_STATUS_SIZE) {
    return 0u;
  }
  (void)memcpy(output, magic, sizeof(magic));
  output[4] = (uint8_t)receiver->phase;
  output[5] = (uint8_t)receiver->result;
  output[6] = CORELIB_RECEIPT_CHUNK;
  output[7] = 0u;
  write_word(&output[8], receiver->product);
  (void)memcpy(&output[12], receiver->id, 16u);
  write_word(&output[28], receiver->operation);
  write_word(&output[32], receiver->received);
  write_word(&output[36], receiver->length);
  (void)memcpy(&output[40], receiver->actual, 32u);
  return CORELIB_RECEIPT_STATUS_SIZE;
}

#include "corelib/receipt.h"

#include <string.h>

// Exercise framing and sequencing without a dependency on a board hash library.
static bool begin(void *context) {
  return context != NULL;
}
static bool consume(void *context, const uint8_t *bytes, size_t size) {
  (void)context;
  return bytes != NULL && size <= CORELIB_RECEIPT_CHUNK;
}
static bool finish(void *context, uint8_t digest[32]) {
  (void)context;
  memset(digest, 0, 32);
  return true;
}
static void clear(void *context) {
  (void)context;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  corelib_receipt_t service;
  uint8_t response[CORELIB_RECEIPT_STATUS_SIZE];
  uint8_t context;
  const corelib_receipt_hash_t hash = {&context, begin, consume, finish, clear};
  (void)corelib_receipt_init(&service, 1001u, hash);
  while (size > 0u) {
    const size_t length = *data++;
    --size;
    if (length > size) {
      break;
    }
    (void)corelib_receipt_publish(&service, data, length);
    (void)corelib_receipt_status(&service, response, sizeof(response));
    data += length;
    size -= length;
  }
  return 0;
}

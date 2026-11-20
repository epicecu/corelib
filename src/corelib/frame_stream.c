#include "corelib/frame_stream.h"

#include <string.h>

static int writer_valid(const corelib_frame_stream_writer_t *writer) {
  return writer != NULL && writer->storage.frames != NULL && writer->storage.capacity > 0u && writer->head < writer->storage.capacity && writer->count <= writer->storage.capacity && writer->frame_offset < CORELIB_FRAME_SIZE;
}

void corelib_frame_stream_decoder_reset(corelib_frame_stream_decoder_t *decoder) {
  if (decoder != NULL) {
    decoder->frame_size = 0u;
  }
}

corelib_frame_stream_result_t corelib_frame_stream_decoder_consume(corelib_frame_stream_decoder_t *decoder, const uint8_t *data, size_t data_size, size_t *consumed, uint8_t frame[CORELIB_FRAME_SIZE]) {
  size_t available;
  size_t take;
  if (decoder == NULL || consumed == NULL || frame == NULL || (data == NULL && data_size != 0u) || decoder->frame_size >= CORELIB_FRAME_SIZE) {
    return CORELIB_FRAME_STREAM_INVALID_ARGUMENT;
  }
  *consumed = 0u;
  available = CORELIB_FRAME_SIZE - decoder->frame_size;
  take = data_size < available ? data_size : available;
  if (take > 0u) {
    (void)memcpy(&decoder->frame[decoder->frame_size], data, take);
    decoder->frame_size += take;
    *consumed = take;
  }
  if (decoder->frame_size != CORELIB_FRAME_SIZE) {
    return CORELIB_FRAME_STREAM_INCOMPLETE;
  }
  (void)memcpy(frame, decoder->frame, CORELIB_FRAME_SIZE);
  decoder->frame_size = 0u;
  return CORELIB_FRAME_STREAM_FRAME;
}

corelib_status_t corelib_frame_stream_writer_init(corelib_frame_stream_writer_t *writer, corelib_frame_storage_t storage) {
  if (writer == NULL || storage.frames == NULL || storage.capacity == 0u) {
    return CORELIB_INVALID_ARGUMENT;
  }
  writer->storage = storage;
  writer->head = 0u;
  writer->count = 0u;
  writer->frame_offset = 0u;
  return CORELIB_OK;
}

void corelib_frame_stream_writer_reset(corelib_frame_stream_writer_t *writer) {
  if (writer != NULL) {
    writer->head = 0u;
    writer->count = 0u;
    writer->frame_offset = 0u;
  }
}

corelib_send_result_t corelib_frame_stream_writer_enqueue(corelib_frame_stream_writer_t *writer, const uint8_t frame[CORELIB_FRAME_SIZE]) {
  size_t tail;
  if (!writer_valid(writer) || frame == NULL) {
    return CORELIB_SEND_FAILED;
  }
  if (writer->count == writer->storage.capacity) {
    return CORELIB_SEND_BUSY;
  }
  tail = (writer->head + writer->count) % writer->storage.capacity;
  (void)memcpy(&writer->storage.frames[tail * CORELIB_FRAME_SIZE], frame, CORELIB_FRAME_SIZE);
  ++writer->count;
  return CORELIB_SEND_ACCEPTED;
}

corelib_status_t corelib_frame_stream_writer_peek(const corelib_frame_stream_writer_t *writer, const uint8_t **data, size_t *data_size) {
  if (!writer_valid(writer) || data == NULL || data_size == NULL) {
    return CORELIB_INVALID_ARGUMENT;
  }
  if (writer->count == 0u) {
    return CORELIB_NOT_FOUND;
  }
  *data = &writer->storage.frames[writer->head * CORELIB_FRAME_SIZE + writer->frame_offset];
  *data_size = CORELIB_FRAME_SIZE - writer->frame_offset;
  return CORELIB_OK;
}

corelib_status_t corelib_frame_stream_writer_consume(corelib_frame_stream_writer_t *writer, size_t data_size) {
  const size_t remaining = writer != NULL && writer->frame_offset < CORELIB_FRAME_SIZE ? CORELIB_FRAME_SIZE - writer->frame_offset : 0u;
  if (!writer_valid(writer) || writer->count == 0u || data_size > remaining) {
    return CORELIB_INVALID_ARGUMENT;
  }
  writer->frame_offset += data_size;
  if (writer->frame_offset == CORELIB_FRAME_SIZE) {
    writer->head = (writer->head + 1u) % writer->storage.capacity;
    --writer->count;
    writer->frame_offset = 0u;
  }
  return CORELIB_OK;
}

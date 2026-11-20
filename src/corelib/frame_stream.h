/**
 * @file frame_stream.h
 * @brief Allocation-free carriage for complete PFP frames on ordered byte streams.
 */
#ifndef CORELIB_FRAME_STREAM_H
#define CORELIB_FRAME_STREAM_H

#include "corelib/device.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Result produced while consuming an ordered byte stream. */
typedef enum {
  CORELIB_FRAME_STREAM_INCOMPLETE = 0,
  CORELIB_FRAME_STREAM_FRAME = 1,
  CORELIB_FRAME_STREAM_INVALID_ARGUMENT = 2
} corelib_frame_stream_result_t;

/** Fixed storage used to assemble one complete PFP frame. */
typedef struct {
  uint8_t frame[CORELIB_FRAME_SIZE]; /**< Incomplete frame bytes. */
  size_t frame_size;                 /**< Bytes currently retained. */
} corelib_frame_stream_decoder_t;

/** Caller-owned queue state for frames accepted by a partial-write transport. */
typedef struct {
  corelib_frame_storage_t storage; /**< Exclusive complete-frame storage. */
  size_t head;                     /**< Oldest queued frame index. */
  size_t count;                    /**< Number of queued frames. */
  size_t frame_offset;             /**< Bytes consumed from the oldest frame. */
} corelib_frame_stream_writer_t;

/** @brief Resets a decoder and discards an incomplete frame. @param[out] decoder Decoder to reset. */
void corelib_frame_stream_decoder_reset(corelib_frame_stream_decoder_t *decoder);

/**
 * @brief Consumes bytes and emits at most one complete frame.
 * @param[in,out] decoder Fixed decoder state.
 * @param[in] data Borrowed ordered bytes; null is valid only when data_size is zero.
 * @param[in] data_size Available input bytes.
 * @param[out] consumed Number of bytes consumed from data.
 * @param[out] frame Complete frame when CORELIB_FRAME_STREAM_FRAME is returned.
 * @return Incomplete, complete-frame, or invalid-argument status.
 */
corelib_frame_stream_result_t corelib_frame_stream_decoder_consume(corelib_frame_stream_decoder_t *decoder, const uint8_t *data, size_t data_size, size_t *consumed, uint8_t frame[CORELIB_FRAME_SIZE]);

/**
 * @brief Initialises a partial-write frame queue with exclusive caller storage.
 * @param[out] writer Writer state to initialise.
 * @param[in] storage Contiguous storage for complete PFP frames.
 * @return CORELIB_OK or CORELIB_INVALID_ARGUMENT.
 */
corelib_status_t corelib_frame_stream_writer_init(corelib_frame_stream_writer_t *writer, corelib_frame_storage_t storage);

/** @brief Resets a writer and discards all queued data. @param[out] writer Writer to reset. */
void corelib_frame_stream_writer_reset(corelib_frame_stream_writer_t *writer);

/**
 * @brief Copies one complete frame into the transport-owned queue.
 * @param[in,out] writer Initialised writer state.
 * @param[in] frame Complete borrowed PFP frame.
 * @return Accepted, busy when full, or failed for invalid state.
 */
corelib_send_result_t corelib_frame_stream_writer_enqueue(corelib_frame_stream_writer_t *writer, const uint8_t frame[CORELIB_FRAME_SIZE]);

/**
 * @brief Borrows the unsent part of the oldest queued frame.
 * @param[in] writer Initialised writer state.
 * @param[out] data Borrowed pointer valid until writer mutation.
 * @param[out] data_size Remaining bytes in the head frame.
 * @return CORELIB_OK, CORELIB_NOT_FOUND when empty, or CORELIB_INVALID_ARGUMENT.
 */
corelib_status_t corelib_frame_stream_writer_peek(const corelib_frame_stream_writer_t *writer, const uint8_t **data, size_t *data_size);

/**
 * @brief Records bytes accepted by the underlying stream transport.
 * @param[in,out] writer Initialised writer state.
 * @param[in] data_size Bytes accepted from the current peek result.
 * @return CORELIB_OK or a failure without changing queue state.
 */
corelib_status_t corelib_frame_stream_writer_consume(corelib_frame_stream_writer_t *writer, size_t data_size);

#ifdef __cplusplus
}
#endif

#endif

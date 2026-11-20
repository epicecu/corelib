#include "corelib/frame_stream.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>

TEST(FrameStreamDecoder, ReassemblesFragmentedAndConsecutiveFrames) {
  corelib_frame_stream_decoder_t decoder{};
  std::array<uint8_t, CORELIB_FRAME_SIZE * 2u> input{};
  std::array<uint8_t, CORELIB_FRAME_SIZE> output{};
  for (size_t index = 0u; index < input.size(); ++index) {
    input[index] = static_cast<uint8_t>(index);
  }
  size_t consumed = 0u;
  EXPECT_EQ(corelib_frame_stream_decoder_consume(&decoder, input.data(), 13u, &consumed, output.data()), CORELIB_FRAME_STREAM_INCOMPLETE);
  EXPECT_EQ(consumed, 13u);
  EXPECT_EQ(corelib_frame_stream_decoder_consume(&decoder, input.data() + 13u, input.size() - 13u, &consumed, output.data()), CORELIB_FRAME_STREAM_FRAME);
  EXPECT_EQ(consumed, CORELIB_FRAME_SIZE - 13u);
  EXPECT_TRUE(std::equal(output.begin(), output.end(), input.begin()));
  EXPECT_EQ(corelib_frame_stream_decoder_consume(&decoder, input.data() + CORELIB_FRAME_SIZE, CORELIB_FRAME_SIZE, &consumed, output.data()), CORELIB_FRAME_STREAM_FRAME);
  EXPECT_TRUE(std::equal(output.begin(), output.end(), input.begin() + CORELIB_FRAME_SIZE));
}

TEST(FrameStreamDecoder, RejectsArgumentsWithoutChangingState) {
  corelib_frame_stream_decoder_t decoder{};
  std::array<uint8_t, CORELIB_FRAME_SIZE> frame{};
  size_t consumed = 9u;
  EXPECT_EQ(corelib_frame_stream_decoder_consume(&decoder, nullptr, 1u, &consumed, frame.data()), CORELIB_FRAME_STREAM_INVALID_ARGUMENT);
  EXPECT_EQ(consumed, 9u);
  EXPECT_EQ(decoder.frame_size, 0u);
  corelib_frame_stream_decoder_reset(nullptr);
}

TEST(FrameStreamWriter, RetainsPartialWritesAndAppliesBackpressure) {
  std::array<uint8_t, CORELIB_FRAME_SIZE * 2u> storage{};
  corelib_frame_stream_writer_t writer{};
  std::array<uint8_t, CORELIB_FRAME_SIZE> first{};
  std::array<uint8_t, CORELIB_FRAME_SIZE> second{};
  first.fill(0x11u);
  second.fill(0x22u);
  ASSERT_EQ(corelib_frame_stream_writer_init(&writer, {storage.data(), 2u}), CORELIB_OK);
  EXPECT_EQ(corelib_frame_stream_writer_enqueue(&writer, first.data()), CORELIB_SEND_ACCEPTED);
  EXPECT_EQ(corelib_frame_stream_writer_enqueue(&writer, second.data()), CORELIB_SEND_ACCEPTED);
  EXPECT_EQ(corelib_frame_stream_writer_enqueue(&writer, first.data()), CORELIB_SEND_BUSY);
  const uint8_t *data = nullptr;
  size_t size = 0u;
  ASSERT_EQ(corelib_frame_stream_writer_peek(&writer, &data, &size), CORELIB_OK);
  EXPECT_EQ(size, CORELIB_FRAME_SIZE);
  EXPECT_EQ(data[0], 0x11u);
  EXPECT_EQ(corelib_frame_stream_writer_consume(&writer, 17u), CORELIB_OK);
  ASSERT_EQ(corelib_frame_stream_writer_peek(&writer, &data, &size), CORELIB_OK);
  EXPECT_EQ(size, CORELIB_FRAME_SIZE - 17u);
  EXPECT_EQ(corelib_frame_stream_writer_consume(&writer, size), CORELIB_OK);
  ASSERT_EQ(corelib_frame_stream_writer_peek(&writer, &data, &size), CORELIB_OK);
  EXPECT_EQ(data[0], 0x22u);
  EXPECT_EQ(corelib_frame_stream_writer_consume(&writer, CORELIB_FRAME_SIZE + 1u), CORELIB_INVALID_ARGUMENT);
  corelib_frame_stream_writer_reset(&writer);
  EXPECT_EQ(corelib_frame_stream_writer_peek(&writer, &data, &size), CORELIB_NOT_FOUND);
}

TEST(FrameStreamWriter, RejectsInvalidStorage) {
  corelib_frame_stream_writer_t writer{};
  EXPECT_EQ(corelib_frame_stream_writer_init(nullptr, {nullptr, 0u}), CORELIB_INVALID_ARGUMENT);
  EXPECT_EQ(corelib_frame_stream_writer_init(&writer, {nullptr, 1u}), CORELIB_INVALID_ARGUMENT);
  EXPECT_EQ(corelib_frame_stream_writer_enqueue(&writer, nullptr), CORELIB_SEND_FAILED);
  corelib_frame_stream_writer_reset(nullptr);
}

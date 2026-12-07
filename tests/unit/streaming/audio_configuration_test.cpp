/**
 * @file tests/unit/streaming/audio_configuration_test.cpp
 * @brief Verifies stereo and mono PCM conversion for the Opus playback path.
 */
// test header include
#include "src/streaming/audio_configuration.h"

// standard includes
#include <array>
#include <cstdint>
#include <limits>

// lib includes
#include <lizardbyte/common/testing.h>

/**
 * @brief Planar stereo inputs preserve channel order, round fractional samples, and clip overloads.
 */
TEST(AudioConfigurationTest, ConvertsPlanarStereoToInterleavedPcm) {
  const std::array left {0.5f, 1.25f, std::numeric_limits<float>::quiet_NaN(), 0.75f / 32768.0f};
  const std::array right {-0.25f, -1.25f, 0.0f, -0.75f / 32768.0f};
  constexpr std::array<std::int16_t, 8> expected {16384, -8192, 32767, -32768, 0, 0, 1, -1};
  std::array<std::int16_t, expected.size()> pcm {};

  streaming::convert_stereo_to_s16(left.data(), right.data(), 1, left.size(), streaming::AudioMode::stereo, pcm.data());

  EXPECT_EQ(pcm, expected);
}

/**
 * @brief Dual mono averages interleaved channels before clipping and plays the result on both sides.
 */
TEST(AudioConfigurationTest, MixesInterleavedStereoToDualMono) {
  constexpr std::array samples {0.75f, -0.25f, -0.5f, 0.5f, 1.5f, -0.5f};
  constexpr std::array<std::int16_t, 6> expected {8192, 8192, 0, 0, 16384, 16384};
  std::array<std::int16_t, expected.size()> pcm {};

  streaming::convert_stereo_to_s16(samples.data(), samples.data() + 1, 2, samples.size() / 2, streaming::AudioMode::mono, pcm.data());

  EXPECT_EQ(pcm, expected);
}

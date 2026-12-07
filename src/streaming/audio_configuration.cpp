/**
 * @file src/streaming/audio_configuration.cpp
 * @brief Implements settings and PCM mixing for the supported playback modes.
 */
// class header include
#include "src/streaming/audio_configuration.h"

// standard includes
#include <algorithm>
#include <cmath>

namespace {

  /**
   * @brief Round a normalized sample to signed 16-bit PCM, clipping overloads.
   * @param sample Float PCM sample.
   * @return Signed PCM sample, or silence for NaN.
   */
  std::int16_t float_to_s16(float sample) {
    if (std::isnan(sample)) {
      return 0;
    }
    constexpr float scale = 32768.0f;
    return static_cast<std::int16_t>(std::lrintf(std::clamp(sample * scale, -scale, scale - 1.0f)));
  }

}  // namespace

namespace streaming {

  const char *audio_mode_label(AudioMode mode) {
    return mode == AudioMode::mono ? "Mono" : "Stereo";
  }

  const char *audio_mode_key(AudioMode mode) {
    return mode == AudioMode::mono ? "mono" : "stereo";
  }

  std::optional<AudioMode> parse_audio_mode(std::string_view key) {
    if (key == audio_mode_key(AudioMode::mono)) {
      return AudioMode::mono;
    }
    if (key == audio_mode_key(AudioMode::stereo)) {
      return AudioMode::stereo;
    }
    return std::nullopt;
  }

  AudioMode next_audio_mode(AudioMode mode) {
    return mode == AudioMode::stereo ? AudioMode::mono : AudioMode::stereo;
  }

  void convert_stereo_to_s16(const float *left, const float *right, std::size_t stride, std::size_t frames, AudioMode mode, std::int16_t *output) {
    for (std::size_t frame = 0; frame < frames; ++frame) {
      const float leftSample = left[frame * stride];
      const float rightSample = right[frame * stride];
      if (mode == AudioMode::mono) {
        const auto mixed = float_to_s16(leftSample * 0.5f + rightSample * 0.5f);
        output[2 * frame] = mixed;
        output[2 * frame + 1] = mixed;
      } else {
        output[2 * frame] = float_to_s16(leftSample);
        output[2 * frame + 1] = float_to_s16(rightSample);
      }
    }
  }

}  // namespace streaming

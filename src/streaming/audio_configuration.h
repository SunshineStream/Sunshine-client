/**
 * @file src/streaming/audio_configuration.h
 * @brief Defines the supported playback modes and PCM mixing.
 */
#pragma once

// standard includes
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace streaming {

  /** @brief Select the mix played through the Xbox stereo device. */
  enum class AudioMode {
    stereo,  ///< Play the stereo stream as received.
    mono,  ///< Mix stereo to mono and play it through both channels.
  };

  /**
   * @brief Get the display label for an audio mode.
   * @param mode Audio mode.
   * @return Label shown in settings.
   */
  const char *audio_mode_label(AudioMode mode);

  /**
   * @brief Get the stable TOML value for an audio mode.
   * @param mode Audio mode.
   * @return Value written to the settings file.
   */
  const char *audio_mode_key(AudioMode mode);

  /**
   * @brief Parse a saved audio mode.
   * @param key Value read from the settings file.
   * @return Matching mode, or no value for an unknown key.
   */
  std::optional<AudioMode> parse_audio_mode(std::string_view key);

  /**
   * @brief Advance to the next audio mode in settings.
   * @param mode Current audio mode.
   * @return Next audio mode, wrapping back to stereo.
   */
  AudioMode next_audio_mode(AudioMode mode);

  /**
   * @brief Mix decoded stereo float samples into interleaved signed 16-bit PCM.
   * @param left First left-channel sample.
   * @param right First right-channel sample.
   * @param stride Distance between successive samples of one channel, in floats.
   * @param frames Number of stereo frames to convert.
   * @param mode Stereo passthrough or dual mono playback.
   * @param output Destination with room for two samples per frame.
   */
  void convert_stereo_to_s16(const float *left, const float *right, std::size_t stride, std::size_t frames, AudioMode mode, std::int16_t *output);

}  // namespace streaming

/**
 * @file src/streaming/transport_start.h
 * @brief Starts the streaming transport with callbacks that can be reused on retry.
 */
#pragma once

// standard includes
#include <string_view>

// lib includes
#include <Limelight.h>

namespace streaming {

  class FfmpegStreamBackend;

  /** @brief Callback configuration shared by attempts to start one stream. */
  struct StreamTransportCallbacks {
    CONNECTION_LISTENER_CALLBACKS listener {};  ///< Connection events and protocol logging.
    DECODER_RENDERER_CALLBACKS video {};  ///< Video renderer callbacks and capabilities.
    AUDIO_RENDERER_CALLBACKS audio {};  ///< Audio renderer callbacks and capabilities.

    /**
     * @brief Start the connection with a fresh copy of each callback table.
     *
     * moonlight-common-c fills empty callback slots in place, including the
     * submit callback that must be null when starting a pull renderer.
     *
     * @param server Host information for this transport attempt.
     * @param configuration Requested stream configuration.
     * @param mediaBackend Backend shared by the audio and video callbacks, or null for callbacks that need no backend.
     * @return Zero on success or the transport library's error code.
     */
    int start(SERVER_INFORMATION &server, STREAM_CONFIGURATION &configuration, FfmpegStreamBackend *mediaBackend) const {
      auto attempt = *this;
      return LiStartConnection(&server, &configuration, &attempt.listener, &attempt.video, &attempt.audio, mediaBackend, 0, mediaBackend, 0);
    }
  };

  /**
   * @brief Check whether a supplied RTSP URL can be discarded for default discovery.
   *
   * moonlight-common-c takes the RTSP encryption mode from the URL. Keep an
   * encrypted URL so retries continue to use the mode selected by the host.
   *
   * @param sessionUrl RTSP URL returned by the host during launch or resume.
   * @return True when a supplied URL can be dropped without disabling encryption.
   */
  constexpr bool can_fallback_to_default_rtsp(std::string_view sessionUrl) {
    return !sessionUrl.empty() && sessionUrl.find("rtspenc://") == std::string_view::npos;
  }

}  // namespace streaming

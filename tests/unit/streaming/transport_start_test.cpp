/**
 * @file tests/unit/streaming/transport_start_test.cpp
 * @brief Covers stream transport startup and retry behavior.
 */
// test header include
#include "src/streaming/transport_start.h"

// lib includes
#include <lizardbyte/common/testing.h>

namespace {

  /** @brief A failed pull-renderer start can reuse the original callback tables. */
  TEST(StreamTransportStartTest, PreservesPullRendererCallbacksAcrossAttempts) {
    SERVER_INFORMATION server {};
    server.address = "127.0.0.1";
    server.serverInfoAppVersion = "7.1.431.-1";
    server.serverCodecModeSupport = SCM_H264;

    // A zero packet size fails after callback fixup and before any network I/O.
    STREAM_CONFIGURATION configuration {};
    configuration.audioConfiguration = AUDIO_CONFIGURATION_STEREO;

    streaming::StreamTransportCallbacks callbacks {};
    callbacks.video.capabilities = CAPABILITY_PULL_RENDERER;

    EXPECT_EQ(callbacks.start(server, configuration, nullptr), -1);
    ASSERT_EQ(callbacks.video.submitDecodeUnit, nullptr);
    EXPECT_EQ(callbacks.start(server, configuration, nullptr), -1);
    EXPECT_EQ(callbacks.video.submitDecodeUnit, nullptr);
  }

  /** @brief Default discovery can replace a plaintext URL and preserves encrypted RTSP. */
  TEST(StreamTransportStartTest, KeepsHostSelectedRtspEncryption) {
    EXPECT_FALSE(streaming::can_fallback_to_default_rtsp({}));
    EXPECT_FALSE(streaming::can_fallback_to_default_rtsp("rtspenc://host:48010"));
    EXPECT_TRUE(streaming::can_fallback_to_default_rtsp("rtsp://host:48010"));
  }

}  // namespace

/**
 * @file src/streaming/ffmpeg_video_frame.h
 * @brief Owns decoded FFmpeg planes across publication, presentation and capture.
 */
#pragma once

// local includes
#include "src/streaming/video_acceleration.h"

struct AVFrame;

namespace streaming {
  /**
   * @brief A reusable slot holding one reference-counted frame and its read-only view.
   *
   * Each slot has a single thread owner. Holding the reference keeps the planes valid until
   * that owner is done, even if the decoder flushes or reuses its receive frame.
   *
   * The slot can hold either:
   * - A software I420 frame with valid CPU plane pointers
   * - A hardware frame (VideoToolbox/VAAPI) for zero-copy GPU presentation
   */
  class FfmpegVideoFrame {
  public:
    /** @brief Construct an empty slot. */
    FfmpegVideoFrame() = default;
    /** @brief Release the FFmpeg frame and its buffers. */
    ~FfmpegVideoFrame();
    FfmpegVideoFrame(const FfmpegVideoFrame &) = delete;
    FfmpegVideoFrame &operator=(const FfmpegVideoFrame &) = delete;

    /**
     * @brief Move a validated I420 frame reference from the decoder into this slot.
     * @param source The decoder frame, emptied on success.
     * @return True when the reference was transferred.
     */
    bool take(AVFrame &source);

    /**
     * @brief Move a hardware frame reference for zero-copy presentation.
     * @param source The decoder frame with hw_frames_ctx, emptied on success.
     * @return True when the reference was transferred.
     */
    bool take_hardware(AVFrame &source);

    /**
     * @brief Retain a separate read-only reference for an asynchronous consumer.
     * @param source Slot whose pixels should remain available.
     * @return True when the reference was acquired.
     */
    bool retain(const FfmpegVideoFrame &source);

    /** @brief Release the held buffers while keeping the reusable FFmpeg frame slot. */
    void clear();

    /**
     * @brief Exchange ownership of two slots without touching the pixel buffers.
     * @param other Slot to exchange with this one.
     */
    void swap(FfmpegVideoFrame &other) noexcept;

    /**
     * @brief Read the frame metadata and planes while this reference is held.
     * @return Frame view, with zero dimensions when empty (or for hardware-only frames).
     */
    [[nodiscard]] const Yuv420FrameView &view() const noexcept;

    /**
     * @brief Access the underlying AVFrame for zero-copy hardware presentation.
     * @return Pointer to AVFrame, or nullptr if empty.
     */
    [[nodiscard]] AVFrame *av_frame() const noexcept;

    /**
     * @brief Check if this frame is a hardware frame (VideoToolbox/VAAPI/etc).
     * @return True if the frame has hw_frames_ctx.
     */
    [[nodiscard]] bool is_hardware() const noexcept;

    /**
     * @brief Get the presentation timestamp in microseconds.
     * @return PTS in microseconds, or 0 if unavailable.
     */
    [[nodiscard]] int64_t pts_us() const noexcept;

  private:
    /**
     * @brief Lazily allocate the reusable frame structure.
     * @return True when the slot has a frame structure.
     */
    bool ensure_frame_allocated();

    AVFrame *frame_ = nullptr;  ///< Lazily allocated frame structure reused on each handoff.
    Yuv420FrameView view_ {};  ///< Bounds and metadata for software frames (empty for HW-only).
    bool isHardware_ = false;  ///< True when holding a hardware frame for zero-copy.
    int64_t ptsUs_ = 0;  ///< Presentation timestamp in microseconds.
  };
}  // namespace streaming

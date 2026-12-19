/**
 * @file src/streaming/placebo_presenter.h
 * @brief GPU-accelerated video presentation using libplacebo.
 */
#pragma once

#ifdef SUNSHINE_PLACEBO

#include <memory>
#include <string>
#include <cstdint>

struct AVFrame;
struct SDL_Window;

namespace streaming {

  /**
   * @brief Overlay rectangle for compositing UI on top of video.
   */
  struct OverlayRect {
    int x = 0;       ///< X position in output pixels.
    int y = 0;       ///< Y position in output pixels.
    int width = 0;   ///< Width in output pixels.
    int height = 0;  ///< Height in output pixels.
  };

  /**
   * @brief GPU-accelerated presenter using libplacebo with zero-copy hardware frame import.
   *
   * On macOS, uses Metal backend for direct CVPixelBuffer/VideoToolbox integration.
   * On Linux, uses Vulkan with VAAPI/CUDA frame import.
   * On Windows, uses Vulkan with D3D11VA frame import.
   */
  class PlaceboPresenter {
  public:
    PlaceboPresenter();
    ~PlaceboPresenter();

    PlaceboPresenter(const PlaceboPresenter &) = delete;
    PlaceboPresenter &operator=(const PlaceboPresenter &) = delete;

    /**
     * @brief Initialize the GPU context and swapchain for the given window.
     * @param window SDL window to present to.
     * @return True if initialization succeeded.
     */
    bool initialize(SDL_Window *window);

    /**
     * @brief Check if the presenter is ready to accept frames.
     * @return True if initialized and operational.
     */
    bool is_active() const;

    /**
     * @brief Present a hardware-decoded frame with zero-copy GPU import.
     * @param frame AVFrame from FFmpeg, may be hardware (VideoToolbox/VAAPI/D3D11) or software.
     * @param width Output width.
     * @param height Output height.
     * @param ptsUs Presentation timestamp in microseconds (stream time), 0 if unknown.
     * @param overlayPixels Optional ARGB overlay pixels (straight alpha, BGRA byte order).
     * @param overlayWidth Overlay texture width.
     * @param overlayHeight Overlay texture height.
     * @param overlayRect Position and size of overlay in output coordinates.
     * @return True if the frame was presented successfully.
     */
    bool present(AVFrame *frame, int width, int height, int64_t ptsUs = 0,
                 const uint8_t *overlayPixels = nullptr, int overlayWidth = 0, int overlayHeight = 0,
                 const OverlayRect *overlayRect = nullptr);

    /**
     * @brief Release GPU resources and shutdown the presenter.
     */
    void shutdown();

    /**
     * @brief Get a description of the active backend.
     * @return Backend name (e.g., "Metal", "Vulkan").
     */
    std::string backend_name() const;

    /**
     * @brief Check if HDR output is currently active.
     * @return True if HDR mode is enabled.
     */
    bool is_hdr_active() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
  };

}  // namespace streaming

#endif  // SUNSHINE_PLACEBO

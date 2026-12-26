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
   * @brief Optional overlay data for compositing.
   */
  struct OverlayData {
    const uint8_t *pixels = nullptr;  ///< ARGB pixels (straight alpha, BGRA byte order).
    int width = 0;                    ///< Texture width.
    int height = 0;                   ///< Texture height.
    OverlayRect rect = {};            ///< Position and size in output coordinates.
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
     * @param overlay Optional overlay data for compositing, nullptr if none.
     * @return True if the frame was presented successfully.
     */
    bool present(AVFrame *frame, const OverlayData *overlay = nullptr);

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

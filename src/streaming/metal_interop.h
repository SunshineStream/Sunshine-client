/**
 * @file src/streaming/metal_interop.h
 * @brief C interface for Metal texture cache (zero-copy VideoToolbox import).
 */
#pragma once

#if defined(__APPLE__)

#include <stddef.h>
#include <stdint.h>
#include <CoreVideo/CoreVideo.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MetalTextureCache* MetalTextureCacheRef;
typedef struct MetalTexture* MetalTextureRef;

/**
 * Create Metal texture cache, optionally using Metal device from MoltenVK.
 */
MetalTextureCacheRef mtl_cache_create(void* vk_instance, void* vk_device, void* vk_get_proc_addr);

/**
 * Destroy texture cache.
 */
void mtl_cache_destroy(MetalTextureCacheRef cache);

/**
 * Flush cache (release unused textures).
 */
void mtl_cache_flush(MetalTextureCacheRef cache);

/**
 * Create Metal texture from CVPixelBuffer plane.
 * Returns texture handle or NULL on failure.
 */
MetalTextureRef mtl_texture_create(MetalTextureCacheRef cache,
                                   CVPixelBufferRef pixbuf,
                                   size_t plane_index,
                                   size_t* out_width,
                                   size_t* out_height);

/**
 * Get MTLTexture pointer for Vulkan import (PL_HANDLE_MTL_TEX).
 */
void* mtl_texture_get_ptr(MetalTextureRef texture);

/**
 * Release texture.
 */
void mtl_texture_release(MetalTextureRef texture);

/**
 * Create a CAMetalLayer attached to SDL window's view, returning layer pointer.
 * This creates our own layer without modifying SDL's internal state.
 */
void* mtl_create_layer_for_window(void* sdl_window, uint32_t* out_width, uint32_t* out_height);

/**
 * Destroy the CAMetalLayer created by mtl_create_layer_for_window.
 */
void mtl_destroy_layer(void* layer);

/**
 * Resize the CAMetalLayer to match current window size.
 * Call this when window size changes (e.g., fullscreen toggle).
 */
void mtl_resize_layer(void* layer, void* sdl_window);

/**
 * Create VkSurfaceKHR from CAMetalLayer.
 */
uint64_t mtl_create_vulkan_surface(void* vk_instance, void* layer, void* vk_get_proc_addr);

/**
 * Enable Extended Dynamic Range (EDR) on CAMetalLayer for HDR content.
 * @param layer CAMetalLayer pointer from mtl_create_layer_for_window.
 * @param enable True to enable EDR (HDR), false for SDR.
 * @param pixel_format 0 for BGRA8 (SDR), 1 for RGBA16Float (HDR).
 */
void mtl_set_edr_enabled(void* layer, bool enable, int pixel_format);

/**
 * Check if display supports EDR/HDR.
 * @param layer CAMetalLayer pointer.
 * @return True if EDR is supported.
 */
bool mtl_is_edr_supported(void* layer);

/**
 * Enable display sync (vsync) on SDL window's Vulkan Metal layer.
 * Call this after SDL_Vulkan_CreateSurface to enable vsync.
 * @param sdl_window SDL_Window pointer.
 * @param enabled True to enable vsync, false to disable.
 */
void mtl_set_display_sync_enabled(void* sdl_window, bool enabled);

#ifdef __cplusplus
}
#endif

#endif

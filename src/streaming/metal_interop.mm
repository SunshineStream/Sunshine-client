/**
 * @file src/streaming/metal_interop.mm
 * @brief Metal texture cache for zero-copy VideoToolbox → Vulkan import.
 *        Also provides CAMetalLayer management for Vulkan surface creation
 *        without corrupting SDL's internal window state.
 */

#if defined(__APPLE__)

#import <Metal/Metal.h>
#import <CoreVideo/CoreVideo.h>
#import <QuartzCore/CAMetalLayer.h>
#import <AppKit/AppKit.h>

#include "metal_interop.h"

#include <vulkan/vulkan.h>
#include <vulkan/vulkan_metal.h>
#define HAVE_MOLTENVK 1

#include <SDL3/SDL.h>

struct MetalTextureCache {
    id<MTLDevice> device;
    CVMetalTextureCacheRef cache;
};

struct MetalTexture {
    CVMetalTextureRef ref;
};

MetalTextureCacheRef mtl_cache_create(void* vk_instance, void* vk_device, void* vk_get_proc_addr) {
    id<MTLDevice> device = nil;
    
#if HAVE_MOLTENVK
    // Get Metal device from MoltenVK if available
    if (vk_instance && vk_device && vk_get_proc_addr) {
        auto getProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(vk_get_proc_addr);
        auto exportMetal = reinterpret_cast<PFN_vkExportMetalObjectsEXT>(
            getProc(static_cast<VkInstance>(vk_instance), "vkExportMetalObjectsEXT"));
        
        if (exportMetal) {
            VkExportMetalDeviceInfoEXT deviceInfo = {
                .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_DEVICE_INFO_EXT,
                .pNext = nullptr,
                .mtlDevice = nil,
            };
            VkExportMetalObjectsInfoEXT info = {
                .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT,
                .pNext = &deviceInfo,
            };
            exportMetal(static_cast<VkDevice>(vk_device), &info);
            device = deviceInfo.mtlDevice;
        }
    }
#endif
    
    if (!device) {
        device = MTLCreateSystemDefaultDevice();
    }
    if (!device) {
        return nullptr;
    }
    
    CVMetalTextureCacheRef cv_cache = nullptr;
    CVReturn err = CVMetalTextureCacheCreate(kCFAllocatorDefault, nil, device, nil, &cv_cache);
    if (err != kCVReturnSuccess || !cv_cache) {
        return nullptr;
    }
    
    auto cache = new MetalTextureCache();
    cache->device = device;
    cache->cache = cv_cache;
    return cache;
}

void mtl_cache_destroy(MetalTextureCacheRef cache) {
    if (!cache) return;
    if (cache->cache) CFRelease(cache->cache);
    delete cache;
}

void mtl_cache_flush(MetalTextureCacheRef cache) {
    if (cache && cache->cache) {
        CVMetalTextureCacheFlush(cache->cache, 0);
    }
}

MetalTextureRef mtl_texture_create(MetalTextureCacheRef cache,
                                   CVPixelBufferRef pixbuf,
                                   size_t plane_index,
                                   size_t* out_width,
                                   size_t* out_height) {
    if (!cache || !cache->cache || !pixbuf) return nullptr;
    
    bool planar = CVPixelBufferIsPlanar(pixbuf);
    size_t w = planar ? CVPixelBufferGetWidthOfPlane(pixbuf, plane_index) 
                      : CVPixelBufferGetWidth(pixbuf);
    size_t h = planar ? CVPixelBufferGetHeightOfPlane(pixbuf, plane_index) 
                      : CVPixelBufferGetHeight(pixbuf);
    
    if (out_width) *out_width = w;
    if (out_height) *out_height = h;
    
    // NV12: plane 0 = Y (R8), plane 1 = UV (RG8)
    MTLPixelFormat fmt = (plane_index == 0) ? MTLPixelFormatR8Unorm : MTLPixelFormatRG8Unorm;
    
    // Handle 10-bit formats
    OSType pixfmt = CVPixelBufferGetPixelFormatType(pixbuf);
    if (pixfmt == kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange ||
        pixfmt == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange) {
        fmt = (plane_index == 0) ? MTLPixelFormatR16Unorm : MTLPixelFormatRG16Unorm;
    }
    
    CVMetalTextureRef cv_tex = nullptr;
    CVReturn err = CVMetalTextureCacheCreateTextureFromImage(
        kCFAllocatorDefault, cache->cache, pixbuf, nil, fmt, w, h, plane_index, &cv_tex);
    
    if (err != kCVReturnSuccess || !cv_tex) {
        return nullptr;
    }
    
    auto tex = new MetalTexture();
    tex->ref = cv_tex;
    return tex;
}

void* mtl_texture_get_ptr(MetalTextureRef texture) {
    if (!texture || !texture->ref) return nullptr;
    return (__bridge void*)CVMetalTextureGetTexture(texture->ref);
}

void mtl_texture_release(MetalTextureRef texture) {
    if (!texture) return;
    if (texture->ref) CFRelease(texture->ref);
    delete texture;
}

// ============================================================================
// CAMetalLayer Management for Vulkan Surface
// ============================================================================

void* mtl_create_layer_for_window(void* sdl_window, uint32_t* out_width, uint32_t* out_height) {
    if (!sdl_window) return nullptr;
    
    SDL_Window *window = static_cast<SDL_Window*>(sdl_window);
    
    // Get the native NSWindow from SDL
    NSWindow *ns_window = (__bridge NSWindow*)SDL_GetPointerProperty(
        SDL_GetWindowProperties(window),
        SDL_PROP_WINDOW_COCOA_WINDOW_POINTER,
        nullptr
    );
    if (!ns_window) {
        return nullptr;
    }
    
    NSView *content_view = [ns_window contentView];
    if (!content_view) {
        return nullptr;
    }
    
    // Ensure the view is layer-backed
    [content_view setWantsLayer:YES];
    CALayer *root_layer = [content_view layer];
    if (!root_layer) {
        return nullptr;
    }
    
    // Create our own CAMetalLayer
    CAMetalLayer *metal_layer = [CAMetalLayer layer];
    metal_layer.device = MTLCreateSystemDefaultDevice();
    metal_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    metal_layer.framebufferOnly = NO;
    metal_layer.contentsScale = [ns_window backingScaleFactor];
    metal_layer.opaque = YES;
    
    // Match the content view's bounds
    CGRect bounds = [content_view bounds];
    metal_layer.frame = bounds;
    
    // Set the drawable size in pixels
    CGSize drawableSize;
    drawableSize.width = bounds.size.width * metal_layer.contentsScale;
    drawableSize.height = bounds.size.height * metal_layer.contentsScale;
    metal_layer.drawableSize = drawableSize;
    
    // Position on top with high z-position
    metal_layer.zPosition = 1000;
    
    // Add as sublayer - keeps SDL's layer intact underneath
    [root_layer addSublayer:metal_layer];
    
    if (out_width) {
        *out_width = static_cast<uint32_t>(drawableSize.width);
    }
    if (out_height) {
        *out_height = static_cast<uint32_t>(drawableSize.height);
    }
    
    // Retain so it survives until mtl_destroy_layer
    return (__bridge_retained void*)metal_layer;
}

void mtl_destroy_layer(void* layer) {
    if (!layer) return;
    
    CAMetalLayer *metal_layer = (__bridge_transfer CAMetalLayer*)layer;
    [metal_layer removeFromSuperlayer];
    // ARC releases the layer when metal_layer goes out of scope
}

void mtl_resize_layer(void* layer, void* sdl_window) {
    if (!layer || !sdl_window) return;
    
    CAMetalLayer *metal_layer = (__bridge CAMetalLayer*)layer;
    SDL_Window *window = static_cast<SDL_Window*>(sdl_window);
    
    // Get the native NSWindow from SDL
    NSWindow *ns_window = (__bridge NSWindow*)SDL_GetPointerProperty(
        SDL_GetWindowProperties(window),
        SDL_PROP_WINDOW_COCOA_WINDOW_POINTER,
        nullptr
    );
    if (!ns_window) return;
    
    NSView *content_view = [ns_window contentView];
    if (!content_view) return;
    
    // Update scale factor (may change between displays)
    metal_layer.contentsScale = [ns_window backingScaleFactor];
    
    // Update frame to match content view
    CGRect bounds = [content_view bounds];
    metal_layer.frame = bounds;
    
    // Update drawable size in pixels
    CGSize drawableSize;
    drawableSize.width = bounds.size.width * metal_layer.contentsScale;
    drawableSize.height = bounds.size.height * metal_layer.contentsScale;
    metal_layer.drawableSize = drawableSize;
}

uint64_t mtl_create_vulkan_surface(void* vk_instance, void* layer, void* vk_get_proc_addr) {
    if (!vk_instance || !layer || !vk_get_proc_addr) return 0;
    
    VkInstance instance = static_cast<VkInstance>(vk_instance);
    CAMetalLayer *metal_layer = (__bridge CAMetalLayer*)layer;
    auto getProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(vk_get_proc_addr);
    
    // Get the vkCreateMetalSurfaceEXT function
    auto createMetalSurface = reinterpret_cast<PFN_vkCreateMetalSurfaceEXT>(
        getProc(instance, "vkCreateMetalSurfaceEXT")
    );
    if (!createMetalSurface) {
        return 0;
    }
    
    VkMetalSurfaceCreateInfoEXT create_info = {
        .sType = VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .flags = 0,
        .pLayer = metal_layer,
    };
    
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkResult result = createMetalSurface(instance, &create_info, nullptr, &surface);
    if (result != VK_SUCCESS) {
        return 0;
    }
    
    return reinterpret_cast<uint64_t>(surface);
}

void mtl_set_edr_enabled(void* layer, bool enable, int pixel_format) {
    if (!layer) return;
    
    CAMetalLayer *metal_layer = (__bridge CAMetalLayer*)layer;
    
    if (enable) {
        // Enable EDR for HDR content
        metal_layer.wantsExtendedDynamicRangeContent = YES;
        
        // Use appropriate pixel format and colorspace for HDR
        if (pixel_format == 1) {
            // RGBA16Float for HDR - supports full HDR range
            metal_layer.pixelFormat = MTLPixelFormatRGBA16Float;
            metal_layer.colorspace = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);
        } else {
            // BGR10A2 for HDR10/PQ content
            metal_layer.pixelFormat = MTLPixelFormatBGR10A2Unorm;
            if (@available(macOS 11.0, *)) {
                metal_layer.colorspace = CGColorSpaceCreateWithName(kCGColorSpaceITUR_2100_PQ);
            } else {
                metal_layer.colorspace = CGColorSpaceCreateWithName(kCGColorSpaceITUR_2020);
            }
        }
    } else {
        // SDR mode
        metal_layer.wantsExtendedDynamicRangeContent = NO;
        metal_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        metal_layer.colorspace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    }
}

bool mtl_is_edr_supported(void* layer) {
    if (!layer) return false;
    
    CAMetalLayer *metal_layer = (__bridge CAMetalLayer*)layer;
    
    // Check if the device supports EDR
    id<MTLDevice> device = metal_layer.device;
    if (!device) return false;
    
    // Check if we're on a display that supports EDR
    // EDR is available on macOS 10.11.2+ but useful only on HDR displays
    NSScreen *screen = [NSScreen mainScreen];
    if (@available(macOS 10.15, *)) {
        // maximumExtendedDynamicRangeColorComponentValue > 1.0 indicates HDR support
        if (screen.maximumExtendedDynamicRangeColorComponentValue > 1.0) {
            return true;
        }
    }
    
    // On older macOS, EDR is still available but display may not be HDR
    return true;  // Allow enabling, let the display handle it
}

#endif

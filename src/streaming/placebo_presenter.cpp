/**
 * @file src/streaming/placebo_presenter.cpp
 * @brief GPU-accelerated video presentation using libplacebo with Vulkan.
 *
 * Zero-copy hardware frame import:
 * - macOS: CVMetalTextureCache → MTLTexture → PL_HANDLE_MTL_TEX
 * - Linux: DMA-BUF via PL_HANDLE_DMA_BUF (VAAPI/V4L2)
 * - Fallback: Fast GPU upload for software frames
 */

#ifdef SUNSHINE_PLACEBO

#include "src/streaming/placebo_presenter.h"
#include "src/logging/logger.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <atomic>

#if defined(__APPLE__)
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_metal.h>
#include <mach-o/dyld.h>
#include <libgen.h>
#include <unistd.h>
#include <dlfcn.h>
#include <objc/runtime.h>
#include <objc/message.h>

static void* g_moltenvk_handle = nullptr;
static PFN_vkGetInstanceProcAddr g_vkGetInstanceProcAddr = nullptr;
#endif

#include <libplacebo/vulkan.h>
#include <libplacebo/renderer.h>
#include <libplacebo/shaders/colorspace.h>
#include <libplacebo/swapchain.h>

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
#include <libavutil/hwcontext.h>
#include <libavutil/mastering_display_metadata.h>
}

#if defined(__APPLE__)
  #include "metal_interop.h"
  extern "C" {
  #include <libavutil/hwcontext_videotoolbox.h>
  }
  #define HAVE_VIDEOTOOLBOX 1
#elif defined(__linux__)
  extern "C" {
  #include <libavutil/hwcontext_drm.h>
  }
  #define HAVE_DMABUF 1
#endif

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

/**
 * @brief Return the platform monotonic clock value in microseconds.
 */
extern "C" std::uint64_t PltGetMicroseconds(void);

namespace streaming {

// ============================================================================
// Imported Frame
// ============================================================================

struct ImportedFrame {
    pl_tex tex[4] = {};
    int num_planes = 0;
    
    void destroy(pl_gpu gpu) {
        for (int i = 0; i < num_planes; i++) {
            if (tex[i]) {
#if HAVE_VIDEOTOOLBOX
                // Release MetalTextureRef stored in user_data
                if (tex[i]->params.user_data) {
                    mtl_texture_release(static_cast<MetalTextureRef>(tex[i]->params.user_data));
                }
#endif
                pl_tex_destroy(gpu, &tex[i]);
            }
        }
        num_planes = 0;
    }
};

static void build_pl_frame(pl_frame *out, ImportedFrame &imported,
                           int width, int height, bool is_nv12) {
    *out = (pl_frame){0};
    out->num_planes = imported.num_planes;
    
    if (is_nv12 && imported.num_planes == 2) {
        out->planes[0].texture = imported.tex[0];
        out->planes[0].components = 1;
        out->planes[0].component_mapping[0] = 0;
        
        out->planes[1].texture = imported.tex[1];
        out->planes[1].components = 2;
        out->planes[1].component_mapping[0] = 1;
        out->planes[1].component_mapping[1] = 2;
    } else {
        for (int i = 0; i < imported.num_planes; i++) {
            out->planes[i].texture = imported.tex[i];
            out->planes[i].components = 1;
            out->planes[i].component_mapping[0] = i;
        }
    }
    
    // Default to BT.709 SDR - will be overridden by apply_hdr_metadata if HDR
    out->repr.sys = PL_COLOR_SYSTEM_BT_709;
    out->repr.levels = PL_COLOR_LEVELS_LIMITED;
    out->color = pl_color_space_bt709;
    out->crop = {0, 0, static_cast<float>(width), static_cast<float>(height)};
}

/**
 * @brief Apply HDR metadata from AVFrame to pl_frame.
 * Returns true if frame is HDR (10-bit with HDR transfer).
 */
static bool apply_hdr_metadata(pl_frame *frame, const AVFrame *avframe) {
    bool is_hdr = false;
    
    // Check color primaries
    switch (avframe->color_primaries) {
        case AVCOL_PRI_BT2020:
            frame->color.primaries = PL_COLOR_PRIM_BT_2020;
            break;
        case AVCOL_PRI_BT709:
        default:
            frame->color.primaries = PL_COLOR_PRIM_BT_709;
            break;
    }
    
    // Check transfer characteristics (this determines if it's HDR)
    switch (avframe->color_trc) {
        case AVCOL_TRC_SMPTE2084:  // PQ (HDR10)
            frame->color.transfer = PL_COLOR_TRC_PQ;
            is_hdr = true;
            break;
        case AVCOL_TRC_ARIB_STD_B67:  // HLG
            frame->color.transfer = PL_COLOR_TRC_HLG;
            is_hdr = true;
            break;
        case AVCOL_TRC_BT709:
        case AVCOL_TRC_IEC61966_2_1:  // sRGB
        default:
            frame->color.transfer = PL_COLOR_TRC_BT_1886;
            break;
    }
    
    // Check color space/matrix
    switch (avframe->colorspace) {
        case AVCOL_SPC_BT2020_NCL:
        case AVCOL_SPC_BT2020_CL:
            frame->repr.sys = PL_COLOR_SYSTEM_BT_2020_NC;
            break;
        case AVCOL_SPC_BT709:
        default:
            frame->repr.sys = PL_COLOR_SYSTEM_BT_709;
            break;
    }
    
    // Check color range
    if (avframe->color_range == AVCOL_RANGE_JPEG) {
        frame->repr.levels = PL_COLOR_LEVELS_FULL;
    } else {
        frame->repr.levels = PL_COLOR_LEVELS_LIMITED;
    }
    
    // Extract mastering display metadata (HDR10 static metadata)
    AVFrameSideData *mdm_sd = av_frame_get_side_data(avframe, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA);
    if (mdm_sd) {
        const AVMasteringDisplayMetadata *mdm = 
            reinterpret_cast<const AVMasteringDisplayMetadata*>(mdm_sd->data);
        
        if (mdm->has_luminance) {
            // Convert from av_q2d (which gives cd/m²) to pl_hdr_metadata
            frame->color.hdr.max_luma = static_cast<float>(av_q2d(mdm->max_luminance));
            frame->color.hdr.min_luma = static_cast<float>(av_q2d(mdm->min_luminance));
            
            // If min_luma is 0, use a small value to indicate infinite contrast
            if (frame->color.hdr.min_luma == 0.0f) {
                frame->color.hdr.min_luma = PL_COLOR_HDR_BLACK;
            }
        }
        
        if (mdm->has_primaries) {
            // Display primaries in CIE 1931 xy coordinates
            frame->color.hdr.prim.red.x = static_cast<float>(av_q2d(mdm->display_primaries[0][0]));
            frame->color.hdr.prim.red.y = static_cast<float>(av_q2d(mdm->display_primaries[0][1]));
            frame->color.hdr.prim.green.x = static_cast<float>(av_q2d(mdm->display_primaries[1][0]));
            frame->color.hdr.prim.green.y = static_cast<float>(av_q2d(mdm->display_primaries[1][1]));
            frame->color.hdr.prim.blue.x = static_cast<float>(av_q2d(mdm->display_primaries[2][0]));
            frame->color.hdr.prim.blue.y = static_cast<float>(av_q2d(mdm->display_primaries[2][1]));
            frame->color.hdr.prim.white.x = static_cast<float>(av_q2d(mdm->white_point[0]));
            frame->color.hdr.prim.white.y = static_cast<float>(av_q2d(mdm->white_point[1]));
        }
    }
    
    // Extract content light level (MaxCLL, MaxFALL)
    AVFrameSideData *cll_sd = av_frame_get_side_data(avframe, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL);
    if (cll_sd) {
        const AVContentLightMetadata *cll = 
            reinterpret_cast<const AVContentLightMetadata*>(cll_sd->data);
        
        frame->color.hdr.max_cll = static_cast<float>(cll->MaxCLL);
        frame->color.hdr.max_fall = static_cast<float>(cll->MaxFALL);
    }
    
    return is_hdr;
}

// ============================================================================
// Format Utilities (Cross-Platform)
// ============================================================================

/**
 * @brief Find a 2-component 8-bit format for NV12 UV plane.
 *
 * MoltenVK doesn't expose RG8 through pl_find_fmt's standard query,
 * so we fall back to searching all formats explicitly.
 */
static pl_fmt find_rg8_format(pl_gpu gpu) {
    // Try standard lookup first
    pl_fmt rg8 = pl_find_fmt(gpu, PL_FMT_UNORM, 2, 16, 8, PL_FMT_CAP_SAMPLEABLE);
    if (rg8) return rg8;
    
    // Search through all formats for a 2-component 8-bit format
    for (int i = 0; i < gpu->num_formats; i++) {
        pl_fmt f = gpu->formats[i];
        if (f->num_components == 2 && 
            f->component_depth[0] == 8 && 
            f->component_depth[1] == 8 &&
            (f->caps & PL_FMT_CAP_SAMPLEABLE)) {
            return f;
        }
    }
    return nullptr;
}

// ============================================================================
// macOS VideoToolbox Import (CVMetalTextureCache → MTLTexture)
// Uses metal_interop.mm for Objective-C code
// ============================================================================

#if HAVE_VIDEOTOOLBOX
static bool import_videotoolbox(pl_gpu gpu, MetalTextureCacheRef mtl_cache,
                                 AVFrame *frame, ImportedFrame *out) {
    CVPixelBufferRef pixbuf = reinterpret_cast<CVPixelBufferRef>(frame->data[3]);
    if (!pixbuf || !mtl_cache) return false;
    
    size_t plane_count = CVPixelBufferIsPlanar(pixbuf) 
                         ? CVPixelBufferGetPlaneCount(pixbuf) : 1;
    if (plane_count > 4) return false;
    
    // Check if this is a 10-bit format
    OSType pixfmt = CVPixelBufferGetPixelFormatType(pixbuf);
    bool is_10bit = (pixfmt == kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange ||
                     pixfmt == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange);
    
    // Find appropriate formats based on bit depth
    pl_fmt fmt_y, fmt_uv;
    if (is_10bit) {
        // 10-bit: use R16/RG16 formats
        fmt_y = pl_find_named_fmt(gpu, "r16");
        if (!fmt_y) fmt_y = pl_find_fmt(gpu, PL_FMT_UNORM, 1, 16, 16, PL_FMT_CAP_SAMPLEABLE);
        fmt_uv = pl_find_named_fmt(gpu, "rg16");
        if (!fmt_uv) fmt_uv = pl_find_fmt(gpu, PL_FMT_UNORM, 2, 32, 16, PL_FMT_CAP_SAMPLEABLE);
    } else {
        // 8-bit: use R8/RG8 formats
        fmt_y = pl_find_named_fmt(gpu, "r8");
        if (!fmt_y) fmt_y = pl_find_fmt(gpu, PL_FMT_UNORM, 1, 8, 8, PL_FMT_CAP_SAMPLEABLE);
        fmt_uv = pl_find_named_fmt(gpu, "rg8");
        if (!fmt_uv) fmt_uv = find_rg8_format(gpu);
    }
    
    if (!fmt_y || !fmt_uv) return false;
    
    out->num_planes = static_cast<int>(plane_count);
    
    for (size_t i = 0; i < plane_count; i++) {
        size_t w, h;
        MetalTextureRef mtl_tex = mtl_texture_create(mtl_cache, pixbuf, i, &w, &h);
        if (!mtl_tex) {
            out->destroy(gpu);
            return false;
        }
        
        void* mtl_ptr = mtl_texture_get_ptr(mtl_tex);
        if (!mtl_ptr) {
            mtl_texture_release(mtl_tex);
            out->destroy(gpu);
            return false;
        }
        
        struct pl_tex_params params = {0};
        params.w = static_cast<int>(w);
        params.h = static_cast<int>(h);
        params.format = (i == 0) ? fmt_y : fmt_uv;
        params.sampleable = true;
        params.import_handle = PL_HANDLE_MTL_TEX;
        params.shared_mem.handle.handle = mtl_ptr;
        // Store MetalTextureRef in user_data to release after render
        params.user_data = mtl_tex;
        
        out->tex[i] = pl_tex_create(gpu, &params);
        if (!out->tex[i]) {
            mtl_texture_release(mtl_tex);
            out->destroy(gpu);
            return false;
        }
    }
    
    return true;
}
#endif

// ============================================================================
// Linux DMA-BUF Import (VAAPI/V4L2)
// ============================================================================

#if HAVE_DMABUF
static bool import_dmabuf(pl_gpu gpu, AVFrame *frame, ImportedFrame *out) {
    const AVDRMFrameDescriptor *desc = 
        reinterpret_cast<const AVDRMFrameDescriptor*>(frame->data[0]);
    if (!desc) return false;
    
    pl_fmt fmt_r8 = pl_find_fmt(gpu, PL_FMT_UNORM, 1, 8, 8, PL_FMT_CAP_SAMPLEABLE);
    pl_fmt fmt_rg8 = pl_find_fmt(gpu, PL_FMT_UNORM, 2, 16, 8, PL_FMT_CAP_SAMPLEABLE);
    if (!fmt_r8 || !fmt_rg8) return false;
    
    int idx = 0;
    for (int layer = 0; layer < desc->nb_layers && idx < 4; layer++) {
        for (int p = 0; p < desc->layers[layer].nb_planes && idx < 4; p++) {
            int obj = desc->layers[layer].planes[p].object_index;
            
            struct pl_tex_params params = {0};
            params.w = (idx == 0) ? frame->width : frame->width / 2;
            params.h = (idx == 0) ? frame->height : frame->height / 2;
            params.format = (idx == 0) ? fmt_r8 : fmt_rg8;
            params.sampleable = true;
            params.import_handle = PL_HANDLE_DMA_BUF;
            params.shared_mem.handle.fd = desc->objects[obj].fd;
            params.shared_mem.size = desc->objects[obj].size;
            params.shared_mem.offset = desc->layers[layer].planes[p].offset;
            params.shared_mem.stride_w = desc->layers[layer].planes[p].pitch;
            params.shared_mem.drm_format_mod = desc->objects[obj].format_modifier;
            
            out->tex[idx] = pl_tex_create(gpu, &params);
            if (!out->tex[idx]) {
                out->destroy(gpu);
                return false;
            }
            idx++;
        }
    }
    out->num_planes = idx;
    return idx > 0;
}
#endif

// ============================================================================
// MoltenVK ICD Setup (macOS)
// ============================================================================

#if defined(__APPLE__)
static bool setup_moltenvk_icd() {
    // Get the executable path
    char exe_path[PATH_MAX];
    uint32_t size = sizeof(exe_path);
    if (_NSGetExecutablePath(exe_path, &size) != 0) {
        return false;
    }
    
    // Resolve symlinks
    char real_path[PATH_MAX];
    if (!realpath(exe_path, real_path)) {
        return false;
    }
    
    // Build path to bundled MoltenVK dylib
    // Executable is at: .app/Contents/MacOS/SunshineClient
    // MoltenVK is at: .app/Contents/Resources/vulkan/icd.d/libMoltenVK.dylib
    char *dir = dirname(real_path);  // .app/Contents/MacOS
    char dylib_path[PATH_MAX];
    snprintf(dylib_path, sizeof(dylib_path), "%s/../Resources/vulkan/icd.d/libMoltenVK.dylib", dir);
    
    // Canonicalize the path
    char final_path[PATH_MAX];
    if (!realpath(dylib_path, final_path)) {
        // MoltenVK not bundled, may be installed system-wide
        return false;
    }
    
    // Load MoltenVK directly
    g_moltenvk_handle = dlopen(final_path, RTLD_NOW | RTLD_LOCAL);
    if (!g_moltenvk_handle) {
        return false;
    }
    
    // Suppress MoltenVK info logging spam
    setenv("MVK_CONFIG_LOG_LEVEL", "1", 0);  // 0=off, 1=error, 2=warn, 3=info, 4=debug
    
    // Get vkGetInstanceProcAddr
    g_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)dlsym(g_moltenvk_handle, "vkGetInstanceProcAddr");
    if (!g_vkGetInstanceProcAddr) {
        dlclose(g_moltenvk_handle);
        g_moltenvk_handle = nullptr;
        return false;
    }
    
    logging::info("placebo", "Loaded bundled MoltenVK");
    return true;
}
#endif

// ============================================================================
// Presenter Implementation
// ============================================================================

struct PlaceboPresenter::Impl {
    pl_log log = nullptr;
    pl_vk_inst vk_inst = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    pl_vulkan vulkan = nullptr;
    pl_swapchain swapchain = nullptr;
    pl_renderer renderer = nullptr;
    
    pl_tex upload_tex[4] = {};
    int upload_width = 0;
    int upload_height = 0;
    
    // Overlay texture for UI compositing
    pl_tex overlay_tex = nullptr;
    int overlay_tex_width = 0;
    int overlay_tex_height = 0;
    
    // Cached format lookups (avoid repeated searches)
    pl_fmt fmt_r8 = nullptr;
    pl_fmt fmt_rg8 = nullptr;
    
#if HAVE_VIDEOTOOLBOX
    MetalTextureCacheRef mtl_cache = nullptr;
    void* mtl_layer = nullptr;  // Our own CAMetalLayer to avoid SDL conflicts
#endif
    
    bool can_zero_copy = false;
    uint64_t frames_zero_copy = 0;
    uint64_t frames_uploaded = 0;
    
    // HDR state
    bool hdr_enabled = false;
    pl_color_space last_colorspace = {};
    
    SDL_Window *window = nullptr;
    bool initialized = false;
    std::atomic<bool> shutting_down{false};
    
    ~Impl() { shutdown(); }
    
    void shutdown() {
        if (!initialized && !vulkan) return;
        
        // Signal that we're shutting down (prevents new frames)
        shutting_down.store(true, std::memory_order_release);
        initialized = false;
        
        // Reset cached formats
        fmt_r8 = nullptr;
        fmt_rg8 = nullptr;
        
        // Wait for GPU to finish all pending work
        if (vulkan && vulkan->gpu) {
            pl_gpu_finish(vulkan->gpu);
        }
        
        // Destroy in reverse order of creation
        if (renderer) {
            pl_renderer_destroy(&renderer);
            renderer = nullptr;
        }
        
        if (vulkan && vulkan->gpu) {
            for (auto &tex : upload_tex) {
                if (tex) pl_tex_destroy(vulkan->gpu, &tex);
            }
            if (overlay_tex) {
                pl_tex_destroy(vulkan->gpu, &overlay_tex);
                overlay_tex = nullptr;
            }
        }
        
        if (swapchain) {
            pl_swapchain_destroy(&swapchain);
            swapchain = nullptr;
        }
        
#if HAVE_VIDEOTOOLBOX
        // Destroy Metal cache before Vulkan device
        if (mtl_cache) {
            mtl_cache_flush(mtl_cache);
            mtl_cache_destroy(mtl_cache);
            mtl_cache = nullptr;
        }
#endif
        
        if (vulkan) {
            pl_vulkan_destroy(&vulkan);
            vulkan = nullptr;
        }
        
        if (surface && vk_inst && vk_inst->instance) {
            vkDestroySurfaceKHR(vk_inst->instance, surface, nullptr);
            surface = VK_NULL_HANDLE;
        }
        
#if HAVE_VIDEOTOOLBOX
        // Destroy our custom Metal layer after Vulkan surface is gone
        if (mtl_layer) {
            mtl_destroy_layer(mtl_layer);
            mtl_layer = nullptr;
        }
#endif
        
        if (vk_inst) {
            pl_vk_inst_destroy(&vk_inst);
            vk_inst = nullptr;
        }
        
        if (log) {
            pl_log_destroy(&log);
            log = nullptr;
        }
    }
    
    void init_zero_copy() {
        if (!vulkan || !vulkan->gpu) return;
        
        // Cache format lookups for faster frame import
        fmt_r8 = pl_find_named_fmt(vulkan->gpu, "r8");
        if (!fmt_r8) fmt_r8 = pl_find_fmt(vulkan->gpu, PL_FMT_UNORM, 1, 8, 8, PL_FMT_CAP_SAMPLEABLE);
        fmt_rg8 = pl_find_named_fmt(vulkan->gpu, "rg8");
        if (!fmt_rg8) fmt_rg8 = find_rg8_format(vulkan->gpu);
        
#if HAVE_VIDEOTOOLBOX
        if (vulkan->gpu->import_caps.tex & PL_HANDLE_MTL_TEX) {
            mtl_cache = mtl_cache_create(
                const_cast<void*>(reinterpret_cast<const void*>(vk_inst->instance)),
                const_cast<void*>(reinterpret_cast<const void*>(vulkan->device)),
                reinterpret_cast<void*>(vk_inst->get_proc_addr));
            if (mtl_cache) {
                can_zero_copy = true;
                logging::info("placebo", "Zero-copy: Metal texture cache ready");
            }
        }
#endif
#if HAVE_DMABUF
        if (vulkan->gpu->import_caps.tex & PL_HANDLE_DMA_BUF) {
            can_zero_copy = true;
            logging::info("placebo", "Zero-copy: DMA-BUF import ready");
        }
#endif
        if (!can_zero_copy) {
            logging::info("placebo", "Using GPU upload path");
        }
    }
    
    bool try_import_hw(AVFrame *frame, ImportedFrame *imported, bool *is_nv12) {
        if (!frame->hw_frames_ctx || !can_zero_copy) return false;
        
        auto hw = reinterpret_cast<AVHWFramesContext*>(frame->hw_frames_ctx->data);
        *is_nv12 = (hw->sw_format == AV_PIX_FMT_NV12);
        
#if HAVE_VIDEOTOOLBOX
        if (hw->format == AV_PIX_FMT_VIDEOTOOLBOX && mtl_cache) {
            return import_videotoolbox(vulkan->gpu, mtl_cache, frame, imported);
        }
#endif
#if HAVE_DMABUF
        if (hw->format == AV_PIX_FMT_VAAPI || hw->format == AV_PIX_FMT_DRM_PRIME) {
            return import_dmabuf(vulkan->gpu, frame, imported);
        }
#endif
        return false;
    }
    
    bool ensure_upload_tex(int w, int h, int num_planes, bool is_nv12) {
        if (upload_tex[0] && upload_width == w && upload_height == h) return true;
        
        for (auto &tex : upload_tex) pl_tex_destroy(vulkan->gpu, &tex);
        
        // Use cached formats when available
        pl_fmt r8 = fmt_r8 ? fmt_r8 : pl_find_fmt(vulkan->gpu, PL_FMT_UNORM, 1, 8, 8, PL_FMT_CAP_SAMPLEABLE);
        pl_fmt rg8 = fmt_rg8 ? fmt_rg8 : find_rg8_format(vulkan->gpu);
        if (!r8 || (is_nv12 && !rg8)) return false;
        
        int pw[] = {w, w/2, w/2, 0};
        int ph[] = {h, h/2, h/2, 0};
        
        for (int i = 0; i < num_planes; i++) {
            struct pl_tex_params p = {0};
            p.w = pw[i];
            p.h = ph[i];
            p.format = (is_nv12 && i == 1) ? rg8 : r8;
            p.sampleable = true;
            p.host_writable = true;
            
            upload_tex[i] = pl_tex_create(vulkan->gpu, &p);
            if (!upload_tex[i]) {
                for (int j = 0; j < i; j++) pl_tex_destroy(vulkan->gpu, &upload_tex[j]);
                return false;
            }
        }
        upload_width = w;
        upload_height = h;
        return true;
    }
    
    bool upload_frame(AVFrame *frame, pl_frame *out) {
        bool is_nv12 = (frame->format == AV_PIX_FMT_NV12);
        int num_planes = is_nv12 ? 2 : 3;
        
        if (!ensure_upload_tex(frame->width, frame->height, num_planes, is_nv12)) {
            return false;
        }
        
        for (int i = 0; i < num_planes; i++) {
            struct pl_tex_transfer_params p = {0};
            p.tex = upload_tex[i];
            p.row_pitch = static_cast<size_t>(frame->linesize[i]);
            p.ptr = frame->data[i];
            if (!pl_tex_upload(vulkan->gpu, &p)) return false;
        }
        
        ImportedFrame imported;
        imported.num_planes = num_planes;
        for (int i = 0; i < num_planes; i++) imported.tex[i] = upload_tex[i];
        
        build_pl_frame(out, imported, frame->width, frame->height, is_nv12);
        ++frames_uploaded;
        return true;
    }
};

static void log_cb(void *, pl_log_level level, const char *msg) {
    switch (level) {
        case PL_LOG_FATAL:
        case PL_LOG_ERR:   logging::error("placebo", msg); break;
        case PL_LOG_WARN:  logging::warn("placebo", msg); break;
        case PL_LOG_INFO:  logging::info("placebo", msg); break;
        default:           logging::debug("placebo", msg); break;
    }
}

PlaceboPresenter::PlaceboPresenter() : impl_(std::make_unique<Impl>()) {}
PlaceboPresenter::~PlaceboPresenter() = default;

bool PlaceboPresenter::initialize(SDL_Window *window) {
    if (!window) {
        logging::warn("placebo", "No window provided");
        return false;
    }
    impl_->window = window;
    
#if defined(__APPLE__)
    if (!setup_moltenvk_icd()) {
        logging::warn("placebo", "MoltenVK setup failed");
        return false;
    }
#endif
    
    struct pl_log_params lp = {0};
    lp.log_cb = log_cb;
    lp.log_level = PL_LOG_WARN;  // Only warnings and errors
    impl_->log = pl_log_create(PL_API_VER, &lp);
    if (!impl_->log) {
        logging::warn("placebo", "Failed to create pl_log");
        return false;
    }
    
    Uint32 ext_count = 0;
    const char *const *exts = SDL_Vulkan_GetInstanceExtensions(&ext_count);
    if (!exts) {
        logging::warn("placebo", std::string("SDL_Vulkan_GetInstanceExtensions failed: ") + SDL_GetError());
        return false;
    }
    
    // Build extension list
    std::vector<const char*> extensions(exts, exts + ext_count);
    
    struct pl_vk_inst_params ip = {0};
    ip.extensions = extensions.data();
    ip.num_extensions = static_cast<int>(extensions.size());
#if defined(__APPLE__)
    ip.get_proc_addr = g_vkGetInstanceProcAddr;
#endif
    impl_->vk_inst = pl_vk_inst_create(impl_->log, &ip);
    if (!impl_->vk_inst) {
        logging::warn("placebo", "Failed to create Vulkan instance");
        return false;
    }
    
#if HAVE_VIDEOTOOLBOX
    // Create our own CAMetalLayer to avoid conflicts with SDL's renderer
    uint32_t layer_w = 0, layer_h = 0;
    impl_->mtl_layer = mtl_create_layer_for_window(window, &layer_w, &layer_h);
    if (!impl_->mtl_layer) {
        logging::warn("placebo", "Failed to create Metal layer");
        return false;
    }
    
    // Create Vulkan surface from our Metal layer
    impl_->surface = reinterpret_cast<VkSurfaceKHR>(
        mtl_create_vulkan_surface(impl_->vk_inst->instance, impl_->mtl_layer,
                                   reinterpret_cast<void*>(impl_->vk_inst->get_proc_addr)));
    if (!impl_->surface) {
        logging::warn("placebo", "Failed to create Vulkan surface from Metal layer");
        return false;
    }
#else
    if (!SDL_Vulkan_CreateSurface(window, impl_->vk_inst->instance, nullptr, &impl_->surface)) {
        logging::warn("placebo", std::string("SDL_Vulkan_CreateSurface failed: ") + SDL_GetError());
        return false;
    }
#endif
    
    struct pl_vulkan_params vp = pl_vulkan_default_params;
    vp.instance = impl_->vk_inst->instance;
    vp.get_proc_addr = impl_->vk_inst->get_proc_addr;
    vp.surface = impl_->surface;
    vp.allow_software = false;
    impl_->vulkan = pl_vulkan_create(impl_->log, &vp);
    if (!impl_->vulkan) {
        logging::warn("placebo", "Failed to create Vulkan device");
        return false;
    }
    
    impl_->init_zero_copy();
    
    struct pl_vulkan_swapchain_params sp = {0};
    sp.surface = impl_->surface;
    // Use MAILBOX mode for lower latency - shows newest frame at vsync
    sp.present_mode = VK_PRESENT_MODE_FIFO_KHR;
    sp.swapchain_depth = 2;  // Double buffer for FIFO
    impl_->swapchain = pl_vulkan_create_swapchain(impl_->vulkan, &sp);
    if (!impl_->swapchain) {
        logging::warn("placebo", "Failed to create swapchain");
        return false;
    }
    
    impl_->renderer = pl_renderer_create(impl_->log, impl_->vulkan->gpu);
    if (!impl_->renderer) {
        logging::warn("placebo", "Failed to create renderer");
        return false;
    }
    
    impl_->initialized = true;
    logging::info("placebo", "Initialized successfully");
    return true;
}

bool PlaceboPresenter::is_active() const {
    return impl_ && impl_->initialized;
}

bool PlaceboPresenter::present(AVFrame *frame, int /*width*/, int /*height*/, int64_t /*ptsUs*/,
                               const uint8_t *overlayPixels, int overlayWidth, int overlayHeight,
                               const OverlayRect *overlayRect) {
    if (!impl_->initialized || !frame) return false;
    if (impl_->shutting_down.load(std::memory_order_acquire)) return false;
    
    // With FIFO present mode, the swapchain handles frame pacing via vsync.
    // The swapchain blocks on pl_swapchain_start_frame when producing frames
    // faster than display refresh rate, eliminating need for manual timing.
    
    // Wait for previous presents to finish BEFORE getting next swapchain frame
    // This avoids blocking after render, reducing latency
    pl_swapchain_swap_buffers(impl_->swapchain);
    
#if HAVE_VIDEOTOOLBOX
    // Resize Metal layer if window size changed (e.g., fullscreen)
    if (impl_->mtl_layer) {
        mtl_resize_layer(impl_->mtl_layer, impl_->window);
    }
#endif
    
    // Handle swapchain resize after Metal layer is updated
    int drawable_w, drawable_h;
    SDL_GetWindowSizeInPixels(impl_->window, &drawable_w, &drawable_h);
    if (!pl_swapchain_resize(impl_->swapchain, &drawable_w, &drawable_h)) {
        return false;
    }
    
    pl_swapchain_frame sf;
    if (!pl_swapchain_start_frame(impl_->swapchain, &sf)) return false;
    
#if HAVE_VIDEOTOOLBOX
    // MoltenVK workaround: force drawable acquisition now instead of lazily during render
    // MoltenVK doesn't actually get a CAMetalDrawable until the swapchain frame is first
    // modified. This causes unpredictable delays during the actual render. By rendering
    // an empty frame immediately after start_frame, we move this wait to a predictable point.
    {
        pl_frame target;
        pl_frame_from_swapchain(&target, &sf);
        pl_render_image(impl_->renderer, nullptr, &target, &pl_render_fast_params);
    }
#endif
    
    pl_frame source = {0};
    ImportedFrame imported;
    bool is_nv12 = false;
    bool ready = false;
    bool zero_copy = false;
    
    // Try zero-copy import
    if (impl_->try_import_hw(frame, &imported, &is_nv12)) {
        build_pl_frame(&source, imported, frame->width, frame->height, is_nv12);
        ready = true;
        zero_copy = true;
        ++impl_->frames_zero_copy;
    }
    
    // Fallback: transfer to CPU and upload
    if (!ready) {
        AVFrame *sw = frame;
        AVFrame *tmp = nullptr;
        
        if (frame->hw_frames_ctx) {
            tmp = av_frame_alloc();
            int err = av_hwframe_transfer_data(tmp, frame, 0);
            if (err < 0) {
                av_frame_free(&tmp);
                pl_swapchain_submit_frame(impl_->swapchain);
                return false;
            }
            sw = tmp;
        }
        
        if (sw->format == AV_PIX_FMT_NV12 || sw->format == AV_PIX_FMT_YUV420P) {
            ready = impl_->upload_frame(sw, &source);
        }
        
        av_frame_free(&tmp);
    }
    
    if (!ready) {
        imported.destroy(impl_->vulkan->gpu);
        pl_swapchain_submit_frame(impl_->swapchain);
        return false;
    }
    
    // Apply HDR metadata from AVFrame (color primaries, transfer, mastering display info)
    bool is_hdr = apply_hdr_metadata(&source, frame);
    
    // Update swapchain colorspace hint if colorspace changed
    if (!pl_color_space_equal(&source.color, &impl_->last_colorspace)) {
        impl_->last_colorspace = source.color;
        
#if HAVE_VIDEOTOOLBOX
        // On macOS, enable/disable EDR mode on the Metal layer
        if (impl_->mtl_layer && is_hdr != impl_->hdr_enabled) {
            impl_->hdr_enabled = is_hdr;
            mtl_set_edr_enabled(impl_->mtl_layer, is_hdr, 0);  // 0 = BGR10A2 for HDR10/PQ
            logging::info("placebo", is_hdr ? "HDR enabled (EDR)" : "SDR mode");
        }
        
        // Set colorspace hint - for macOS BT.709 content, hint sRGB for proper display
        if (pl_color_space_equal(&source.color, &pl_color_space_bt709)) {
            pl_swapchain_colorspace_hint(impl_->swapchain, &pl_color_space_srgb);
        } else {
            pl_swapchain_colorspace_hint(impl_->swapchain, &source.color);
        }
#else
        // On other platforms, just set the colorspace hint
        pl_swapchain_colorspace_hint(impl_->swapchain, &source.color);
#endif
    }
    
    pl_frame target;
    pl_frame_from_swapchain(&target, &sf);
    
    // Calculate letterboxed destination to maintain aspect ratio
    int target_w = target.crop.x1 - target.crop.x0;
    int target_h = target.crop.y1 - target.crop.y0;
    int src_w = frame->width;
    int src_h = frame->height;
    
    float scale_x = static_cast<float>(target_w) / src_w;
    float scale_y = static_cast<float>(target_h) / src_h;
    float scale = (scale_x < scale_y) ? scale_x : scale_y;
    
    int dst_w = static_cast<int>(src_w * scale);
    int dst_h = static_cast<int>(src_h * scale);
    int offset_x = (target_w - dst_w) / 2;
    int offset_y = (target_h - dst_h) / 2;
    
    target.crop.x0 = static_cast<float>(offset_x);
    target.crop.y0 = static_cast<float>(offset_y);
    target.crop.x1 = static_cast<float>(offset_x + dst_w);
    target.crop.y1 = static_cast<float>(offset_y + dst_h);
    
    // Build overlay if provided
    pl_overlay overlay = {0};
    pl_overlay_part overlay_part = {0};
    bool has_overlay = false;
    
    if (overlayPixels && overlayWidth > 0 && overlayHeight > 0 && overlayRect) {
        // Create or resize overlay texture
        if (!impl_->overlay_tex || 
            impl_->overlay_tex_width != overlayWidth || 
            impl_->overlay_tex_height != overlayHeight) {
            
            if (impl_->overlay_tex) {
                pl_tex_destroy(impl_->vulkan->gpu, &impl_->overlay_tex);
            }
            
            // Find a suitable RGBA/BGRA format for the overlay
            pl_fmt rgba = nullptr;
            for (int i = 0; i < impl_->vulkan->gpu->num_formats; i++) {
                pl_fmt f = impl_->vulkan->gpu->formats[i];
                if (f->num_components == 4 && 
                    f->component_depth[0] == 8 && 
                    f->component_depth[1] == 8 &&
                    f->component_depth[2] == 8 &&
                    f->component_depth[3] == 8 &&
                    (f->caps & PL_FMT_CAP_SAMPLEABLE) &&
                    (f->caps & PL_FMT_CAP_HOST_READABLE)) {
                    rgba = f;
                    break;
                }
            }
            
            if (!rgba) {
                // Try without HOST_READABLE requirement
                for (int i = 0; i < impl_->vulkan->gpu->num_formats; i++) {
                    pl_fmt f = impl_->vulkan->gpu->formats[i];
                    if (f->num_components == 4 && 
                        f->component_depth[0] == 8 && 
                        f->component_depth[1] == 8 &&
                        f->component_depth[2] == 8 &&
                        f->component_depth[3] == 8 &&
                        (f->caps & PL_FMT_CAP_SAMPLEABLE)) {
                        rgba = f;
                        break;
                    }
                }
            }
            
            if (rgba) {
                struct pl_tex_params tp = {0};
                tp.w = overlayWidth;
                tp.h = overlayHeight;
                tp.format = rgba;
                tp.sampleable = true;
                tp.host_writable = true;
                impl_->overlay_tex = pl_tex_create(impl_->vulkan->gpu, &tp);
                impl_->overlay_tex_width = overlayWidth;
                impl_->overlay_tex_height = overlayHeight;
            }
        }
        
        if (impl_->overlay_tex) {
            // Upload overlay pixels (BGRA format, premultiplied alpha)
            struct pl_tex_transfer_params tp = {0};
            tp.tex = impl_->overlay_tex;
            tp.row_pitch = static_cast<size_t>(overlayWidth * 4);
            tp.ptr = const_cast<void*>(static_cast<const void*>(overlayPixels));
            
            if (pl_tex_upload(impl_->vulkan->gpu, &tp)) {
                // Set up overlay for compositing
                overlay_part.src = (pl_rect2df){0, 0, 
                    static_cast<float>(overlayWidth), static_cast<float>(overlayHeight)};
                overlay_part.dst = (pl_rect2df){
                    static_cast<float>(overlayRect->x), static_cast<float>(overlayRect->y),
                    static_cast<float>(overlayRect->x + overlayRect->width), 
                    static_cast<float>(overlayRect->y + overlayRect->height)};
                
                overlay.tex = impl_->overlay_tex;
                overlay.repr.sys = PL_COLOR_SYSTEM_RGB;
                overlay.repr.levels = PL_COLOR_LEVELS_FULL;
                overlay.repr.alpha = PL_ALPHA_PREMULTIPLIED;
                overlay.coords = PL_OVERLAY_COORDS_DST_FRAME;
                overlay.parts = &overlay_part;
                overlay.num_parts = 1;
                has_overlay = true;
            }
        }
    }
    
    struct pl_render_params rp = pl_render_fast_params;
    
    // Add overlay to target frame
    if (has_overlay) {
        target.overlays = &overlay;
        target.num_overlays = 1;
    }
    
    bool ok = pl_render_image(impl_->renderer, &source, &target, &rp);
    
    if (zero_copy) {
        imported.destroy(impl_->vulkan->gpu);
    }
    
    if (!ok || !pl_swapchain_submit_frame(impl_->swapchain)) {
        return false;
    }
    
    // Note: swap_buffers is called at the START of next frame, not here
    // This reduces latency by not blocking after rendering
    return true;
}

void PlaceboPresenter::shutdown() {
    if (impl_) {
        if (impl_->frames_zero_copy || impl_->frames_uploaded) {
            logging::info("placebo", "Frames: " + 
                std::to_string(impl_->frames_zero_copy) + " zero-copy, " +
                std::to_string(impl_->frames_uploaded) + " uploaded");
        }
        impl_->shutdown();
    }
}

std::string PlaceboPresenter::backend_name() const {
    if (!impl_ || !impl_->vulkan) return "Not initialized";
    std::string name = "Vulkan";
    if (impl_->can_zero_copy) {
#if HAVE_VIDEOTOOLBOX
        name += " (Metal zero-copy)";
#elif HAVE_DMABUF
        name += " (DMA-BUF zero-copy)";
#endif
    }
    return name;
}

bool PlaceboPresenter::is_hdr_active() const {
    return impl_ && impl_->hdr_enabled;
}

}  // namespace streaming

#endif  // SUNSHINE_PLACEBO

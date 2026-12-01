# Build Sunshine's adapters against unmodified upstream nxdk sources.
include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/patch.cmake")

# Build Sunshine's runtime adapters and GPU scanout overrides.
function(sunshine_prepare_nxdk_compat)
    set(compat "${CMAKE_SOURCE_DIR}/src/_nxdk_compat")
    set(port "${CMAKE_CURRENT_BINARY_DIR}/nxdk-compat")
    add_library(sunshine_nxdk_compat STATIC "${compat}/runtime.c" "${compat}/ffmpeg_memory.c")
    target_include_directories(sunshine_nxdk_compat PUBLIC "${compat}/include")
    target_compile_options(sunshine_nxdk_compat INTERFACE
            -include "${compat}/include/sunshine_posix.h")

    # PVIDEO needs one immutable background page at 1080i. Link the adapted
    # object directly so nxdk's stock pbkit core is not also extracted.
    sunshine_patch_sources("${NXDK_DIR}" "${port}" "${compat}/pbkit-static-scanout.patch"
            lib/pbkit/pbkit.c)
    add_library(sunshine_pbkit_scanout OBJECT "${port}/lib/pbkit/pbkit.c")
    target_include_directories(sunshine_pbkit_scanout PRIVATE "${NXDK_DIR}/lib/pbkit")

    # Keep the CPU framebuffer address distinct from GPU surfaces across mode changes.
    sunshine_patch_sources("${NXDK_DIR}" "${port}" "${compat}/video-scanout.patch"
            lib/hal/video.c)
    add_library(sunshine_video_scanout OBJECT "${port}/lib/hal/video.c")

    file(GLOB_RECURSE compat_inputs CONFIGURE_DEPENDS "${compat}/*.h" "${compat}/*.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${compat_inputs})
endfunction()

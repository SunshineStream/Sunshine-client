# Build and package the Xbox client with the installed XBDK toolchain.

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/sunshine-dependencies.cmake")

#
# metadata
#
set(XBE_TITLE Sunshine)
set(XBOX_XBE_DIR "${CMAKE_CURRENT_BINARY_DIR}/xbe")
set(XBOX_ISO_NAME "Sunshine.iso")
if(SUNSHINE_SCREENSHOT_DEMO)
    set(XBE_TITLE "Sunshine Demo")
    set(XBOX_ISO_NAME "SunshineDemo.iso")
endif()
set(XBOX_ISO "${CMAKE_CURRENT_BINARY_DIR}/${XBOX_ISO_NAME}")

find_package(XBDK CONFIG REQUIRED)
find_package(SDL3 CONFIG REQUIRED)
find_package(SDL3_image CONFIG REQUIRED)
find_package(SDL3_ttf CONFIG REQUIRED)
xbdk_import_pkgconfig(SunshineXbox::FFmpeg libavcodec libswscale libswresample libavutil)
xbdk_import_pkgconfig(SunshineXbox::Network lwip)
xbdk_import_pkgconfig(SunshineXbox::USB libusbohci-hid)
xbdk_import_pkgconfig(SunshineXbox::Zlib zlib)
xbdk_import_pkgconfig(SunshineXbox::JitterEntropy jitterentropy)
find_package(PkgConfig REQUIRED)
pkg_get_variable(SUNSHINE_XBOX_LWIP_INCLUDE_DIR lwip includedir)
set(SUNSHINE_XBOX_LWIP_POSIX_DIR "${SUNSHINE_XBOX_LWIP_INCLUDE_DIR}/compat/posix")

include("${CMAKE_SOURCE_DIR}/cmake/nxdk-compat.cmake")
sunshine_prepare_nxdk_compat()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/lucide.cmake")

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O2")
set(CMAKE_C_FLAGS_RELEASE "-O2")

sunshine_prepare_common_dependencies()

# Use nanors' scalar backend on the Xbox CPU, which lacks SSSE3 and newer SIMD
# instructions and cannot link the compiler runtime helpers used for x86 dispatch.
set_property(SOURCE
        "${moonlight-common-c_SOURCE_DIR}/nanors/deps/obl/oblas_lite.c"
        TARGET_DIRECTORY moonlight-common-c
        APPEND PROPERTY COMPILE_OPTIONS
        -include "${CMAKE_SOURCE_DIR}/src/_nxdk_compat/nanors_compat.h"
)

add_executable(sunshine_xbox_executable
        ${SUNSHINE_SOURCES}
)
set_target_properties(sunshine_xbox_executable PROPERTIES OUTPUT_NAME "${CMAKE_PROJECT_NAME}")
target_sources(sunshine_xbox_executable
        PRIVATE
        "${CMAKE_SOURCE_DIR}/src/_nxdk_compat/fenv_compat.cpp"
        $<TARGET_OBJECTS:sunshine_video_scanout>
)
set(SUNSHINE_XBOX_INCLUDE_DIRS
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${tomlplusplus_SOURCE_DIR}/include"
        "${SUNSHINE_XBOX_LWIP_POSIX_DIR}"
)
set(SUNSHINE_XBOX_LIBRARIES
        moonlight-common-c
        SunshineXbox::FFmpeg
        SunshineXbox::Network
        SunshineXbox::USB
        SunshineXbox::Zlib
        XBDK::Runtime
        XBDK::AutomountD
        XBDK::WinMM
        sunshine_nxdk_compat
        sunshine_pbkit_scanout
        XBDK::Pbkit
        SDL3::SDL3
        SDL3_image::SDL3_image
        SDL3_ttf::SDL3_ttf
        OpenSSL::Crypto
        OpenSSL::SSL
        SunshineXbox::JitterEntropy
)
target_include_directories(sunshine_xbox_executable SYSTEM PRIVATE ${SUNSHINE_XBOX_INCLUDE_DIRS})
target_link_libraries(sunshine_xbox_executable PUBLIC ${SUNSHINE_XBOX_LIBRARIES})
target_compile_options(sunshine_xbox_executable
        PRIVATE
        ${SUNSHINE_COMPILE_OPTIONS}
        $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>
)
# NASM's freestanding i386 objects do not carry Windows SafeSEH metadata; the
# final Xbox image is packaged as XBE and does not use the Windows PE loader.
target_link_options(sunshine_xbox_executable PRIVATE /safeseh:no)
set(SUNSHINE_XBOX_COMPILE_DEFINITIONS
        XBOX
        NXDK
        TOML_EXCEPTIONS=0
        TOML_ENABLE_WINDOWS_COMPAT=0
        SUNSHINE_INPUT_DIAGNOSTICS=$<BOOL:${SUNSHINE_INPUT_DIAGNOSTICS}>)
target_compile_definitions(sunshine_xbox_executable PRIVATE ${SUNSHINE_XBOX_COMPILE_DEFINITIONS})
add_dependencies(sunshine_xbox_executable moonlight-common-c)

if(BUILD_DOCS)
    include(third-party/dockle/cmake/Dockle.cmake)
    dockle_add_docs(docs TARGETS api)
endif()

# Include the asset list so removals also restage the disc and rebuild the ISO.
file(GLOB_RECURSE _xbox_assets LIST_DIRECTORIES FALSE CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/assets/*")
get_filename_component(_xbdk_share "${XBDK_DIR}/../.." ABSOLUTE)
set(_vegur_font "${_xbdk_share}/fonts/TTF/vegur-regular.ttf")
set(_vegur_notice "${_xbdk_share}/licenses/ttf-vegur/LICENSE")
if(NOT EXISTS "${_vegur_font}" OR NOT EXISTS "${_vegur_notice}")
    message(FATAL_ERROR "Install ttf-vegur in the active XBDK package root (see README.md).")
endif()
set(_asset_manifest "${CMAKE_CURRENT_BINARY_DIR}/xbox-assets.txt")
file(GENERATE OUTPUT "${_asset_manifest}" CONTENT "${SUNSHINE_LUCIDE_SOURCE_DIR}
${_xbox_assets}
${_vegur_font}
${_vegur_notice}
")
set(_asset_stamp "${XBOX_XBE_DIR}/assets/licenses/lucide.txt")
add_custom_command(OUTPUT "${_asset_stamp}"
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${XBOX_XBE_DIR}/assets"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_SOURCE_DIR}/assets" "${XBOX_XBE_DIR}/assets"
        COMMAND "${CMAKE_COMMAND}" -E copy "${_vegur_font}" "${XBOX_XBE_DIR}/assets/fonts/vegur-regular.ttf"
        COMMAND "${CMAKE_COMMAND}" -E copy "${_vegur_notice}" "${XBOX_XBE_DIR}/assets/licenses/vegur.txt"
        COMMAND "${CMAKE_COMMAND}"
            "-DLUCIDE_SOURCE_DIR=${SUNSHINE_LUCIDE_SOURCE_DIR}"
            "-DLUCIDE_ASSET_DIR=${XBOX_XBE_DIR}/assets"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/stage-lucide.cmake"
        DEPENDS "${_asset_manifest}" ${_xbox_assets} "${_vegur_font}" "${_vegur_notice}"
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/stage-lucide.cmake"
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/remove-legacy-brand-assets.cmake"
        COMMENT "Stage Sunshine assets for Original Xbox"
        VERBATIM
)
xbdk_add_iso(sunshine_xbox ALL TARGET sunshine_xbox_executable TITLE "${XBE_TITLE}"
        OUTPUT "${XBOX_ISO}" STAGING_DIR "${XBOX_XBE_DIR}" DEPENDS "${_asset_stamp}")

if(SUNSHINE_BUILD_XBOX_TESTS)
    add_subdirectory(tests/xbox/guest)
endif()

if(SUNSHINE_BUILD_AUDIO_EXPERIMENTS)
    add_executable(audio_playback_probe
            "${CMAKE_SOURCE_DIR}/experiments/audio_playback_probe.cpp"
            "${CMAKE_SOURCE_DIR}/src/logging/logger.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/audio_configuration.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/audio_player.cpp"
            "${CMAKE_SOURCE_DIR}/src/_nxdk_compat/fenv_compat.cpp")
    target_include_directories(audio_playback_probe PRIVATE "${CMAKE_SOURCE_DIR}")
    target_compile_definitions(audio_playback_probe PRIVATE NXDK XBOX)
    target_compile_options(audio_playback_probe PRIVATE -std=gnu++17)
    target_link_options(audio_playback_probe PRIVATE /safeseh:no)
    target_link_libraries(audio_playback_probe PRIVATE
            SunshineXbox::FFmpeg SDL3::SDL3
            XBDK::Runtime XBDK::AutomountD XBDK::Pbkit XBDK::WinMM
            sunshine_nxdk_compat moonlight-common-c)
    xbdk_add_iso(audio_playback_probe_iso ALL TARGET audio_playback_probe
            TITLE "Opus audio playback probe" OUTPUT "AudioPlaybackProbe.iso" STAGING_DIR "audio-playback-probe")
endif()

if(SUNSHINE_BUILD_VIDEO_EXPERIMENTS)
    add_executable(pvideo_presentation_probe
            "${CMAKE_SOURCE_DIR}/experiments/pvideo_presentation_probe.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/stats_overlay.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/video_acceleration.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/pvideo_presenter.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/video_overlay.cpp")
    target_include_directories(pvideo_presentation_probe PRIVATE "${CMAKE_SOURCE_DIR}")
    target_compile_definitions(pvideo_presentation_probe PRIVATE NXDK XBOX)
    target_compile_options(pvideo_presentation_probe PRIVATE -std=gnu++17)
    target_link_libraries(pvideo_presentation_probe PRIVATE
            sunshine_nxdk_compat sunshine_pbkit_scanout
            XBDK::Runtime XBDK::AutomountD XBDK::Pbkit)
    xbdk_add_iso(pvideo_presentation_probe_iso ALL TARGET pvideo_presentation_probe
            TITLE "PVIDEO presentation probe" OUTPUT "PvideoPresentationProbe.iso"
            STAGING_DIR "pvideo-presentation-probe")

    add_executable(mpeg2_motion_probe
            "${CMAKE_SOURCE_DIR}/experiments/mpeg2_motion_probe.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/mpeg2_prediction.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/video_acceleration.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/pvideo_presenter.cpp"
            "${CMAKE_SOURCE_DIR}/src/streaming/video_overlay.cpp")
    target_include_directories(mpeg2_motion_probe PRIVATE "${CMAKE_SOURCE_DIR}")
    target_compile_definitions(mpeg2_motion_probe PRIVATE NXDK XBOX)
    target_compile_options(mpeg2_motion_probe PRIVATE -std=gnu++17)
    target_link_libraries(mpeg2_motion_probe PRIVATE
            sunshine_nxdk_compat sunshine_pbkit_scanout
            XBDK::Runtime XBDK::AutomountD XBDK::Pbkit)
    xbdk_add_iso(mpeg2_motion_probe_iso ALL TARGET mpeg2_motion_probe
            TITLE "MPEG-2 motion probe" OUTPUT "Mpeg2MotionProbe.iso" STAGING_DIR "mpeg2-motion-probe")
endif()

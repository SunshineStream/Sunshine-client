# GetPlacebo.cmake - Build libplacebo for GPU-accelerated video presentation
#
# This module builds libplacebo using meson/ninja and creates the Placebo::Placebo
# imported target. It supports macOS (MoltenVK), Linux (Vulkan), and Windows (Vulkan).
#
# Options:
#   MOLTENVK_ROOT     - Path to MoltenVK SDK (macOS only)
#   GLSLANG_ROOT      - Path to glslang for shader compilation
#   VULKAN_SDK        - Environment variable for Vulkan SDK location
#
# Output:
#   SUNSHINE_PLACEBO_AVAILABLE - TRUE if libplacebo was successfully configured
#   Placebo::Placebo           - Imported static library target

include_guard(GLOBAL)
include(ExternalProject)

# Find required build tools
find_program(MESON_EXECUTABLE meson)
find_program(NINJA_EXECUTABLE ninja)

if(NOT MESON_EXECUTABLE OR NOT NINJA_EXECUTABLE)
    message(STATUS "libplacebo: meson or ninja not found, placebo presenter disabled")
    set(SUNSHINE_PLACEBO_AVAILABLE FALSE CACHE BOOL "libplacebo is available" FORCE)
    return()
endif()

# Get libplacebo source via CPM
CPMGetPackage(libplacebo)

set(PLACEBO_SOURCE_DIR "${libplacebo_SOURCE_DIR}")
set(PLACEBO_BUILD_ROOT "${CMAKE_BINARY_DIR}/third-party/libplacebo/${LIBPLACEBO_VERSION}")
set(PLACEBO_BUILD_DIR "${PLACEBO_BUILD_ROOT}/build")
set(PLACEBO_INSTALL_DIR "${PLACEBO_BUILD_ROOT}/install")
set(SUNSHINE_PLACEBO_EXTERNAL_TARGET placebo_external_host)

file(MAKE_DIRECTORY "${PLACEBO_INSTALL_DIR}/include")
file(MAKE_DIRECTORY "${PLACEBO_INSTALL_DIR}/lib")

if(NOT EXISTS "${PLACEBO_SOURCE_DIR}/meson.build")
    message(FATAL_ERROR "libplacebo meson.build not found in ${PLACEBO_SOURCE_DIR}")
endif()

# =============================================================================
# Base meson options (all platforms)
# =============================================================================
set(PLACEBO_MESON_OPTIONS
    -Ddemos=false
    -Dtests=false
    -Dbench=false
    -Dfuzz=false
    -Dshaderc=disabled
    -Dlcms=disabled
    -Dlibdovi=disabled
    -Dxxhash=disabled
    -Dunwind=disabled
    --default-library=static
    --buildtype=release
    "--prefix=${PLACEBO_INSTALL_DIR}"
)

# =============================================================================
# Find glslang for SPIR-V shader compilation
# =============================================================================
if(NOT DEFINED GLSLANG_ROOT)
    # Check common locations
    foreach(_candidate "$ENV{VULKAN_SDK}" "/usr/local" "/opt/homebrew")
        if(EXISTS "${_candidate}/lib/libglslang.a" OR EXISTS "${_candidate}/lib/glslang.lib")
            if(EXISTS "${_candidate}/include/glslang")
                set(GLSLANG_ROOT "${_candidate}")
                break()
            endif()
        endif()
    endforeach()
endif()

if(GLSLANG_ROOT AND EXISTS "${GLSLANG_ROOT}/include/glslang")
    if(EXISTS "${GLSLANG_ROOT}/lib/libglslang.a" OR EXISTS "${GLSLANG_ROOT}/lib/glslang.lib")
        message(STATUS "libplacebo: Found glslang at ${GLSLANG_ROOT}")
        list(APPEND PLACEBO_MESON_OPTIONS 
            -Dglslang=enabled 
            "-Dvulkan-sdk=${GLSLANG_ROOT}" 
            -Dprefer_static=true
        )
        set(GLSLANG_FOUND TRUE)
    else()
        set(GLSLANG_FOUND FALSE)
    endif()
else()
    message(STATUS "libplacebo: glslang not found, shader compilation disabled")
    list(APPEND PLACEBO_MESON_OPTIONS -Dglslang=disabled)
    set(GLSLANG_FOUND FALSE)
endif()

# =============================================================================
# Platform-specific GPU backend configuration
# =============================================================================
if(APPLE)
    # macOS: Vulkan via MoltenVK
    # Search order: MOLTENVK_ROOT > VULKAN_SDK env > Homebrew > System
    if(NOT DEFINED MOLTENVK_ROOT)
        if(DEFINED ENV{VULKAN_SDK} AND EXISTS "$ENV{VULKAN_SDK}/lib/libMoltenVK.dylib")
            set(MOLTENVK_ROOT "$ENV{VULKAN_SDK}")
        elseif(EXISTS "/opt/homebrew/lib/libMoltenVK.dylib")
            set(MOLTENVK_ROOT "/opt/homebrew")
        elseif(EXISTS "/usr/local/lib/libMoltenVK.dylib")
            set(MOLTENVK_ROOT "/usr/local")
        endif()
    endif()

    if(MOLTENVK_ROOT)
        # Find include directory
        if(EXISTS "${MOLTENVK_ROOT}/include/vulkan/vulkan.h")
            set(MOLTENVK_INCLUDE_DIR "${MOLTENVK_ROOT}/include")
        elseif(EXISTS "${MOLTENVK_ROOT}/MoltenVK/include/vulkan/vulkan.h")
            set(MOLTENVK_INCLUDE_DIR "${MOLTENVK_ROOT}/MoltenVK/include")
        endif()

        # Find library (prefer dynamic to avoid duplicate symbols with bundled dylib)
        if(EXISTS "${MOLTENVK_ROOT}/lib/libMoltenVK.dylib")
            set(MOLTENVK_LIBRARY "${MOLTENVK_ROOT}/lib/libMoltenVK.dylib")
        elseif(EXISTS "${MOLTENVK_ROOT}/MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib")
            set(MOLTENVK_LIBRARY "${MOLTENVK_ROOT}/MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib")
        elseif(EXISTS "${MOLTENVK_ROOT}/lib/libMoltenVK.a")
            set(MOLTENVK_LIBRARY "${MOLTENVK_ROOT}/lib/libMoltenVK.a")
        elseif(EXISTS "${MOLTENVK_ROOT}/MoltenVK/static/MoltenVK.xcframework/macos-arm64_x86_64/libMoltenVK.a")
            set(MOLTENVK_LIBRARY "${MOLTENVK_ROOT}/MoltenVK/static/MoltenVK.xcframework/macos-arm64_x86_64/libMoltenVK.a")
        endif()
    endif()

    if(MOLTENVK_INCLUDE_DIR AND MOLTENVK_LIBRARY)
        message(STATUS "libplacebo: Found MoltenVK")
        message(STATUS "  Include: ${MOLTENVK_INCLUDE_DIR}")
        message(STATUS "  Library: ${MOLTENVK_LIBRARY}")
        list(APPEND PLACEBO_MESON_OPTIONS -Dvulkan=enabled -Dopengl=disabled -Dd3d11=disabled)
    else()
        message(WARNING "libplacebo: MoltenVK not found. Set MOLTENVK_ROOT or install Vulkan SDK.")
        set(SUNSHINE_PLACEBO_AVAILABLE FALSE CACHE BOOL "libplacebo is available" FORCE)
        return()
    endif()

elseif(WIN32)
    # Windows: Vulkan
    find_package(Vulkan QUIET)
    if(NOT Vulkan_FOUND AND NOT DEFINED ENV{VULKAN_SDK})
        message(WARNING "libplacebo: Vulkan SDK not found, placebo disabled")
        set(SUNSHINE_PLACEBO_AVAILABLE FALSE CACHE BOOL "libplacebo is available" FORCE)
        return()
    endif()
    list(APPEND PLACEBO_MESON_OPTIONS -Dvulkan=enabled -Dopengl=disabled -Dd3d11=disabled)

else()
    # Linux: Vulkan
    find_package(Vulkan QUIET)
    if(NOT Vulkan_FOUND)
        message(WARNING "libplacebo: Vulkan not found, placebo disabled")
        set(SUNSHINE_PLACEBO_AVAILABLE FALSE CACHE BOOL "libplacebo is available" FORCE)
        return()
    endif()
    list(APPEND PLACEBO_MESON_OPTIONS -Dvulkan=enabled -Dopengl=disabled -Dd3d11=disabled)
endif()

# =============================================================================
# Build environment setup
# =============================================================================
set(PLACEBO_ENV
    ${CMAKE_COMMAND} -E env
    "CC=${CMAKE_C_COMPILER}"
    "CXX=${CMAKE_CXX_COMPILER}"
)

if(DEFINED CMAKE_OSX_SYSROOT AND NOT CMAKE_OSX_SYSROOT STREQUAL "")
    list(APPEND PLACEBO_ENV "SDKROOT=${CMAKE_OSX_SYSROOT}")
endif()

# Add Vulkan/glslang include paths
if(APPLE AND MOLTENVK_INCLUDE_DIR)
    set(_cflags "-I${MOLTENVK_INCLUDE_DIR}")
    set(_cxxflags "-I${MOLTENVK_INCLUDE_DIR}")
    set(_ldflags "")
    
    if(GLSLANG_FOUND)
        string(APPEND _cflags " -I${GLSLANG_ROOT}/include")
        string(APPEND _cxxflags " -I${GLSLANG_ROOT}/include")
        set(_ldflags "-L${GLSLANG_ROOT}/lib")
    endif()
    
    list(APPEND PLACEBO_ENV "CFLAGS=${_cflags}" "CXXFLAGS=${_cxxflags}")
    if(_ldflags)
        list(APPEND PLACEBO_ENV "LDFLAGS=${_ldflags}")
    endif()
endif()

# =============================================================================
# ExternalProject for meson build
# =============================================================================
ExternalProject_Add(${SUNSHINE_PLACEBO_EXTERNAL_TARGET}
    PREFIX "${PLACEBO_BUILD_ROOT}"
    SOURCE_DIR "${PLACEBO_SOURCE_DIR}"
    BINARY_DIR "${PLACEBO_BUILD_DIR}"
    CONFIGURE_COMMAND ${PLACEBO_ENV} "${MESON_EXECUTABLE}" setup
        "${PLACEBO_BUILD_DIR}" "${PLACEBO_SOURCE_DIR}" ${PLACEBO_MESON_OPTIONS}
    BUILD_COMMAND ${PLACEBO_ENV} "${NINJA_EXECUTABLE}" -C "${PLACEBO_BUILD_DIR}"
    INSTALL_COMMAND ${PLACEBO_ENV} "${NINJA_EXECUTABLE}" -C "${PLACEBO_BUILD_DIR}" install
    BUILD_BYPRODUCTS "${PLACEBO_INSTALL_DIR}/lib/libplacebo.a"
    LOG_CONFIGURE ON
    LOG_BUILD ON
    LOG_INSTALL ON
    LOG_MERGED_STDOUTERR ON
    LOG_OUTPUT_ON_FAILURE ON
    DOWNLOAD_COMMAND ""
    UPDATE_COMMAND ""
    PATCH_COMMAND ""
)

# =============================================================================
# Create imported target
# =============================================================================
set(PLACEBO_INCLUDE_DIR "${PLACEBO_INSTALL_DIR}/include")
set(PLACEBO_LIBRARY "${PLACEBO_INSTALL_DIR}/lib/libplacebo.a")
set(SUNSHINE_PLACEBO_AVAILABLE TRUE CACHE BOOL "libplacebo is available" FORCE)

if(NOT TARGET Placebo::Placebo)
    add_library(Placebo::Placebo STATIC IMPORTED GLOBAL)
    set_target_properties(Placebo::Placebo PROPERTIES
        IMPORTED_LOCATION "${PLACEBO_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${PLACEBO_INCLUDE_DIR}"
    )
    
    # Platform-specific link dependencies
    if(APPLE)
        target_link_libraries(Placebo::Placebo INTERFACE 
            "${MOLTENVK_LIBRARY}"
            "-framework Metal"
            "-framework QuartzCore"
            "-framework CoreGraphics"
            "-framework IOSurface"
            "-framework Foundation"
        )
        target_include_directories(Placebo::Placebo INTERFACE "${MOLTENVK_INCLUDE_DIR}")
    elseif(WIN32)
        target_link_libraries(Placebo::Placebo INTERFACE vulkan-1)
    else()
        target_link_libraries(Placebo::Placebo INTERFACE Vulkan::Vulkan)
    endif()
    
    add_dependencies(Placebo::Placebo ${SUNSHINE_PLACEBO_EXTERNAL_TARGET})
endif()

message(STATUS "libplacebo: version ${LIBPLACEBO_VERSION}")
message(STATUS "libplacebo: include ${PLACEBO_INCLUDE_DIR}")

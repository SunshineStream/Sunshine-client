# Resolve the installed SDK from activation or an explicit IDE/cache setting.
if(CMAKE_VERSION VERSION_LESS "3.24")
    message(FATAL_ERROR "The XBDK build requires CMake 3.24 or newer.")
endif()
if(CMAKE_HOST_WIN32 AND CMAKE_VERSION VERSION_LESS "3.25")
    message(FATAL_ERROR "On Windows, the Xbox OpenSSL build requires CMake 3.25 or newer.")
endif()

set(SUNSHINE_XBOX_PACKAGE_PREFIX "" CACHE PATH "Installed XBDK package prefix")
if(SUNSHINE_XBOX_PACKAGE_PREFIX)
    set(_sunshine_xbdk_prefix "${SUNSHINE_XBOX_PACKAGE_PREFIX}")
else()
    set(_sunshine_xbdk_prefix "$ENV{XBOX_PACKAGE_PREFIX}")
endif()
if(CMAKE_HOST_WIN32 AND _sunshine_xbdk_prefix MATCHES "^/([A-Za-z])(/.*)?$")
    set(_sunshine_xbdk_prefix "${CMAKE_MATCH_1}:${CMAKE_MATCH_2}")
endif()
get_filename_component(_sunshine_xbdk_prefix "${_sunshine_xbdk_prefix}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
set(_sunshine_xbdk_toolchain "${_sunshine_xbdk_prefix}/share/xbdk/cmake/toolchain.cmake")
if(NOT EXISTS "${_sunshine_xbdk_toolchain}")
    message(FATAL_ERROR
            "Install and activate XBDK (see README.md), or set SUNSHINE_XBOX_PACKAGE_PREFIX "
            "to the installed Xbox package prefix.")
endif()

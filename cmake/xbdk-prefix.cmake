# Resolve an explicit prefix, a shell activation, or the default XBDK installation.
if(CMAKE_VERSION VERSION_LESS "3.24")
    message(FATAL_ERROR "The XBDK build requires CMake 3.24 or newer.")
endif()

set(SUNSHINE_XBOX_PACKAGE_PREFIX "" CACHE PATH "Installed XBDK package prefix")
if(SUNSHINE_XBOX_PACKAGE_PREFIX)
    set(_sunshine_xbdk_prefix "${SUNSHINE_XBOX_PACKAGE_PREFIX}")
elseif(NOT "$ENV{XBOX_PACKAGE_PREFIX}" STREQUAL "")
    set(_sunshine_xbdk_prefix "$ENV{XBOX_PACKAGE_PREFIX}")
else()
    if(CMAKE_HOST_WIN32)
        include("${CMAKE_CURRENT_LIST_DIR}/msys2.cmake")
        if(NOT XBDK_MSYS2_ROOT)
            sunshine_detect_windows_msys2_root(_sunshine_msys2_root)
            set(XBDK_MSYS2_ROOT "${_sunshine_msys2_root}" CACHE PATH "MSYS2 installation containing UCRT64" FORCE)
        endif()
        # The standalone installer uses the MSYS2 home and mount table.
        execute_process(COMMAND "${XBDK_MSYS2_ROOT}/usr/bin/bash.exe" --noprofile --norc -c
                [=[/usr/bin/cygpath -am -- "${XDG_DATA_HOME:-$HOME/.local/share}"]=]
                OUTPUT_VARIABLE _sunshine_xbdk_data_home
                OUTPUT_STRIP_TRAILING_WHITESPACE
                COMMAND_ERROR_IS_FATAL ANY)
    elseif(NOT "$ENV{XDG_DATA_HOME}" STREQUAL "")
        set(_sunshine_xbdk_data_home "$ENV{XDG_DATA_HOME}")
    else()
        set(_sunshine_xbdk_data_home "$ENV{HOME}/.local/share")
    endif()
    set(_sunshine_xbdk_prefix "${_sunshine_xbdk_data_home}/xbdk/packages/opt/xbfoundry/xbox")
endif()
if(CMAKE_HOST_WIN32 AND _sunshine_xbdk_prefix MATCHES "^/([A-Za-z])(/.*)?$")
    set(_sunshine_xbdk_prefix "${CMAKE_MATCH_1}:${CMAKE_MATCH_2}")
endif()
get_filename_component(_sunshine_xbdk_prefix "${_sunshine_xbdk_prefix}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
set(_sunshine_xbdk_toolchain "${_sunshine_xbdk_prefix}/share/xbdk/cmake/toolchain.cmake")
if(NOT EXISTS "${_sunshine_xbdk_toolchain}")
    message(FATAL_ERROR
            "Could not find the XBDK toolchain under '${_sunshine_xbdk_prefix}'. "
            "Install the XBDK packages (see README.md), activate an existing installation, "
            "or set SUNSHINE_XBOX_PACKAGE_PREFIX for a custom install.")
endif()

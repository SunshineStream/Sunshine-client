# Let direct Xbox presets select the installed toolchain without an activated shell.
include("${CMAKE_CURRENT_LIST_DIR}/xbdk-prefix.cmake")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES SUNSHINE_XBOX_PACKAGE_PREFIX)

if(CMAKE_HOST_WIN32)
    # XBDK embeds PATH in its generated packaging commands. Pass unquoted directory names.
    string(REPLACE "\"" "" _sunshine_xbdk_path "$ENV{PATH}")
    set(ENV{PATH} "${_sunshine_xbdk_path}")
    unset(_sunshine_xbdk_path)
endif()

include("${_sunshine_xbdk_toolchain}")

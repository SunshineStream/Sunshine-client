# Let direct Xbox presets select the installed toolchain without an activated shell.
include("${CMAKE_CURRENT_LIST_DIR}/xbdk-prefix.cmake")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES SUNSHINE_XBOX_PACKAGE_PREFIX)
include("${_sunshine_xbdk_toolchain}")

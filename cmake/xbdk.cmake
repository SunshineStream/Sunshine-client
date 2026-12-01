include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/xbdk-prefix.cmake")

# Keep host builds separate from the Xbox compiler and package search paths.
function(sunshine_add_xbox_build binary_dir)
    set(configure_options
            "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=${_sunshine_xbdk_toolchain}"
            "-DCMAKE_BUILD_TYPE:STRING=${CMAKE_BUILD_TYPE}"
            -DCMAKE_DEPENDS_USE_COMPILER:BOOL=FALSE
            -DBUILD_DOCS:BOOL=OFF
            -DSUNSHINE_BUILD_KIND:STRING=XBOX
    )
    foreach(option IN ITEMS
            SUNSHINE_BUILD_VIDEO_EXPERIMENTS
            SUNSHINE_BUILD_AUDIO_EXPERIMENTS
            SUNSHINE_BUILD_XBOX_TESTS
            SUNSHINE_INPUT_DIAGNOSTICS
            SUNSHINE_SCREENSHOT_DEMO)
        list(APPEND configure_options "-D${option}:BOOL=${${option}}")
    endforeach()
    if(XBDK_BUILD_ROOT)
        list(APPEND configure_options "-DXBDK_BUILD_ROOT:PATH=${XBDK_BUILD_ROOT}")
    endif()
    if(XBDK_MSYS2_ROOT)
        list(APPEND configure_options "-DXBDK_MSYS2_ROOT:PATH=${XBDK_MSYS2_ROOT}")
    elseif(SUNSHINE_MSYS2_ROOT)
        list(APPEND configure_options "-DXBDK_MSYS2_ROOT:PATH=${SUNSHINE_MSYS2_ROOT}")
    endif()

    set(iso_name Sunshine.iso)
    if(SUNSHINE_SCREENSHOT_DEMO)
        set(iso_name SunshineDemo.iso)
    endif()
    set(outputs "${binary_dir}/${iso_name}" "${binary_dir}/xbe/default.xbe")
    if(SUNSHINE_BUILD_XBOX_TESTS)
        list(APPEND outputs "${binary_dir}/SunshineTests.iso")
    endif()

    # A host Make jobserver cannot be shared with the cross-build's Make process.
    set(child_env "${CMAKE_COMMAND}" -E env --unset=CC --unset=CXX --unset=MAKEFLAGS --unset=MFLAGS)
    add_custom_target(sunshine_xbox ALL
            COMMAND ${child_env} "${CMAKE_COMMAND}" -G "Unix Makefiles"
                -S "${CMAKE_SOURCE_DIR}" -B "${binary_dir}" ${configure_options}
            COMMAND ${child_env} "${CMAKE_COMMAND}" --build "${binary_dir}"
            BYPRODUCTS ${outputs}
            COMMENT "Configure and build the Original Xbox client with XBDK"
            USES_TERMINAL
            VERBATIM
    )
endfunction()

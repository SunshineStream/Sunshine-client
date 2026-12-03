include_guard(GLOBAL)

# Keep known upstream dependency warnings nonfatal without changing other diagnostics.
function(_sunshine_configure_common_warnings)
    if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
        target_compile_options(moonlight-common-c PRIVATE -Wno-error=cast-function-type)
        return()
    endif()

    if(CMAKE_GENERATOR STREQUAL "Xcode")
        # Xcode enables this warning for the pinned dependency's SDP integer conversions.
        target_compile_options(moonlight-common-c PRIVATE -Wno-error=shorten-64-to-32)
    endif()

    # Clang 23 diagnoses upstream's debug counters when NDEBUG removes their assertion reads.
    include(CheckCCompilerFlag)
    check_c_compiler_flag("-Werror=unused-but-set-global" SUNSHINE_HAS_UNUSED_BUT_SET_GLOBAL)
    if(SUNSHINE_HAS_UNUSED_BUT_SET_GLOBAL)
        target_compile_options(moonlight-common-c PRIVATE -Wno-error=unused-but-set-global)
    endif()
endfunction()

# Keep Homebrew's headers behind the bundled OpenSSL headers on native macOS builds.
function(sunshine_prioritize_bundled_openssl_headers target)
    if(APPLE AND NOT CMAKE_CROSSCOMPILING)
        set_property(TARGET "${target}" PROPERTY NO_SYSTEM_FROM_IMPORTED TRUE)
        target_include_directories("${target}" BEFORE PRIVATE "${OPENSSL_INCLUDE_DIR}")
    endif()
endfunction()

# Prepare dependencies that are common to multiple Sunshine components
macro(SUNSHINE_PREPARE_COMMON_DEPENDENCIES)
    if(SUNSHINE_BUILD_KIND STREQUAL "XBOX")
        find_package(PkgConfig REQUIRED)
        xbdk_import_pkgconfig(OpenSSL::SSL libssl)
        xbdk_import_pkgconfig(OpenSSL::Crypto libcrypto)
        # moonlight-common-c also reads FindOpenSSL's library and include variables.
        pkg_get_variable(OPENSSL_INCLUDE_DIR libcrypto includedir)
        pkg_get_variable(_openssl_lib_dir libcrypto libdir)
        set(OPENSSL_CRYPTO_LIBRARY "${_openssl_lib_dir}/libcrypto.lib")
        set(OPENSSL_SSL_LIBRARY "${_openssl_lib_dir}/libssl.lib")
    elseif(BUILD_NATIVE_CLIENT AND CMAKE_CROSSCOMPILING)
        # Cross SDKs supply their own static OpenSSL builds for the selected ABI.
        set(OPENSSL_USE_STATIC_LIBS TRUE)
        find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto SSL)
    else()
        include(GetOpenSSL REQUIRED)
    endif()

    if(NOT TARGET sunshine-openssl)
        add_library(sunshine-openssl INTERFACE)
        add_library(SunshineClient::OpenSSL ALIAS sunshine-openssl)
        target_link_libraries(sunshine-openssl
                INTERFACE
                OpenSSL::SSL
                OpenSSL::Crypto)
    endif()

    set(ENET_NO_INSTALL ON CACHE BOOL "Do not install libraries built for enet" FORCE)

    CPMGetPackage(moonlight-common-c)
    CPMGetPackage(tomlplusplus)

    if(TARGET moonlight-common-c AND DEFINED SUNSHINE_OPENSSL_EXTERNAL_TARGET)
        if(TARGET ${SUNSHINE_OPENSSL_EXTERNAL_TARGET})
            add_dependencies(moonlight-common-c ${SUNSHINE_OPENSSL_EXTERNAL_TARGET})
        endif()
    endif()

    if(TARGET moonlight-common-c)
        _sunshine_configure_common_warnings()
    endif()

    if(SUNSHINE_BUILD_KIND STREQUAL "XBOX")
        if(TARGET enet)
            target_compile_definitions(enet PRIVATE NXDK)
            target_link_libraries(enet PUBLIC XBDK::Runtime lwIP::lwIP sunshine_nxdk_compat)
            target_include_directories(enet PRIVATE
                    "${SUNSHINE_XBOX_LWIP_POSIX_DIR}")
            target_compile_options(enet PRIVATE -Wno-unused-function -Wno-error=unused-function)
        endif()

        if(TARGET moonlight-common-c)
            target_compile_definitions(moonlight-common-c PRIVATE NXDK)
            target_link_libraries(moonlight-common-c PUBLIC sunshine_nxdk_compat lwIP::lwIP)
            target_include_directories(moonlight-common-c PRIVATE
                    "${SUNSHINE_XBOX_LWIP_POSIX_DIR}")
            target_compile_options(moonlight-common-c PRIVATE
                    -Wno-unused-function
                    -Wno-error=unused-function)
        endif()
    endif()
endmacro()

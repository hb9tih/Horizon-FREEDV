include(FetchContent)

FetchContent_Declare(
    freedv_backend
    GIT_REPOSITORY https://github.com/freedv/freedv-backend
    # Pi 500 patch: pinned to the revision Horizon 1.0 was built from
    # (REVISIONS-DU-BUILD.md), not the moving v2.0-dev tag.
    GIT_TAG 833a74f5293e33f23fdda1850a131de10950402a
)

FetchContent_MakeAvailable(freedv_backend)

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
    # The backend embeds the build path in an include directive, where MSYS
    # cannot translate it for the Windows compiler.
    execute_process(COMMAND cygpath -ma "${freedv_backend_BINARY_DIR}"
        OUTPUT_VARIABLE backend_native_dir OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY)
    set(fargan_header "${freedv_backend_BINARY_DIR}/fargan_config.h")
    file(READ "${fargan_header}" fargan_config)
    string(REPLACE "${freedv_backend_BINARY_DIR}/" "${backend_native_dir}/"
        fargan_native_config "${fargan_config}")
    if(NOT fargan_native_config STREQUAL fargan_config)
        file(WRITE "${fargan_header}" "${fargan_native_config}")
    endif()
endif()

# rade_BINARY_DIR is set in freedv_backend but it doesn't propagate upward
# when using FetchContent. Need to reset it here so that macOS .app generation
# works properly.
set(rade_BINARY_DIR ${freedv_backend_BINARY_DIR}/rade_build)

set(CODEC2_CMAKE_ARGS -DUNITTEST=FALSE -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE})

# Codec2 is itself a CMake project, built here as a nested ExternalProject
# configure/build rather than via add_subdirectory(). That nested cmake
# invocation gets its own fresh CMakeCache.txt and doesn't inherit the
# parent project's CMAKE_C_COMPILER_LAUNCHER/CMAKE_CXX_COMPILER_LAUNCHER
# (e.g. ccache) automatically, so forward it explicitly.
if(CMAKE_C_COMPILER_LAUNCHER)
    set(CODEC2_CMAKE_ARGS ${CODEC2_CMAKE_ARGS} -DCMAKE_C_COMPILER_LAUNCHER=${CMAKE_C_COMPILER_LAUNCHER})
endif()
if(CMAKE_CXX_COMPILER_LAUNCHER)
    set(CODEC2_CMAKE_ARGS ${CODEC2_CMAKE_ARGS} -DCMAKE_CXX_COMPILER_LAUNCHER=${CMAKE_CXX_COMPILER_LAUNCHER})
endif()

if(APPLE)
    set(CODEC2_CMAKE_ARGS ${CODEC2_CMAKE_ARGS} -DCMAKE_AR=${CMAKE_AR} -DCMAKE_RANLIB=${CMAKE_RANLIB})
endif(APPLE)

if(CMAKE_CROSSCOMPILING)
    set(CODEC2_CMAKE_ARGS ${CODEC2_CMAKE_ARGS} -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE})
endif()

if(BUILD_OSX_UNIVERSAL)
    set(CODEC2_CMAKE_ARGS ${CODEC2_CMAKE_ARGS} -DBUILD_OSX_UNIVERSAL=1)
endif(BUILD_OSX_UNIVERSAL)

# Pi 500 patch: with DISABLE_CPU_OPTIMIZATION=ON, LPCNet presumes every CPU
# feature and picks -mavx (x86 only); its NEON branch adds -mfpu=neon, which
# aarch64 GCC rejects too. On anything not x86, turn them all off: LPCNet's
# vec.h uses NEON on aarch64 through __ARM_NEON without any flag.
set(HORIZON_LPCNET_CPU_ARGS "")
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|i.86|x86)$")
    set(HORIZON_LPCNET_CPU_ARGS -DAVX=OFF -DAVX2=OFF -DSSE=OFF -DNEON=OFF)
endif()

# FreeDV 2020 requires the original LPCNet model, separate from RADE.
include(ExternalProject)
set(HORIZON_THIRD_PARTY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
file(SHA256 "${HORIZON_THIRD_PARTY_DIR}/lpcnet_191005_v1.0.tgz" HORIZON_LPCNET_MODEL_SHA256)
if(NOT HORIZON_LPCNET_MODEL_SHA256 STREQUAL "509440924751fdd87ffaa5683ee3dddd937af5c833b9104ccce65d51614926c8")
    message(FATAL_ERROR "The FreeDV 2020 model archive is missing or altered.")
endif()
set(HORIZON_LPCNET_DIR "${CMAKE_CURRENT_BINARY_DIR}/legacy_lpcnet_build")
if(WIN32)
    set(HORIZON_LPCNET_RUNTIME "${HORIZON_LPCNET_DIR}/src/${CMAKE_SHARED_LIBRARY_PREFIX}lpcnetfreedv${CMAKE_SHARED_LIBRARY_SUFFIX}")
    set(HORIZON_LPCNET_LINK_FILE "${HORIZON_LPCNET_DIR}/src/${CMAKE_IMPORT_LIBRARY_PREFIX}lpcnetfreedv${CMAKE_IMPORT_LIBRARY_SUFFIX}")
else()
    set(HORIZON_LPCNET_LINK_FILE "${HORIZON_LPCNET_DIR}/src/${CMAKE_SHARED_LIBRARY_PREFIX}lpcnetfreedv${CMAKE_SHARED_LIBRARY_SUFFIX}")
endif()
ExternalProject_Add(build_horizon_lpcnet
    URL "${HORIZON_THIRD_PARTY_DIR}/LPCNet-v0.5.tar.gz"
    URL_HASH SHA256=8c01fb69fc5ef1e33b654d811161c3df3759878c7c61c5d66a149751bd680516
    BINARY_DIR "${HORIZON_LPCNET_DIR}"
    PATCH_COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${HORIZON_THIRD_PARTY_DIR}/lpcnet_191005_v1.0.tgz" "<BINARY_DIR>/lpcnet_191005_v1.0.tgz"
    CMAKE_ARGS ${CODEC2_CMAKE_ARGS} -DDISABLE_CPU_OPTIMIZATION=ON ${HORIZON_LPCNET_CPU_ARGS}
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    BUILD_COMMAND ${CMAKE_COMMAND} --build . --target lpcnetfreedv
    BUILD_BYPRODUCTS "${HORIZON_LPCNET_LINK_FILE}"
    INSTALL_COMMAND ""
)
add_library(horizon_lpcnet SHARED IMPORTED)
add_dependencies(horizon_lpcnet build_horizon_lpcnet)
if(WIN32)
    set_target_properties(horizon_lpcnet PROPERTIES
        IMPORTED_IMPLIB "${HORIZON_LPCNET_LINK_FILE}"
        IMPORTED_LOCATION "${HORIZON_LPCNET_RUNTIME}")
else()
    set_target_properties(horizon_lpcnet PROPERTIES IMPORTED_LOCATION "${HORIZON_LPCNET_LINK_FILE}")
endif()

# Build the legacy modem library against that separate vocoder.
ExternalProject_Add(build_codec2
   # Pi 500 patch: copy codec2 into the build tree. Pointing SOURCE_DIR into
   # third_party/ breaks CMAKE_DISABLE_SOURCE_CHANGES on CMake 3.25 (Debian 12).
   SOURCE_DIR "${CMAKE_CURRENT_BINARY_DIR}/horizon_codec2_src"
   DOWNLOAD_COMMAND ${CMAKE_COMMAND} -E copy_directory
       "${HORIZON_THIRD_PARTY_DIR}/codec2-1.2.0" "<SOURCE_DIR>"
   BINARY_DIR horizon_codec2_build
   CMAKE_ARGS ${CODEC2_CMAKE_ARGS} -DLPCNET_BUILD_DIR=${HORIZON_LPCNET_DIR}
   DEPENDS build_horizon_lpcnet
   CMAKE_CACHE_ARGS -DCMAKE_OSX_DEPLOYMENT_TARGET:STRING=${CMAKE_OSX_DEPLOYMENT_TARGET}
   BUILD_COMMAND ${CMAKE_COMMAND} --build . --target codec2
   BUILD_BYPRODUCTS <BINARY_DIR>/src/libcodec2${CMAKE_STATIC_LIBRARY_SUFFIX}
   INSTALL_COMMAND ""
)

ExternalProject_Get_Property(build_codec2 BINARY_DIR)
ExternalProject_Get_Property(build_codec2 SOURCE_DIR)
add_library(codec2 STATIC IMPORTED)
add_dependencies(codec2 build_codec2)

set_target_properties(codec2 PROPERTIES
    IMPORTED_LOCATION "${BINARY_DIR}/src/libcodec2${CMAKE_STATIC_LIBRARY_SUFFIX}"
    IMPORTED_IMPLIB   "${BINARY_DIR}/src/libcodec2${CMAKE_IMPORT_LIBRARY_SUFFIX}"
)

target_link_libraries(codec2 INTERFACE horizon_lpcnet)

set(HORIZON_CODEC2_INCLUDE_DIRS "${SOURCE_DIR}/src" "${BINARY_DIR}")


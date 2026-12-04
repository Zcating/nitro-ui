# Builds the Hermes engine and the Nitro UI Node-API glue for OpenHarmony arm64.
#
# The Apple side of nitro-ui builds Hermes through SwiftPM (see `../Package.swift`),
# which requires Xcode 27 / Swift 6.4 and only runs on Apple platforms. This project
# is the OpenHarmony counterpart: it cross compiles the very same pinned Hermes sources
# with the OpenHarmony NDK and CMake, and never goes through SwiftPM.
#
# Configure it through `../harmony/build-ohos.sh`, which also builds the host
# compilers (`shermes` / `hermesc`) that the Hermes build needs.

cmake_minimum_required(VERSION 3.21.0)
project(NitroUIHermesOHOS LANGUAGES C CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "OHOS")
  message(FATAL_ERROR
    "NitroUIHermesOHOS must be cross compiled with the OpenHarmony toolchain file "
    "(native/build/cmake/ohos.toolchain.cmake).")
endif()

if(NOT DEFINED NITRO_UI_HERMES_SOURCE)
  message(FATAL_ERROR "NITRO_UI_HERMES_SOURCE must point at the Hermes sources.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# The libraries find each other next to themselves inside the HAP.
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)

# ---------------------------------------------------------------------------------------
# Hermes configuration
#
# These flags mirror the Apple build (`../Package.swift`) and the Android build
# (`../../nitro-ui-runtime/android/CMakeLists.txt`) so the same JavaScript behaves the
# same way on OpenHarmony.
# ---------------------------------------------------------------------------------------
set(HERMES_ENABLE_NAPI OFF CACHE BOOL "" FORCE)
set(HERMES_ENABLE_TOOLS OFF CACHE BOOL "" FORCE)
set(HERMES_ENABLE_TEST_SUITE OFF CACHE BOOL "" FORCE)
# Hermes only ships Intl backends for Apple and Android. Its ICU backed implementation
# was removed upstream, so OpenHarmony runs without Intl.
set(HERMES_ENABLE_INTL OFF CACHE BOOL "" FORCE)
set(HERMES_ENABLE_DEBUGGER OFF CACHE BOOL "" FORCE)
set(HERMES_SLOW_DEBUG OFF CACHE BOOL "" FORCE)
set(HERMES_ALLOW_BOOST_CONTEXT 0 CACHE STRING "" FORCE)
set(HERMESVM_ALLOW_JIT 0 CACHE STRING "" FORCE)
# Compile Hermes' own JavaScript into a static unit, like the Apple and Android builds.
set(HERMESVM_INTERNAL_JAVASCRIPT_NATIVE ON CACHE BOOL "" FORCE)
set(HERMES_IS_ANDROID OFF CACHE BOOL "" FORCE)
set(HERMES_UNICODE_LITE OFF CACHE BOOL "" FORCE)
if(NITRO_UI_HERMES_VERSION)
  set(HERMES_RELEASE_VERSION "${NITRO_UI_HERMES_VERSION}" CACHE STRING "" FORCE)
endif()
# The Hermes build compiles its internal JavaScript with a *host* `shermes` binary.
# `NITRO_UI_HERMES_HOST_COMPILERS` points at the host build directory.
set(IMPORT_HOST_COMPILERS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ImportHostCompilers.cmake"
    CACHE FILEPATH "" FORCE)

add_subdirectory("${NITRO_UI_HERMES_SOURCE}" hermes EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------------------
# libhermes.so - the Hermes engine (VM + JSI) for OpenHarmony arm64
#
# Upstream builds the engine as the shared library `hermesvm`. We keep that target and
# rename the artifact to `libhermes.so`, which is the name nitro-ui uses for the engine
# on every platform. JSI is linked with `--whole-archive` so the whole JSI API stays
# available to the Node-API glue that links against this library.
# ---------------------------------------------------------------------------------------
target_link_libraries(hermesvm PRIVATE "-Wl,--whole-archive" jsi "-Wl,--no-whole-archive")
set_target_properties(hermesvm PROPERTIES OUTPUT_NAME hermes)

# ---------------------------------------------------------------------------------------
# libnitrohermes.so - the Node-API glue ArkTS talks to
# ---------------------------------------------------------------------------------------
add_library(nitro_hermes_napi SHARED
  src/NitroHermesNapi.cpp
)
target_include_directories(nitro_hermes_napi PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(nitro_hermes_napi PRIVATE hermesvm ace_napi.z hilog_ndk.z)
target_compile_definitions(nitro_hermes_napi PRIVATE
  HERMES_RELEASE_VERSION="${NITRO_UI_HERMES_VERSION}")
set_target_properties(nitro_hermes_napi PROPERTIES
  OUTPUT_NAME nitrohermes
  BUILD_WITH_INSTALL_RPATH ON
  BUILD_RPATH "$ORIGIN"
  INSTALL_RPATH "$ORIGIN")

# The Static Hermes unit is generated on the host by `shermes -emit-c` and compiled into
# the glue. It is optional: without it the glue can only evaluate JavaScript source.
if(NITRO_UI_HARMONY_FRAMEWORK_SOURCE)
  get_filename_component(NITRO_UI_HARMONY_FRAMEWORK_SOURCE
    "${NITRO_UI_HARMONY_FRAMEWORK_SOURCE}" ABSOLUTE)
  if(NOT EXISTS "${NITRO_UI_HARMONY_FRAMEWORK_SOURCE}")
    message(FATAL_ERROR "NITRO_UI_HARMONY_FRAMEWORK_SOURCE does not exist: ${NITRO_UI_HARMONY_FRAMEWORK_SOURCE}")
  endif()
  message(STATUS "Compiling the Static Hermes unit ${NITRO_UI_HARMONY_FRAMEWORK_SOURCE} into the glue")
  set_source_files_properties("${NITRO_UI_HARMONY_FRAMEWORK_SOURCE}" PROPERTIES
    GENERATED TRUE
    COMPILE_DEFINITIONS "STATIC_HERMES;NDEBUG"
    COMPILE_OPTIONS "-std=gnu11;-fno-strict-aliasing;-fno-strict-overflow"
  )
  target_sources(nitro_hermes_napi PRIVATE "${NITRO_UI_HARMONY_FRAMEWORK_SOURCE}")
  target_compile_definitions(nitro_hermes_napi PRIVATE NITRO_UI_STATIC_FRAMEWORK)
endif()

if(NITRO_UI_HARMONY_OUTPUT_DIR)
  set_target_properties(nitro_hermes_napi hermesvm PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${NITRO_UI_HARMONY_OUTPUT_DIR}")
endif()

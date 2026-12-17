# Builds the NitroUI runtime for OpenHarmony arm64 as a single shared library
# (`libnitroui.so`) containing the OpenAI ArkUI renderer, core, navigation and
# glass HybridObject implementations, the Yoga layout provider and the Node-API
# host. It links against the prebuilt Hermes engine in `nitro-hermes/.build`.

cmake_minimum_required(VERSION 3.22.1)
project(NitroUIHarmony LANGUAGES C CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "OHOS")
  message(FATAL_ERROR "NitroUIHarmony must be cross compiled with the OpenHarmony toolchain file.")
endif()

get_filename_component(NITRO_UI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)

set(NITRO_UI_HERMES_BUILD_DIR "${NITRO_UI_ROOT}/packages/nitro-hermes/.build" CACHE PATH "")
set(NITRO_UI_HERMES_OUTPUT_DIR "${NITRO_UI_HERMES_BUILD_DIR}/output" CACHE PATH "")
set(NITRO_UI_HERMES_SOURCE "${NITRO_UI_ROOT}/packages/nitro-hermes/hermes" CACHE PATH "")
set(NITRO_UI_HERMES_CONFIG_DIR "${NITRO_UI_HERMES_BUILD_DIR}/hermes-ohos/hermes/lib/config" CACHE PATH "")
set(NITRO_UI_FRAMEWORK_SOURCE "" CACHE FILEPATH "Optional Static Hermes framework.c")

if(NOT EXISTS "${NITRO_UI_HERMES_OUTPUT_DIR}/libhermes.so")
  message(FATAL_ERROR "Missing ${NITRO_UI_HERMES_OUTPUT_DIR}/libhermes.so. Build nitro-hermes for OHOS first.")
endif()

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-error=unused-command-line-argument -Wno-unused-command-line-argument")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-error=unused-command-line-argument -Wno-unused-command-line-argument")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)

set(NITRO_UI_RUNTIME "${NITRO_UI_ROOT}/packages/nitro-ui-runtime")
set(NITRO_UI_RENDERER "${NITRO_UI_ROOT}/packages/nitro-ui-renderer")
set(NITRO_UI_CORE "${NITRO_UI_ROOT}/packages/nitro-ui-core")
set(NITRO_UI_NAVIGATION "${NITRO_UI_ROOT}/packages/nitro-ui-navigation")
set(NITRO_UI_GLASS "${NITRO_UI_ROOT}/packages/nitro-ui-glass")
set(NITRO_UI_LAYOUT "${NITRO_UI_ROOT}/packages/nitro-ui-layout")
set(NITRO_UI_LAYOUT_YOGA "${NITRO_UI_ROOT}/packages/nitro-ui-layout-yoga")
set(NITRO_CORE "${NITRO_UI_ROOT}/node_modules/nitro-core/native")
# Nitro core's Compat.hpp shims OpenHarmony libc++ 15 (<ranges>,
# make_unique_for_overwrite). Force-include it because third-party ada.cpp calls
# std::ranges algorithms without including NitroModules/NitroDefines.hpp.
# TODO: Remove once the OpenHarmony SDK ships libc++ 16
# (https://github.com/Zcating/nitro/issues/2,
# https://github.com/Zcating/nitro/pull/3).
set(NITRO_UI_COMPAT_HEADER "${NITRO_CORE}/cpp/include/NitroModules/Compat.hpp")

set(NITRO_UI_CORE_HARMONY_GENERATED "${NITRO_UI_CORE}/nitrogen/generated/harmony/c++")
set(NITRO_UI_RENDERER_HARMONY_GENERATED "${NITRO_UI_RENDERER}/nitrogen/generated/harmony/c++")
set(NITRO_UI_NAVIGATION_HARMONY_GENERATED "${NITRO_UI_NAVIGATION}/nitrogen/generated/harmony/c++")
set(NITRO_UI_GLASS_HARMONY_GENERATED "${NITRO_UI_GLASS}/nitrogen/generated/harmony/c++")

add_library(hermesvm SHARED IMPORTED)
set_target_properties(hermesvm PROPERTIES
  IMPORTED_LOCATION "${NITRO_UI_HERMES_OUTPUT_DIR}/libhermes.so")

# Nitro core (the standalone JSI runtime) cross compiled for OpenHarmony.
file(GLOB NITRO_CORE_SOURCES CONFIGURE_DEPENDS "${NITRO_CORE}/cpp/src/*.cpp")

# Build the layout provider.
add_library(NitroLayout STATIC "${NITRO_UI_LAYOUT}/Sources/NitroLayout/Handle.cpp")
target_include_directories(NitroLayout PUBLIC "${NITRO_UI_LAYOUT}/include")
add_subdirectory("${NITRO_UI_LAYOUT_YOGA}" layout-yoga EXCLUDE_FROM_ALL)

set(NITRO_LAYOUT_C "${NITRO_UI_LAYOUT}/Generated/nitroLayout.c")
set_source_files_properties("${NITRO_LAYOUT_C}" PROPERTIES
  GENERATED TRUE
  COMPILE_DEFINITIONS "STATIC_HERMES;NDEBUG"
  COMPILE_OPTIONS "-fno-strict-aliasing;-fno-strict-overflow")
set(NITRO_ADA_C "${NITRO_UI_CORE}/third-party/ada/src/ada.cpp")

add_library(nitroui SHARED
  src/main/cpp/NitroUIHarmonyNapi.cpp
  src/main/cpp/HarmonyPlatform.cpp
  src/main/cpp/HarmonyDispatcher.cpp
  src/main/cpp/HarmonyThreadUtils.cpp
  "${NITRO_UI_RENDERER}/harmony/src/main/cpp/HarmonyRenderer.cpp"
  "${NITRO_UI_RENDERER}/harmony/src/main/cpp/HarmonyRendererExtra.cpp"
  "${NITRO_UI_RENDERER}/harmony/src/main/cpp/HarmonyRendererRuntime.cpp"
  "${NITRO_UI_CORE}/harmony/src/main/cpp/HarmonyCoreClasses.cpp"
  "${NITRO_UI_NAVIGATION}/harmony/src/main/cpp/HarmonyNavigationClasses.cpp"
  "${NITRO_UI_GLASS}/harmony/src/main/cpp/HarmonyGlassClasses.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridAnimatorSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridAppearanceSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridApplicationSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridContainerViewSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridFontsSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridGestureRecognizerSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridImageFactorySpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridImageLoaderSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridImageSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridImageViewSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridKeyboardSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridLabelSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridListViewSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridLongPressGestureRecognizerSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridMaskedViewSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridPanGestureRecognizerSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridScreenSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridScrollViewContentSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridScrollViewSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridTapGestureRecognizerSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridTextInputSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridViewControllerSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridViewSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridWindowSceneSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/HybridWindowSpecClass.cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}/NitroUIRendererHarmonyAutolinking.cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}/HybridAnimationFrameSchedulerSpecClass.cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}/HybridLinkingSpecClass.cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}/HybridLoggerSpecClass.cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}/HybridNativeURLSearchParamsSpecClass.cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}/HybridNativeURLSpecClass.cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}/HybridPerformanceSpecClass.cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}/HybridPlatformSpecClass.cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}/HybridTimersSpecClass.cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}/NitroUICoreHarmonyAutolinking.cpp"
  "${NITRO_UI_NAVIGATION_HARMONY_GENERATED}/HybridNavigationScreenSpecClass.cpp"
  "${NITRO_UI_NAVIGATION_HARMONY_GENERATED}/HybridNavigationSharedElementSpecClass.cpp"
  "${NITRO_UI_NAVIGATION_HARMONY_GENERATED}/HybridNavigationSplitSpecClass.cpp"
  "${NITRO_UI_NAVIGATION_HARMONY_GENERATED}/HybridNavigationStackSpecClass.cpp"
  "${NITRO_UI_NAVIGATION_HARMONY_GENERATED}/HybridNavigationTabsSpecClass.cpp"
  "${NITRO_UI_NAVIGATION_HARMONY_GENERATED}/NitroUINavigationHarmonyAutolinking.cpp"
  "${NITRO_UI_GLASS_HARMONY_GENERATED}/HybridLiquidGlassSpecClass.cpp"
  "${NITRO_UI_GLASS_HARMONY_GENERATED}/HybridNativeLiquidGlassContainerViewSpecClass.cpp"
  "${NITRO_UI_GLASS_HARMONY_GENERATED}/HybridNativeLiquidGlassViewSpecClass.cpp"
  "${NITRO_UI_GLASS_HARMONY_GENERATED}/NitroGlassHarmonyAutolinking.cpp"
  "${NITRO_LAYOUT_C}"
  "${NITRO_UI_LAYOUT}/Sources/NitroUILayout/InstallHermesBindings.cpp"
  "${NITRO_ADA_C}"
  ${NITRO_CORE_SOURCES}
)

target_compile_definitions(nitroui PRIVATE
  NITRO_UI_OHOS
  ADA_INCLUDE_URL_PATTERN=0
  NITRO_JSI_HAS_FAST_UTF16=true
)

target_compile_options(nitroui PRIVATE
  $<$<COMPILE_LANGUAGE:CXX>:-include${NITRO_UI_COMPAT_HEADER}>
  $<$<COMPILE_LANGUAGE:CXX>:-fno-strict-aliasing>
  $<$<COMPILE_LANGUAGE:CXX>:-fno-strict-overflow>
)

target_include_directories(nitroui PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src/main/cpp"
  "${NITRO_CORE}/cpp/include"
  "${NITRO_UI_RENDERER}/harmony/src/main/cpp"
  "${NITRO_UI_RENDERER_HARMONY_GENERATED}"
  "${NITRO_UI_CORE}/harmony/src/main/cpp"
  "${NITRO_UI_CORE_HARMONY_GENERATED}"
  "${NITRO_UI_NAVIGATION}/harmony/src/main/cpp"
  "${NITRO_UI_NAVIGATION_HARMONY_GENERATED}"
  "${NITRO_UI_GLASS}/harmony/src/main/cpp"
  "${NITRO_UI_GLASS_HARMONY_GENERATED}"
  "${NITRO_UI_LAYOUT}/include"
  "${NITRO_UI_LAYOUT}/Generated"
  "${NITRO_UI_LAYOUT}/Sources/NitroUILayout/include"
  "${NITRO_UI_CORE}/third-party/ada/include"
  "${NITRO_UI_HERMES_SOURCE}/API"
  "${NITRO_UI_HERMES_SOURCE}/API/jsi"
  "${NITRO_UI_HERMES_SOURCE}/public"
  "${NITRO_UI_HERMES_SOURCE}/include"
  "${NITRO_UI_HERMES_CONFIG_DIR}"
)

if(NITRO_UI_FRAMEWORK_SOURCE)
  get_filename_component(NITRO_UI_FRAMEWORK_SOURCE "${NITRO_UI_FRAMEWORK_SOURCE}" ABSOLUTE)
  if(NOT EXISTS "${NITRO_UI_FRAMEWORK_SOURCE}")
    message(FATAL_ERROR "NITRO_UI_FRAMEWORK_SOURCE does not exist: ${NITRO_UI_FRAMEWORK_SOURCE}")
  endif()
  set_source_files_properties("${NITRO_UI_FRAMEWORK_SOURCE}" PROPERTIES
    GENERATED TRUE
    COMPILE_DEFINITIONS "STATIC_HERMES;NDEBUG"
    COMPILE_OPTIONS "-std=gnu11;-fno-strict-aliasing;-fno-strict-overflow"
    INCLUDE_DIRECTORIES "${NITRO_UI_HERMES_SOURCE}/include;${NITRO_UI_HERMES_CONFIG_DIR};${NITRO_UI_HERMES_SOURCE}/API")
  target_sources(nitroui PRIVATE "${NITRO_UI_FRAMEWORK_SOURCE}")
  target_compile_definitions(nitroui PRIVATE NITRO_UI_STATIC_FRAMEWORK)
endif()

target_link_libraries(nitroui PRIVATE
  NitroLayoutYoga
  hermesvm
  ace_napi.z
  ace_ndk.z
  hilog_ndk.z
  rawfile.z
)

set_target_properties(nitroui PROPERTIES
  OUTPUT_NAME nitroui
  BUILD_WITH_INSTALL_RPATH ON
  BUILD_RPATH "$ORIGIN"
  INSTALL_RPATH "$ORIGIN")

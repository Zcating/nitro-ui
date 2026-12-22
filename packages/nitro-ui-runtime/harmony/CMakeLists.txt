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
set(NITRO_MMKV "${NITRO_UI_ROOT}/packages/nitro-mmkv")
set(NITRO_NETWORKING "${NITRO_UI_ROOT}/packages/nitro-networking")
set(NITRO_UI_DEV "${NITRO_UI_ROOT}/packages/nitro-ui-dev")
set(NITRO_CORE "${NITRO_UI_ROOT}/node_modules/nitro-core/native")
# Nitro core's Compat.hpp shims OpenHarmony libc++ 15.0.4 (15004),
# which lacks std::make_unique_for_overwrite and the C++20 <ranges> algorithms
# std::ranges::{any_of, all_of, find_if, find_if_not, replace, stable_sort,
# lower_bound}. Third-party ADA compiled here (third-party/ada/src/ada.cpp pulls
# in unicode.cpp, url.cpp, url_aggregator.cpp, url_pattern_helpers.cpp and
# include/ada/url_search_params-inl.h) calls those helpers without including
# nitro-core's NitroDefines.hpp, so force-include Compat.hpp for every C++
# translation unit. nitro-core itself already includes it.
# TODO: Remove this force-include once the OpenHarmony SDK ships libc++ 16, whose
# <ranges> provides these algorithms; tracked upstream in
# https://github.com/Zcating/nitro/issues/2 and the nitro-core shim is in
# https://github.com/Zcating/nitro/pull/3.
set(NITRO_UI_COMPAT_HEADER "${NITRO_CORE}/cpp/include/NitroModules/Compat.hpp")

set(NITRO_UI_CORE_HARMONY_GENERATED "${NITRO_UI_CORE}/nitrogen/generated/harmony/c++")
set(NITRO_UI_RENDERER_HARMONY_GENERATED "${NITRO_UI_RENDERER}/nitrogen/generated/harmony/c++")
set(NITRO_UI_NAVIGATION_HARMONY_GENERATED "${NITRO_UI_NAVIGATION}/nitrogen/generated/harmony/c++")
set(NITRO_UI_GLASS_HARMONY_GENERATED "${NITRO_UI_GLASS}/nitrogen/generated/harmony/c++")
set(NITRO_MMKV_HARMONY_GENERATED "${NITRO_MMKV}/nitrogen/generated/harmony/c++")
set(NITRO_NETWORKING_HARMONY_GENERATED "${NITRO_NETWORKING}/nitrogen/generated/harmony/c++")
set(NITRO_UI_DEV_HARMONY_GENERATED "${NITRO_UI_DEV}/nitrogen/generated/harmony/c++")
set(NITRO_NETWORKING_TRANSPORT "${NITRO_NETWORKING}/third-party")
set(NITRO_FETCH "${NITRO_NETWORKING_TRANSPORT}/nitro-fetch")
set(NITRO_BROTLI "${NITRO_NETWORKING_TRANSPORT}/brotli")
# Decoder-only subset of google/brotli v1.1.0 (MIT) used by HttpDecoding.
set(NITRO_BROTLI_SOURCES
  "${NITRO_BROTLI}/common/constants.c"
  "${NITRO_BROTLI}/common/context.c"
  "${NITRO_BROTLI}/common/dictionary.c"
  "${NITRO_BROTLI}/common/platform.c"
  "${NITRO_BROTLI}/common/shared_dictionary.c"
  "${NITRO_BROTLI}/common/transform.c"
  "${NITRO_BROTLI}/dec/bit_reader.c"
  "${NITRO_BROTLI}/dec/decode.c"
  "${NITRO_BROTLI}/dec/huffman.c"
  "${NITRO_BROTLI}/dec/state.c"
)

# MMKV core (Tencent/MMKV v2.4.2) cross compiled for OpenHarmony.
set(NITRO_MMKV_CORE "${NITRO_MMKV}/third-party/mmkv/Core")
add_subdirectory("${NITRO_MMKV_CORE}" "${CMAKE_CURRENT_BINARY_DIR}/mmkv-core" EXCLUDE_FROM_ALL)

# libwebsockets and mbedTLS for the nitro-networking WebSocket transport.
# Mirror packages/nitro-networking/android/CMakeLists.txt so the in-tree static
# targets are used without installed CMake packages. libwebsockets probes these
# mbedTLS 3.6.5 symbols at configure time; MBEDTLS_FATAL_WARNINGS stays off because
# the third-party sources emit OHOS clang warnings. CMP0052 OLD matches the in-tree
# libwebsockets install-interface handling.
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
add_subdirectory("${NITRO_NETWORKING_TRANSPORT}/mbedtls" "${CMAKE_CURRENT_BINARY_DIR}/networking-mbedtls" EXCLUDE_FROM_ALL)

foreach(SYMBOL IN ITEMS
    mbedtls_md_setup mbedtls_net_init mbedtls_rsa_complete
    mbedtls_ssl_conf_alpn_protocols mbedtls_ssl_get_alpn_protocol
    mbedtls_ssl_conf_sni mbedtls_ssl_set_hs_ca_chain
    mbedtls_ssl_set_hs_own_cert mbedtls_ssl_set_hs_authmode
    mbedtls_ssl_set_verify mbedtls_x509_crt_parse_file)
  set(LWS_HAVE_${SYMBOL} 1 CACHE BOOL "" FORCE)
endforeach()
set(LWS_HAVE_mbedtls_internal_aes_encrypt 0 CACHE BOOL "" FORCE)
set(LWS_WITH_MBEDTLS ON CACHE BOOL "" FORCE)
set(LWS_WITH_SSL ON CACHE BOOL "" FORCE)
set(LWS_IPV6 ON CACHE BOOL "" FORCE)
set(LWS_WITH_SHARED OFF CACHE BOOL "" FORCE)
set(LWS_WITH_STATIC ON CACHE BOOL "" FORCE)
set(LWS_WITHOUT_SERVER ON CACHE BOOL "" FORCE)
set(LWS_WITHOUT_TESTAPPS ON CACHE BOOL "" FORCE)
set(LWS_WITHOUT_TEST_SERVER ON CACHE BOOL "" FORCE)
set(LWS_WITHOUT_DAEMONIZE ON CACHE BOOL "" FORCE)
set(LWS_WITH_LIBUV OFF CACHE BOOL "" FORCE)
set(LWS_WITH_ZLIB OFF CACHE BOOL "" FORCE)
set(LWS_WITH_HTTP2 OFF CACHE BOOL "" FORCE)
set(LWS_WITH_SECURE_STREAMS OFF CACHE BOOL "" FORCE)
set(LWS_WITH_EXPORT_LWSTARGETS OFF CACHE BOOL "" FORCE)
set(MBEDTLS_INCLUDE_DIRS "${NITRO_NETWORKING_TRANSPORT}/mbedtls/include" CACHE PATH "" FORCE)
set(MBEDTLS_LIBRARIES mbedtls mbedx509 mbedcrypto CACHE STRING "" FORCE)
set(CMAKE_POLICY_DEFAULT_CMP0052 OLD)
add_subdirectory("${NITRO_NETWORKING_TRANSPORT}/libwebsockets" "${CMAKE_CURRENT_BINARY_DIR}/networking-libwebsockets" EXCLUDE_FROM_ALL)

file(READ "${NITRO_FETCH}/cacert.pem" CA_BUNDLE)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/cacert_pem.cpp" "
namespace margelo::nitro::nitrofetchwebsockets {
extern const char kCacertPemData[] = R\"CACERT(${CA_BUNDLE})CACERT\";
extern const unsigned int kCacertPemLen = sizeof(kCacertPemData) - 1;
}
")

file(READ "${NITRO_NETWORKING_TRANSPORT}/psl/public_suffix_list.dat" PSL_DATA)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/psl_data.cpp" "
namespace margelo::nitro::networking::harmony::http {
extern const char kPublicSuffixListData[] = R\"PSL(${PSL_DATA})PSL\";
extern const unsigned int kPublicSuffixListLen = sizeof(kPublicSuffixListData) - 1;
}
")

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
  src/main/cpp/HarmonyRuntimeHost.cpp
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
  "${NITRO_MMKV_HARMONY_GENERATED}/HybridMMKVSpecClass.cpp"
  "${NITRO_MMKV_HARMONY_GENERATED}/NitroStorageHarmonyAutolinking.cpp"
  "${NITRO_MMKV}/harmony/src/main/cpp/MMKVPlatform.cpp"
  "${NITRO_MMKV}/cpp/HybridMMKV.cpp"
  "${NITRO_NETWORKING_HARMONY_GENERATED}/HybridFetchCancellationSpecClass.cpp"
  "${NITRO_NETWORKING_HARMONY_GENERATED}/HybridNetworkingSpecClass.cpp"
  "${NITRO_NETWORKING_HARMONY_GENERATED}/HybridResponseSpecClass.cpp"
  "${NITRO_NETWORKING_HARMONY_GENERATED}/HybridWebSocketSpecClass.cpp"
  "${NITRO_NETWORKING_HARMONY_GENERATED}/NitroUINetworkingHarmonyAutolinking.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/HybridFetchCancellation.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/HybridNetworking.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/HybridResponse.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/FetchState.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/HarmonyHttp.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/HttpCookies.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/HttpDecoding.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/HttpProxy.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/HybridWebSocket.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/WebSocketState.cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp/WebSocketRuntime.cpp"
  "${NITRO_FETCH}/WebSocketConnection.cpp"
  "${NITRO_FETCH}/LwsContext.cpp"
  ${NITRO_BROTLI_SOURCES}
  "${CMAKE_CURRENT_BINARY_DIR}/cacert_pem.cpp"
  "${CMAKE_CURRENT_BINARY_DIR}/psl_data.cpp"
  "${NITRO_UI_DEV_HARMONY_GENERATED}/HybridDevBundlesSpecClass.cpp"
  "${NITRO_UI_DEV_HARMONY_GENERATED}/HybridDevErrorsSpecClass.cpp"
  "${NITRO_UI_DEV_HARMONY_GENERATED}/HybridDevLoadingViewSpecClass.cpp"
  "${NITRO_UI_DEV_HARMONY_GENERATED}/HybridDevMenuSpecClass.cpp"
  "${NITRO_UI_DEV_HARMONY_GENERATED}/HybridDevToastSpecClass.cpp"
  "${NITRO_UI_DEV_HARMONY_GENERATED}/NitroUIDevHarmonyAutolinking.cpp"
  "${NITRO_UI_DEV}/harmony/src/main/cpp/HarmonyDevBundle.cpp"
  "${NITRO_UI_DEV}/harmony/src/main/cpp/HarmonyDevServer.cpp"
  "${NITRO_UI_DEV}/harmony/src/main/cpp/HarmonyDevSupport.cpp"
  "${NITRO_UI_DEV}/harmony/src/main/cpp/HybridDevClasses.cpp"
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
  "${NITRO_MMKV}/harmony/src/main/cpp"
  "${NITRO_MMKV_HARMONY_GENERATED}"
  "${NITRO_MMKV}/cpp/include"
  "${NITRO_MMKV}/cpp"
  "${NITRO_NETWORKING}/harmony/src/main/cpp"
  "${NITRO_NETWORKING_HARMONY_GENERATED}"
  "${NITRO_FETCH}"
  "${NITRO_BROTLI}/include"
  "${NITRO_NETWORKING_TRANSPORT}/libwebsockets/include"
  "${CMAKE_CURRENT_BINARY_DIR}/networking-libwebsockets"
  "${NITRO_NETWORKING_TRANSPORT}/mbedtls/include"
  "${NITRO_UI_DEV}/harmony/src/main/cpp"
  "${NITRO_UI_DEV_HARMONY_GENERATED}"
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
  core
  websockets
  mbedtls
  mbedx509
  mbedcrypto
  hermesvm
  z
  ace_napi.z
  ace_ndk.z
  hilog_ndk.z
  rawfile.z
  pasteboard
  udmf
  image_source
  image_packer
  pixelmap
)

set_target_properties(nitroui PROPERTIES
  OUTPUT_NAME nitroui
  BUILD_WITH_INSTALL_RPATH ON
  BUILD_RPATH "$ORIGIN"
  INSTALL_RPATH "$ORIGIN")

#include "HarmonyRendererClasses.hpp"
#include "HarmonyNavigationClasses.hpp"

#include "HarmonyDispatcher.hpp"
#include "HarmonyPlatform.hpp"
#include "HarmonyRuntimeHost.hpp"

#include "NitroUICoreHarmonyAutolinking.hpp"
#include "NitroUIDevHarmonyAutolinking.hpp"
#include "NitroGlassHarmonyAutolinking.hpp"
#include "HarmonyDevServer.hpp"
#include "HarmonyDevSupport.hpp"
#include "FetchState.hpp"
#include "NitroStorageHarmonyAutolinking.hpp"
#include "NitroUINavigationHarmonyAutolinking.hpp"
#include "NitroUINetworkingHarmonyAutolinking.hpp"
#include "NitroUIRendererHarmonyAutolinking.hpp"
#include "WebSocketRuntime.hpp"

#include <NitroModules/InstallNitro.hpp>
#include <NitroUILayout/InstallHermesBindings.hpp>

#include <arkui/native_interface.h>
#include <arkui/native_node.h>
#include <arkui/native_node_napi.h>
#include <hermes/hermes.h>
#include <hilog/log.h>
#include <jsi/jsi.h>
#include <napi/native_api.h>
#include <rawfile/raw_file_manager.h>

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

using namespace facebook;

#ifdef NITRO_UI_STATIC_FRAMEWORK
extern "C" SHUnit* sh_export_nitro_framework(void);
#endif

namespace {

constexpr const char* kTag = "NitroUI/Harmony";

void logInfo(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  char buffer[2048];
  vsnprintf(buffer, sizeof(buffer), format, arguments);
  va_end(arguments);
  OH_LOG_Print(LOG_APP, LOG_INFO, 0xD00, kTag, "%{public}s", buffer);
}

void logError(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  char buffer[2048];
  vsnprintf(buffer, sizeof(buffer), format, arguments);
  va_end(arguments);
  OH_LOG_Print(LOG_APP, LOG_ERROR, 0xD00, kTag, "%{public}s", buffer);
}

void logConsoleMessage(LogLevel level, const std::string& message) {
  OH_LOG_Print(LOG_APP, level, 0xD00, kTag, "%{public}s", message.c_str());
}

std::string formatConsoleArguments(facebook::jsi::Runtime& runtime, const facebook::jsi::Value* args, size_t count, size_t first) {
  std::string message;
  for (size_t index = first; index < count; ++index) {
    if (index > first) message += ' ';
    try {
      message += args[index].toString(runtime).utf8(runtime);
    } catch (...) {
      message += "[unprintable]";
    }
  }
  return message;
}

// Hermes has no console global. The bundle's installGlobals replaces console
// later, but modules evaluated before it already log (nitro-core warns when
// the native and JS versions differ), so provide a hilog-backed console first.
void installConsole(facebook::jsi::Runtime& runtime) {
  auto console = facebook::jsi::Object(runtime);
  auto addMethod = [&](const char* name, LogLevel level) {
    auto method = facebook::jsi::Function::createFromHostFunction(
        runtime, facebook::jsi::PropNameID::forAscii(runtime, name), 1,
        [level](facebook::jsi::Runtime& rt, const facebook::jsi::Value&, const facebook::jsi::Value* args, size_t count) {
          logConsoleMessage(level, formatConsoleArguments(rt, args, count, 0));
          return facebook::jsi::Value::undefined();
        });
    console.setProperty(runtime, name, std::move(method));
  };
  addMethod("debug", LOG_INFO);
  addMethod("info", LOG_INFO);
  addMethod("log", LOG_INFO);
  addMethod("warn", LOG_WARN);
  addMethod("error", LOG_ERROR);
  auto assertMethod = facebook::jsi::Function::createFromHostFunction(
      runtime, facebook::jsi::PropNameID::forAscii(runtime, "assert"), 1,
      [](facebook::jsi::Runtime& rt, const facebook::jsi::Value&, const facebook::jsi::Value* args, size_t count) {
        bool passed = false;
        if (count > 0) {
          try {
            auto toBoolean = rt.global().getPropertyAsFunction(rt, "Boolean");
            const facebook::jsi::Value* condition = args;
            const size_t conditionCount = 1;
            passed = toBoolean.call(rt, condition, conditionCount).getBool();
          } catch (...) {
          }
        }
        if (!passed) {
          std::string message = formatConsoleArguments(rt, args, count, 1);
          logConsoleMessage(LOG_ERROR, message.empty() ? "Assertion failed" : "Assertion failed: " + message);
        }
        return facebook::jsi::Value::undefined();
      });
  console.setProperty(runtime, "assert", std::move(assertMethod));
  runtime.global().setProperty(runtime, "console", std::move(console));
}

bool getNamed(napi_env env, napi_value object, const char* name, napi_value* out) {
  bool has = false;
  if (napi_has_named_property(env, object, name, &has) != napi_ok || !has) return false;
  return napi_get_named_property(env, object, name, out) == napi_ok;
}

double getDouble(napi_env env, napi_value object, const char* name, double fallback) {
  napi_value value = nullptr;
  if (!getNamed(env, object, name, &value)) return fallback;
  double result = fallback;
  if (napi_get_value_double(env, value, &result) != napi_ok) {
    int32_t integer = 0;
    if (napi_get_value_int32(env, value, &integer) == napi_ok) return static_cast<double>(integer);
    return fallback;
  }
  return result;
}

std::string getString(napi_env env, napi_value object, const char* name) {
  napi_value value = nullptr;
  if (!getNamed(env, object, name, &value)) return {};
  size_t length = 0;
  if (napi_get_value_string_utf8(env, value, nullptr, 0, &length) != napi_ok) return {};
  std::string result(length, '\0');
  if (napi_get_value_string_utf8(env, value, result.data(), length + 1, &length) != napi_ok) return {};
  result.resize(length);
  return result;
}

void getCallbackRef(napi_env env, napi_value object, const char* name, napi_ref* out) {
  *out = nullptr;
  napi_value value = nullptr;
  if (!getNamed(env, object, name, &value)) return;
  napi_valuetype valueType = napi_undefined;
  if (napi_typeof(env, value, &valueType) != napi_ok || valueType != napi_function) return;
  if (napi_create_reference(env, value, 1, out) != napi_ok) *out = nullptr;
}

void stopRuntime() {
  margelo::nitro::harmony_runtime::RuntimeHolder& holder = margelo::nitro::harmony_runtime::runtimeHolder();
  if (!holder.started) return;
  holder.started = false;
  margelo::nitro::harmony_runtime::setHostJSEntry(nullptr);
  margelo::nitro::dev::harmony::shutdownDev();
  if (holder.dispatcher) {
    holder.dispatcher->invalidate();
  }
  margelo::nitro::networking::harmony::shutdownFetching();
  margelo::nitro::networking::harmony::WebSocketRuntime::close();
  // Stop detaches the root up front for the same reason dev reload does: the
  // destructor may run later if JavaScript still holds the window wrapper.
  if (holder.window) holder.window->unmountRoot();
  holder.window.reset();
  holder.dispatcher.reset();
  holder.runtime.reset();
  margelo::nitro::harmony_runtime::shutdownHarmonyPlatform();
  logInfo("runtime stopped");
}

napi_value throwError(napi_env env, const std::string& message) {
  napi_throw_error(env, nullptr, message.c_str());
  return nullptr;
}

napi_value start(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc < 1) {
    return throwError(env, "NitroUI.start(options) expects an options object.");
  }
  napi_valuetype type = napi_undefined;
  napi_typeof(env, argv[0], &type);
  if (type != napi_object) {
    return throwError(env, "NitroUI.start(options) expects an options object.");
  }

  logInfo("start called");
  margelo::nitro::harmony_runtime::RuntimeHolder& holder = margelo::nitro::harmony_runtime::runtimeHolder();
  if (holder.started) {
    stopRuntime();
  }

  margelo::nitro::harmony_runtime::PlatformConfig config;
  config.env = env;

  napi_value uiContextValue = nullptr;
  if (!getNamed(env, argv[0], "uiContext", &uiContextValue) ||
      OH_ArkUI_GetContextFromNapiValue(env, uiContextValue, &config.uiContext) != ARKUI_ERROR_CODE_NO_ERROR) {
    return throwError(env, "NitroUI.start needs a valid uiContext.");
  }
  napi_value contentValue = nullptr;
  if (!getNamed(env, argv[0], "content", &contentValue) ||
      OH_ArkUI_GetNodeContentFromNapiValue(env, contentValue, &config.content) != ARKUI_ERROR_CODE_NO_ERROR) {
    return throwError(env, "NitroUI.start needs a valid content NodeContent.");
  }
  napi_value resourceManagerValue = nullptr;
  if (getNamed(env, argv[0], "resourceManager", &resourceManagerValue)) {
    config.resourceManager = OH_ResourceManager_InitNativeResourceManager(env, resourceManagerValue);
  }
  config.filesDirectory = getString(env, argv[0], "filesDirectory");
  config.width = getDouble(env, argv[0], "width", 0);
  config.height = getDouble(env, argv[0], "height", 0);
  config.density = getDouble(env, argv[0], "density", 1);
  config.safeAreaTop = getDouble(env, argv[0], "safeAreaTop", 0);
  config.safeAreaRight = getDouble(env, argv[0], "safeAreaRight", 0);
  config.safeAreaBottom = getDouble(env, argv[0], "safeAreaBottom", 0);
  config.safeAreaLeft = getDouble(env, argv[0], "safeAreaLeft", 0);
  const std::string devServerURL = getString(env, argv[0], "devServerURL");
  const bool devMode = !devServerURL.empty();
  config.systemDark = getString(env, argv[0], "colorScheme") == "dark";
  getCallbackRef(env, argv[0], "registerFont", &config.registerFontCallback);
  getCallbackRef(env, argv[0], "openURL", &config.openURLCallback);
  getCallbackRef(env, argv[0], "dismissKeyboard", &config.dismissKeyboardCallback);
  getCallbackRef(env, argv[0], "onSplashScreenChange", &config.splashCallback);

  try {
    margelo::nitro::harmony_runtime::initializeHarmonyPlatform(config);
    ::margelo::nitro::navigation::harmony::initializeNavigationHostBridge();
    ::margelo::nitro::renderer::harmony::initializeRendererHostBridge();
    logInfo("platform initialized viewport=%gx%g density=%g", config.width, config.height, config.density);
    auto runtimeConfig = ::hermes::vm::RuntimeConfig::Builder()
                             .withES6BlockScoping(true)
                             .withES6Proxy(true)
                             .withEnableGenerator(true)
                             .withEnableAsyncGenerators(true)
                             .withIntl(false)
                             .withMicrotaskQueue(true)
                             .build();
    holder.runtime = facebook::hermes::makeHermesRuntime(runtimeConfig);
    logInfo("hermes runtime created");
    holder.dispatcher = std::make_shared<margelo::nitro::harmony_runtime::HarmonyDispatcher>(*holder.runtime);
    margelo::nitro::networking::harmony::WebSocketRuntime::install(holder.dispatcher);
    margelo::nitro::harmony_runtime::setHostJSEntry(
        [dispatcher = holder.dispatcher, runtime = holder.runtime.get()](const std::function<void()>& function) {
          if (dispatcher && runtime) dispatcher->withJSEntry(*runtime, function);
        });
    holder.env = env;

    holder.dispatcher->withJSEntry(*holder.runtime, [&] {
      installConsole(*holder.runtime);
      margelo::nitro::layout::installHermesBindings(*holder.runtime);
      margelo::nitro::install(*holder.runtime, holder.dispatcher);
      margelo::nitro::renderer::harmony::registerHarmonyClasses();
      margelo::nitro::core::harmony::registerHarmonyClasses();
      margelo::nitro::navigation::harmony::registerHarmonyClasses();
      margelo::nitro::glass::harmony::registerHarmonyClasses();
      margelo::nitro::storage::harmony::registerHarmonyClasses();
      margelo::nitro::networking::harmony::registerHarmonyClasses();
      margelo::nitro::dev::harmony::registerHarmonyClasses();

      if (!devMode) {
#ifdef NITRO_UI_STATIC_FRAMEWORK
        logInfo("evaluating Static Hermes framework");
        auto& hermes = static_cast<facebook::hermes::IHermes&>(static_cast<facebook::hermes::HermesRuntime&>(*holder.runtime));
        hermes.evaluateSHUnit(&sh_export_nitro_framework);
#else
        std::string source;
        if (!margelo::nitro::harmony_runtime::readRawFile("nitro-ui-harmony.js", source)) {
          // Fallback for development: the bundle is expected in rawfile.
          throw std::runtime_error("Missing rawfile nitro-ui-harmony.js");
        }
        logInfo("evaluating %zu bytes of JavaScript source", source.size());
        std::string error;
        if (!margelo::nitro::harmony_runtime::evaluateJavaScriptSource(source, "nitro-ui-harmony.js", &error)) {
          throw std::runtime_error(error.empty() ? "Failed to evaluate nitro-ui-harmony.js" : error);
        }
#endif
        logInfo("JavaScript evaluated");
        margelo::nitro::dev::harmony::markDevAppLoaded();
      }
    });

    if (!devMode) {
      holder.dispatcher->withJSEntry(*holder.runtime, [&] {
        logInfo("creating window");
        holder.window = margelo::nitro::renderer::harmony::HybridApplication::createWindow();
        logInfo("window created %s", holder.window ? "yes" : "no");
        if (!holder.window) {
          throw std::runtime_error("Application.registerRoot returned no window.");
        }
        holder.window->makeKeyAndVisible();
        logInfo("window visible");
      });
      holder.started = true;
      logInfo("start finished");
    } else {
      holder.started = true;
      logInfo("entering dev mode for %s", devServerURL.c_str());
      margelo::nitro::dev::harmony::startDevMode(devServerURL);
      logInfo("start finished in dev mode; launcher shown");
    }
    margelo::nitro::harmony_runtime::postToMainThread([] {});
  } catch (const std::exception& exception) {
    logError("start failed: %s", exception.what());
    stopRuntime();
    return throwError(env, std::string("NitroUI.start failed: ") + exception.what());
  } catch (...) {
    logError("start failed with unknown error");
    stopRuntime();
    return throwError(env, "NitroUI.start failed with an unknown error.");
  }

  napi_value result = nullptr;
  napi_get_undefined(env, &result);
  return result;
}

napi_value stop(napi_env env, napi_callback_info info) {
  stopRuntime();
  napi_value result = nullptr;
  napi_get_undefined(env, &result);
  return result;
}

napi_value reload(napi_env env, napi_callback_info info) {
  // The standalone host cannot replace the AOT unit in place.
  logInfo("reload requested; restarting runtime is required");
  napi_value result = nullptr;
  napi_get_undefined(env, &result);
  return result;
}

double argDouble(napi_env env, napi_value* argv, size_t argc, size_t index) {
  if (index >= argc || argv[index] == nullptr) return 0;
  double value = 0;
  if (napi_get_value_double(env, argv[index], &value) == napi_ok) return value;
  int32_t integer = 0;
  if (napi_get_value_int32(env, argv[index], &integer) == napi_ok) return static_cast<double>(integer);
  return 0;
}

napi_value setKeyboardHeight(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  margelo::nitro::harmony_runtime::hostSetKeyboardHeightPx(argDouble(env, argv, argc, 0));
  napi_value result = nullptr;
  napi_get_undefined(env, &result);
  return result;
}

napi_value setSafeArea(napi_env env, napi_callback_info info) {
  size_t argc = 4;
  napi_value argv[4] = {nullptr, nullptr, nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  margelo::nitro::harmony_runtime::hostSetSafeArea(argDouble(env, argv, argc, 0), argDouble(env, argv, argc, 1),
                                                  argDouble(env, argv, argc, 2), argDouble(env, argv, argc, 3));
  napi_value result = nullptr;
  napi_get_undefined(env, &result);
  return result;
}

napi_value setViewport(napi_env env, napi_callback_info info) {
  size_t argc = 2;
  napi_value argv[2] = {nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  margelo::nitro::harmony_runtime::hostSetViewport(argDouble(env, argv, argc, 0), argDouble(env, argv, argc, 1));
  napi_value result = nullptr;
  napi_get_undefined(env, &result);
  return result;
}

napi_value setColorScheme(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  bool dark = false;
  if (argc > 0 && argv[0] != nullptr) napi_get_value_bool(env, argv[0], &dark);
  margelo::nitro::harmony_runtime::hostSetSystemDark(dark);
  napi_value result = nullptr;
  napi_get_undefined(env, &result);
  return result;
}

napi_value dispatchBackPress(napi_env env, napi_callback_info info) {
  bool handled = false;
  if (margelo::nitro::harmony_runtime::keyboardHeightPx() > 0) {
    // The IME consumes the first Back press while the keyboard is up, matching Android.
    ::margelo::nitro::renderer::harmony::KeyboardDismissOptions options;
    options.keepFocus = true;
    options.animated = true;
    (void)::margelo::nitro::renderer::harmony::HybridKeyboard::dismiss(options);
    handled = true;
  } else {
    handled = margelo::nitro::harmony_runtime::dispatchBackPress();
  }
  napi_value result = nullptr;
  napi_get_boolean(env, handled, &result);
  return result;
}

napi_value Init(napi_env env, napi_value exports) {
  napi_property_descriptor descriptors[] = {
      {"start", nullptr, start, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"stop", nullptr, stop, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"reload", nullptr, reload, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"setKeyboardHeight", nullptr, setKeyboardHeight, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"setSafeArea", nullptr, setSafeArea, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"setViewport", nullptr, setViewport, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"setColorScheme", nullptr, setColorScheme, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"dispatchBackPress", nullptr, dispatchBackPress, nullptr, nullptr, nullptr, napi_default, nullptr},
  };
  napi_define_properties(env, exports, sizeof(descriptors) / sizeof(descriptors[0]), descriptors);
  logInfo("native module loaded");
  return exports;
}

} // namespace

static napi_module g_nitroUIModule = {
    .nm_version = 1,
    .nm_flags = 0,
    .nm_filename = nullptr,
    .nm_register_func = Init,
    .nm_modname = "nitroui",
    .nm_priv = nullptr,
    .reserved = {nullptr},
};

extern "C" __attribute__((constructor)) void RegisterNitroUIModule() {
  napi_module_register(&g_nitroUIModule);
}

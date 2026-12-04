//
//  NitroHermesNapi.cpp
//  Nitro UI - OpenHarmony
//
//  The Node-API glue between ArkTS and the Hermes engine.
//
//  The engine itself lives in `libhermes.so`, which is cross compiled from the pinned
//  Hermes sources with the OpenHarmony NDK. This file adds the thin layer that lets
//  ArkTS start a JavaScript context, run JavaScript in it, and exchange values with
//  native code.
//
//  Two different native boundaries are used on purpose:
//
//    * Node-API (`napi_*`) is the ArkTS <-> C++ boundary. It is the only interface
//      OpenHarmony offers to ArkTS, so it carries the "start the runtime" and
//      "evaluate this script" calls.
//    * JSI (`jsi::Function::createFromHostFunction`) is the JavaScript <-> C++ boundary.
//      Everything the JavaScript side can call - the round trip used to prove that JSI
//      works on OpenHarmony, and the host operations a React reconciler needs - is
//      installed through JSI, exactly like the Apple and Android builds do.
//

#include <hilog/log.h>
#include <hermes/hermes.h>
#include <jsi/jsi.h>
#include <node_api.h>

#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace facebook;

#ifdef NITRO_UI_STATIC_FRAMEWORK
/// The Static Hermes unit that `shermes -emit-c` generated. It is compiled into this
/// library, so the device never needs a JavaScript compiler.
extern "C" SHUnit* sh_export_nitro_framework(void);
#endif

namespace {

constexpr int kLogDomain = 0xD00;
constexpr const char* kLogTag = "NitroHermes";
void logMessage(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  char buffer[1024];
  vsnprintf(buffer, sizeof(buffer), format, arguments);
  va_end(arguments);
  OH_LOG_Print(LOG_APP, LOG_WARN, kLogDomain, kLogTag, "%{public}s", buffer);
}

/// A `jsi::Buffer` over a plain string, so JavaScript source can be handed to Hermes.
class StringBuffer : public jsi::Buffer {
public:
  explicit StringBuffer(std::string data) : _data(std::move(data)) {}

  size_t size() const override {
    return _data.size();
  }

  const uint8_t* data() const override {
    return reinterpret_cast<const uint8_t*>(_data.data());
  }

private:
  std::string _data;
};

/// One node of the view tree that the JavaScript side builds through the reconciler.
struct HostNode {
  int32_t id = 0;
  std::string type;
  std::string text;
  std::vector<int32_t> children;
};

/// Owns the Hermes runtime and the native state the JavaScript side can reach.
class Bridge {
public:
  static Bridge& shared() {
    static Bridge instance;
    return instance;
  }

  jsi::Runtime* runtime() {
    return _runtime.get();
  }

  /// The Hermes runtime, with the Hermes specific API on it.
  facebook::hermes::HermesRuntime* hermesRuntime() {
    return _runtime.get();
  }

  napi_env env() const {
    return _env;
  }

  void setEnv(napi_env env) {
    _env = env;
  }

  /// Creates the Hermes runtime. The configuration mirrors the Apple and Android builds.
  void createRuntime() {
    if (_runtime != nullptr) return;
    auto config = ::hermes::vm::RuntimeConfig::Builder()
                      .withES6BlockScoping(true)
                      .withES6Proxy(true)
                      .withEnableGenerator(true)
                      .withEnableAsyncGenerators(true)
                      // Hermes only ships Intl backends for Apple and Android.
                      .withIntl(false)
                      .withMicrotaskQueue(true)
                      .build();
    _runtime = facebook::hermes::makeHermesRuntime(config);
    installHostFunctions();
    logMessage("runtime created");
  }

  /// Registers the native object `globalThis.__nitroHost` that JavaScript can call.
  void installHostFunctions() {
    jsi::Runtime& runtime = *_runtime;
    auto host = jsi::Object(runtime);
    host.setProperty(runtime, "add", jsi::Function::createFromHostFunction(
                                       runtime,
                                       jsi::PropNameID::forAscii(runtime, "add"),
                                       2,
                                       [this](jsi::Runtime& rt,
                                              const jsi::Value&,
                                              const jsi::Value* arguments,
                                              size_t count) -> jsi::Value {
                                         double left = count > 0 ? arguments[0].asNumber() : 0;
                                         double right = count > 1 ? arguments[1].asNumber() : 0;
                                         return jsi::Value(left + right);
                                       }));

    host.setProperty(runtime, "multiply", jsi::Function::createFromHostFunction(
                                              runtime,
                                              jsi::PropNameID::forAscii(runtime, "multiply"),
                                              2,
                                              [this](jsi::Runtime& rt,
                                                     const jsi::Value&,
                                                     const jsi::Value* arguments,
                                                     size_t count) -> jsi::Value {
                                                double left = count > 0 ? arguments[0].asNumber() : 0;
                                                double right = count > 1 ? arguments[1].asNumber() : 0;
                                                return jsi::Value(left * right);
                                              }));

    host.setProperty(runtime, "createNode", jsi::Function::createFromHostFunction(
                                                 runtime,
                                                 jsi::PropNameID::forAscii(runtime, "createNode"),
                                                 3,
                                                 [this](jsi::Runtime& rt,
                                                        const jsi::Value&,
                                                        const jsi::Value* arguments,
                                                        size_t count) -> jsi::Value {
                                                   return createNode(rt, arguments, count);
                                                 }));

    host.setProperty(runtime, "appendChild", jsi::Function::createFromHostFunction(
                                                  runtime,
                                                  jsi::PropNameID::forAscii(runtime, "appendChild"),
                                                  2,
                                                  [this](jsi::Runtime& rt,
                                                         const jsi::Value&,
                                                         const jsi::Value* arguments,
                                                         size_t count) -> jsi::Value {
                                                    appendChild(rt, arguments, count);
                                                    return jsi::Value::undefined();
                                                  }));

    host.setProperty(runtime, "setText", jsi::Function::createFromHostFunction(
                                              runtime,
                                              jsi::PropNameID::forAscii(runtime, "setText"),
                                              2,
                                              [this](jsi::Runtime& rt,
                                                     const jsi::Value&,
                                                     const jsi::Value* arguments,
                                                     size_t count) -> jsi::Value {
                                                setText(rt, arguments, count);
                                                return jsi::Value::undefined();
                                              }));

    host.setProperty(runtime, "log", jsi::Function::createFromHostFunction(
                                        runtime,
                                        jsi::PropNameID::forAscii(runtime, "log"),
                                        1,
                                        [this](jsi::Runtime& rt,
                                               const jsi::Value&,
                                               const jsi::Value* arguments,
                                               size_t count) -> jsi::Value {
                                          if (count > 0 && arguments[0].isString()) {
                                            logMessage("js: %s", arguments[0].asString(rt).utf8(rt).c_str());
                                          }
                                          return jsi::Value::undefined();
                                        }));

    runtime.global().setProperty(runtime, "__nitroHost", std::move(host));
    logMessage("host functions installed");
  }

  /// The view tree the JavaScript side built, serialized as JSON.
  std::string treeJson() const {
    std::string json = "{\"nodes\":[";
    bool first = true;
    for (const HostNode& node : _nodes) {
      if (!first) json += ",";
      first = false;
      json += "{\"id\":" + std::to_string(node.id);
      json += ",\"type\":\"" + escape(node.type) + "\"";
      json += ",\"text\":\"" + escape(node.text) + "\"";
      json += ",\"children\":[";
      for (size_t index = 0; index < node.children.size(); index++) {
        if (index > 0) json += ",";
        json += std::to_string(node.children[index]);
      }
      json += "]}";
    }
    json += "],\"root\":" + std::to_string(_rootId) + "}";
    return json;
  }

  /// The view tree the JavaScript side built, one `id|type|text` entry per line.
  ///
  /// ArkTS has strict typing rules that make reading JSON awkward, so the tree is
  /// handed over in a flat, line based format.
  std::string treeLines() const {
    std::string lines;
    for (const HostNode& node : _nodes) {
      lines += std::to_string(node.id);
      lines += "|";
      lines += node.type;
      lines += "|";
      lines += node.text;
      lines += "\n";
    }
    return lines;
  }

private:
  static std::string escape(const std::string& value) {
    std::string escaped;
    for (char character : value) {
      if (character == '"' || character == '\\') {
        escaped += '\\';
        escaped += character;
      } else if (character == '\n') {
        escaped += "\\n";
      } else {
        escaped += character;
      }
    }
    return escaped;
  }

  HostNode* find(int32_t id) {
    for (HostNode& node : _nodes) {
      if (node.id == id) return &node;
    }
    return nullptr;
  }

  jsi::Value createNode(jsi::Runtime& runtime, const jsi::Value* arguments, size_t count) {
    std::string type = count > 0 && arguments[0].isString()
                           ? arguments[0].asString(runtime).utf8(runtime)
                           : "View";
    std::string text = count > 1 && arguments[1].isString()
                           ? arguments[1].asString(runtime).utf8(runtime)
                           : "";
    int32_t parent = count > 2 && arguments[2].isNumber()
                         ? static_cast<int32_t>(arguments[2].asNumber())
                         : 0;
    HostNode node;
    node.id = _nextId++;
    node.type = type;
    node.text = text;
    _nodes.push_back(node);
    if (parent != 0) {
      HostNode* parentNode = find(parent);
      if (parentNode != nullptr) {
        parentNode->children.push_back(node.id);
      }
    } else if (_rootId == 0) {
      _rootId = node.id;
    }
    logMessage("createNode id=%d type=%s text=%s", node.id, type.c_str(), text.c_str());
    return jsi::Value(static_cast<double>(node.id));
  }

  void appendChild(jsi::Runtime& runtime, const jsi::Value* arguments, size_t count) {
    if (count < 2) return;
    int32_t parent = static_cast<int32_t>(arguments[0].asNumber());
    int32_t child = static_cast<int32_t>(arguments[1].asNumber());
    HostNode* parentNode = find(parent);
    if (parentNode == nullptr) return;
    parentNode->children.push_back(child);
  }

  void setText(jsi::Runtime& runtime, const jsi::Value* arguments, size_t count) {
    if (count < 2) return;
    int32_t id = static_cast<int32_t>(arguments[0].asNumber());
    std::string text = arguments[1].isString() ? arguments[1].asString(runtime).utf8(runtime) : "";
    HostNode* node = find(id);
    if (node == nullptr) return;
    node->text = text;
  }

  napi_env _env = nullptr;
  std::unique_ptr<facebook::hermes::HermesRuntime> _runtime;
  std::vector<HostNode> _nodes;
  int32_t _nextId = 1;
  int32_t _rootId = 0;
};

/// Runs JavaScript source in the runtime and returns the result as a string.
std::string evaluateSource(const std::string& source, const std::string& sourceURL) {
  Bridge& bridge = Bridge::shared();
  jsi::Runtime& runtime = *bridge.runtime();
  auto buffer = std::make_shared<StringBuffer>(source);
  jsi::Value result = runtime.evaluateJavaScript(buffer, sourceURL);
  return result.isString() ? result.asString(runtime).utf8(runtime) : std::string();
}

napi_value evaluate(napi_env env, napi_callback_info info) {
  size_t count = 2;
  napi_value argv[2] = {nullptr, nullptr};
  napi_get_cb_info(env, info, &count, argv, nullptr, nullptr);
  if (count < 1) {
    napi_throw_type_error(env, nullptr, "evaluate(source: string) needs a source string");
    return nullptr;
  }
  size_t length = 0;
  napi_get_value_string_utf8(env, argv[0], nullptr, 0, &length);
  std::string source(length, '\0');
  napi_get_value_string_utf8(env, argv[0], source.data(), length + 1, &length);
  source.resize(length);

  std::string sourceURL = "nitro-ui-harmony.js";
  if (count >= 2) {
    napi_get_value_string_utf8(env, argv[1], nullptr, 0, &length);
    std::string url(length, '\0');
    napi_get_value_string_utf8(env, argv[1], url.data(), length + 1, &length);
    url.resize(length);
    if (!url.empty()) sourceURL = url;
  }

  Bridge& bridge = Bridge::shared();
  if (bridge.runtime() == nullptr) {
    bridge.createRuntime();
  }
  try {
    std::string result = evaluateSource(source, sourceURL);
    napi_value value = nullptr;
    napi_create_string_utf8(env, result.c_str(), result.size(), &value);
    return value;
  } catch (const std::exception& exception) {
    napi_throw_error(env, nullptr, exception.what());
    return nullptr;
  } catch (...) {
    napi_throw_error(env, nullptr, "unknown error while evaluating JavaScript");
    return nullptr;
  }
}

/// Runs the Static Hermes unit that was compiled into this library.
napi_value evaluateStaticFramework(napi_env env, napi_callback_info info) {
  Bridge& bridge = Bridge::shared();
  if (bridge.runtime() == nullptr) {
    bridge.createRuntime();
  }
#ifdef NITRO_UI_STATIC_FRAMEWORK
  try {
    jsi::Runtime& runtime = *bridge.runtime();
    auto& hermesRuntime = *bridge.hermesRuntime();
    auto& hermes = static_cast<facebook::hermes::IHermes&>(hermesRuntime);
    jsi::Value result = hermes.evaluateSHUnit(&sh_export_nitro_framework);
    std::string text = result.isString() ? result.asString(runtime).utf8(runtime) : "";
    logMessage("static framework evaluated: %s", text.c_str());
    napi_value value = nullptr;
    napi_create_string_utf8(env, text.c_str(), text.size(), &value);
    return value;
  } catch (const std::exception& exception) {
    napi_throw_error(env, nullptr, exception.what());
    return nullptr;
  }
#else
  napi_throw_error(env, nullptr, "this build has no Static Hermes unit");
  return nullptr;
#endif
}

/// Returns the view tree the JavaScript side built, one entry per line.
napi_value getTree(napi_env env, napi_callback_info info) {
  Bridge& bridge = Bridge::shared();
  std::string lines = bridge.treeLines();
  logMessage("tree: %s", bridge.treeJson().c_str());
  napi_value value = nullptr;
  napi_create_string_utf8(env, lines.c_str(), lines.size(), &value);
  return value;
}

/// Returns the Hermes version this library was built from.
napi_value getVersion(napi_env env, napi_callback_info info) {
  const char* version = HERMES_RELEASE_VERSION;
  napi_value value = nullptr;
  napi_create_string_utf8(env, version, NAPI_AUTO_LENGTH, &value);
  return value;
}

/// Returns the version of the Node-API module itself, so the ArkTS side can assert it
/// loaded the library it expected.
napi_value getModuleVersion(napi_env env, napi_callback_info info) {
  const char* version = "0.3.0";
  napi_value value = nullptr;
  napi_create_string_utf8(env, version, NAPI_AUTO_LENGTH, &value);
  return value;
}

/// Returns whether this build contains a Static Hermes unit.
napi_value hasStaticFramework(napi_env env, napi_callback_info info) {
  napi_value value = nullptr;
#ifdef NITRO_UI_STATIC_FRAMEWORK
  napi_get_boolean(env, true, &value);
#else
  napi_get_boolean(env, false, &value);
#endif
  return value;
}

napi_value Init(napi_env env, napi_value exports) {
  Bridge::shared().setEnv(env);
  napi_property_descriptor descriptors[] = {
      {"evaluate", nullptr, evaluate, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"evaluateStaticFramework", nullptr, evaluateStaticFramework, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"hasStaticFramework", nullptr, hasStaticFramework, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"getTree", nullptr, getTree, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"getVersion", nullptr, getVersion, nullptr, nullptr, nullptr, napi_default, nullptr},
      {"getModuleVersion", nullptr, getModuleVersion, nullptr, nullptr, nullptr, napi_default, nullptr},
  };
  napi_define_properties(env, exports, sizeof(descriptors) / sizeof(descriptors[0]), descriptors);
  logMessage("module loaded");
  return exports;
}

} // namespace

static napi_module g_nitroHermesModule = {
    .nm_version = 1,
    .nm_flags = 0,
    .nm_filename = nullptr,
    .nm_register_func = Init,
    .nm_modname = "nitrohermes",
    .nm_priv = nullptr,
    .reserved = {nullptr},
};

extern "C" __attribute__((constructor)) void RegisterNitroHermesModule() {
  napi_module_register(&g_nitroHermesModule);
}

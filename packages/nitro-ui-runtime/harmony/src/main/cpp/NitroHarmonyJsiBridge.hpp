// JSI bridge between Nitrogen's HarmonyOS specifications and the standalone
// Nitro (JSI) runtime. Nitrogen's harmony target currently generates Node-API
// bindings only, so the shared harmony types (Callback, Promise, ArrayBuffer,
// AnyJSON, NullType) and the HybridObject specs are converted to JSI here.

// TODO: Remove this adapter once Nitrogen emits JSI bindings for harmony
// (https://github.com/Zcating/nitro/issues/2).

#pragma once

#include <NitroModules/ArrayBuffer.hpp>
#include <NitroModules/Callback.hpp>
#include <NitroModules/CommonGlobals.hpp>
#include <NitroModules/Dispatcher.hpp>
#include <NitroModules/HybridClass.hpp>
#include <NitroModules/HybridClassRegistry.hpp>
#include <NitroModules/HybridObject.hpp>
#include <NitroModules/JSIConverter.hpp>
#include <NitroModules/NitroDefines.hpp>
#include <NitroModules/NitroLogger.hpp>
#include <NitroModules/Promise.hpp>
#include <NitroModules/PropNameIDCache.hpp>

#include <jsi/jsi.h>

#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#include "NitroHarmonyTypes.hpp"

namespace margelo::nitro {

using namespace facebook;

namespace harmony_jsi {

inline std::exception_ptr errorFromValue(jsi::Runtime& runtime, const jsi::Value& value) {
  try {
    if (value.isObject()) {
      jsi::Object object = value.getObject(runtime);
      if (object.hasProperty(runtime, PropNameIDCache::get(runtime, "message"))) {
        jsi::Value message = object.getProperty(runtime, PropNameIDCache::get(runtime, "message"));
        if (message.isString()) {
          return std::make_exception_ptr(std::runtime_error(message.asString(runtime).utf8(runtime)));
        }
      }
    }
    return std::make_exception_ptr(std::runtime_error(value.toString(runtime).utf8(runtime)));
  } catch (...) {
    return std::make_exception_ptr(std::runtime_error("Unknown JavaScript rejection."));
  }
}

template <typename T>
inline jsi::Value resolvedValue(jsi::Runtime& runtime, T&& value) {
  try {
    jsi::Value converted = JSIConverter<std::remove_cvref_t<T>>::toJSI(runtime, std::forward<T>(value));
    return CommonGlobals::Promise::resolved(runtime, std::move(converted));
  } catch (...) {
    jsi::Value error = JSIConverter<std::exception_ptr>::toJSI(runtime, std::current_exception());
    return CommonGlobals::Promise::rejected(runtime, std::move(error));
  }
}

} // namespace harmony_jsi

// harmony::ArrayBuffer <> JS ArrayBuffer
template <>
struct JSIConverter<::margelo::nitro::harmony::ArrayBuffer> final {
  using T = ::margelo::nitro::harmony::ArrayBuffer;

  static T fromJSI(jsi::Runtime& runtime, const jsi::Value& arg) {
    ::margelo::nitro::ArrayBuffer buffer = JSIConverter<::margelo::nitro::ArrayBuffer>::fromJSI(runtime, arg);
    return T::copy(buffer.data(), buffer.size());
  }

  static jsi::Value toJSI(jsi::Runtime& runtime, const T& value) {
    ::margelo::nitro::ArrayBuffer buffer = ::margelo::nitro::ArrayBuffer::copy(value.data(), value.size());
    return JSIConverter<::margelo::nitro::ArrayBuffer>::toJSI(runtime, buffer);
  }

  static bool canConvert(jsi::Runtime& runtime, const jsi::Value& value) {
    return JSIConverter<::margelo::nitro::ArrayBuffer>::canConvert(runtime, value);
  }
};

// harmony::AnyJSON <> unknown JSON value
template <>
struct JSIConverter<::margelo::nitro::harmony::AnyJSON> final {
  using T = ::margelo::nitro::harmony::AnyJSON;

  static T fromJSI(jsi::Runtime& runtime, const jsi::Value& arg) {
    ::margelo::nitro::AnyJSON json = JSIConverter<::margelo::nitro::AnyJSON>::fromJSI(runtime, arg);
    return T{json.stringRepresentation};
  }

  static jsi::Value toJSI(jsi::Runtime& runtime, const T& value) {
    ::margelo::nitro::AnyJSON json{value.stringRepresentation};
    return JSIConverter<::margelo::nitro::AnyJSON>::toJSI(runtime, json);
  }

  static bool canConvert(jsi::Runtime& runtime, const jsi::Value& value) {
    return JSIConverter<::margelo::nitro::AnyJSON>::canConvert(runtime, value);
  }
};

// harmony::NullType <> null
template <>
struct JSIConverter<::margelo::nitro::harmony::NullType> final {
  using T = ::margelo::nitro::harmony::NullType;

  static T fromJSI(jsi::Runtime&, const jsi::Value& arg) {
    if (!arg.isNull()) throw std::runtime_error("Expected null.");
    return T::null;
  }

  static jsi::Value toJSI(jsi::Runtime&, T) {
    return jsi::Value::null();
  }

  static bool canConvert(jsi::Runtime&, const jsi::Value& value) {
    return value.isNull();
  }
};

// harmony::Callback<R(Args...)> <> JS function
// The harmony Callback stores a std::function; the escaped Nitro Callback keeps
// the borrowed JS function and its runtime dispatcher alive.
template <typename R, typename... Args>
struct JSIConverter<::margelo::nitro::harmony::Callback<R(Args...)>> final {
  using T = ::margelo::nitro::harmony::Callback<R(Args...)>;
  using NitroCallback = ::margelo::nitro::Callback<R(Args...)>;

  static T fromJSI(jsi::Runtime& runtime, const jsi::Value& arg) {
    NitroCallback callback = JSIConverter<NitroCallback>::fromJSI(runtime, arg);
    return T::make([callback = std::move(callback)](Args... args) -> R {
      return callback.callSync(std::forward<Args>(args)...);
    });
  }

  static jsi::Value toJSI(jsi::Runtime& runtime, const T& arg) {
    NitroCallback callback = NitroCallback::make([arg](Args... args) -> R {
      return arg.callSync(std::forward<Args>(args)...);
    });
    return JSIConverter<NitroCallback>::toJSI(runtime, std::move(callback));
  }

  static bool canConvert(jsi::Runtime& runtime, const jsi::Value& value) {
    if (!value.isObject()) return false;
    jsi::Object object = value.getObject(runtime);
    return object.isFunction(runtime);
  }
};

// harmony::Promise<T> <> JS Promise<T>
template <typename TResult>
struct JSIConverter<::margelo::nitro::harmony::Promise<TResult>> final {
  using T = ::margelo::nitro::harmony::Promise<TResult>;

  static T fromJSI(jsi::Runtime& runtime, const jsi::Value& arg) {
    if (!arg.isObject()) throw std::runtime_error("Expected a Promise.");
    jsi::Object object = arg.asObject(runtime);
    jsi::Value thenValue = object.getProperty(runtime, "then");
    if (!thenValue.isObject()) throw std::runtime_error("Expected a Promise.");
    jsi::Function thenFn = thenValue.asObject(runtime).asFunction(runtime);
    T promise = T::pending();
    auto onResolved = jsi::Function::createFromHostFunction(
        runtime, jsi::PropNameID::forAscii(runtime, "then"), 1,
        [promise](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
          try {
            if (count > 0) {
              promise.resolve(JSIConverter<TResult>::fromJSI(rt, args[0]));
            } else {
              promise.resolve(TResult{});
            }
          } catch (...) {
            try {
              promise.reject(std::current_exception());
            } catch (...) {
            }
          }
          return jsi::Value::undefined();
        });
    auto onRejected = jsi::Function::createFromHostFunction(
        runtime, jsi::PropNameID::forAscii(runtime, "catch"), 1,
        [promise](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
          try {
            if (count > 0) {
              promise.reject(harmony_jsi::errorFromValue(rt, args[0]));
            } else {
              promise.reject(std::make_exception_ptr(std::runtime_error("Promise rejected.")));
            }
          } catch (...) {
          }
          return jsi::Value::undefined();
        });
    thenFn.callWithThis(runtime, object, onResolved, onRejected);
    return promise;
  }

  static jsi::Value toJSI(jsi::Runtime& runtime, const T& promise) {
    if (const TResult* result = promise.getResultOrNull()) {
      try {
        return harmony_jsi::resolvedValue(runtime, *result);
      } catch (...) {
        jsi::Value error = JSIConverter<std::exception_ptr>::toJSI(runtime, std::current_exception());
        return CommonGlobals::Promise::rejected(runtime, std::move(error));
      }
    }
    if (const std::exception_ptr* error = promise.getErrorOrNull()) {
      jsi::Value jsError = JSIConverter<std::exception_ptr>::toJSI(runtime, *error);
      return CommonGlobals::Promise::rejected(runtime, std::move(jsError));
    }
    using NitroPromise = ::margelo::nitro::Promise<TResult>;
    NitroPromise pending = NitroPromise::pending();
    promise.addOnResolvedListener([pending](const TResult& value) {
      try {
        pending.resolve(TResult(value));
      } catch (...) {
        pending.reject(std::current_exception());
      }
    });
    promise.addOnRejectedListener([pending](const std::exception_ptr& error) {
      pending.reject(std::exception_ptr(error));
    });
    return JSIConverter<NitroPromise>::toJSI(runtime, pending);
  }

  static bool canConvert(jsi::Runtime& runtime, const jsi::Value& value) {
    if (!value.isObject()) return false;
    return CommonGlobals::Promise::isInstanceOf(runtime, value.getObject(runtime));
  }
};

template <>
struct JSIConverter<::margelo::nitro::harmony::Promise<void>> final {
  using T = ::margelo::nitro::harmony::Promise<void>;

  static T fromJSI(jsi::Runtime& runtime, const jsi::Value& arg) {
    if (!arg.isObject()) throw std::runtime_error("Expected a Promise.");
    jsi::Object object = arg.asObject(runtime);
    jsi::Value thenValue = object.getProperty(runtime, "then");
    if (!thenValue.isObject()) throw std::runtime_error("Expected a Promise.");
    jsi::Function thenFn = thenValue.asObject(runtime).asFunction(runtime);
    T promise = T::pending();
    auto onResolved = jsi::Function::createFromHostFunction(
        runtime, jsi::PropNameID::forAscii(runtime, "then"), 0,
        [promise](jsi::Runtime&, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
          try {
            promise.resolve();
          } catch (...) {
          }
          return jsi::Value::undefined();
        });
    auto onRejected = jsi::Function::createFromHostFunction(
        runtime, jsi::PropNameID::forAscii(runtime, "catch"), 1,
        [promise](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
          try {
            if (count > 0) {
              promise.reject(harmony_jsi::errorFromValue(rt, args[0]));
            } else {
              promise.reject(std::make_exception_ptr(std::runtime_error("Promise rejected.")));
            }
          } catch (...) {
          }
          return jsi::Value::undefined();
        });
    thenFn.callWithThis(runtime, object, onResolved, onRejected);
    return promise;
  }

  static jsi::Value toJSI(jsi::Runtime& runtime, const T& promise) {
    if (const std::exception_ptr* error = promise.getErrorOrNull()) {
      jsi::Value jsError = JSIConverter<std::exception_ptr>::toJSI(runtime, *error);
      return CommonGlobals::Promise::rejected(runtime, std::move(jsError));
    }
    if (!promise.isPending()) {
      return CommonGlobals::Promise::resolved(runtime);
    }
    using NitroPromise = ::margelo::nitro::Promise<void>;
    NitroPromise pending = NitroPromise::pending();
    promise.addOnResolvedListener([pending]() { pending.resolve(); });
    promise.addOnRejectedListener([pending](const std::exception_ptr& error) {
      pending.reject(std::exception_ptr(error));
    });
    return JSIConverter<NitroPromise>::toJSI(runtime, pending);
  }

  static bool canConvert(jsi::Runtime& runtime, const jsi::Value& value) {
    if (!value.isObject()) return false;
    return CommonGlobals::Promise::isInstanceOf(runtime, value.getObject(runtime));
  }
};

// std::shared_ptr<harmony Spec> <> JS HybridObject.
// Generated specs derive harmony::HybridObject but not jsi::NativeState.
// The concrete implementations additionally derive nitro::HybridObject (which
// is a jsi::NativeState), so the spec pointer is recovered via a cross-cast.
template <typename TDependency>
  requires(std::is_base_of_v<::margelo::nitro::harmony::HybridObject, TDependency> &&
           !std::is_base_of_v<jsi::NativeState, TDependency>)
struct JSIConverter<std::shared_ptr<TDependency>> final {
  using T = std::shared_ptr<TDependency>;

  static T fromJSI(jsi::Runtime& runtime, const jsi::Value& arg) {
    if (!arg.isObject()) {
      throw jsi::JSError(runtime, "Expected a Nitro HybridObject.");
    }
    jsi::Object object = arg.asObject(runtime);
    if (!object.hasNativeState(runtime)) {
      throw jsi::JSError(runtime, "Expected a Nitro HybridObject (missing NativeState).");
    }
    std::shared_ptr<jsi::NativeState> nativeState = object.getNativeState(runtime);
    if (nativeState == nullptr) {
      throw jsi::JSError(runtime, "The Nitro HybridObject is null.");
    }
    std::shared_ptr<::margelo::nitro::HybridObject> hybrid =
        std::dynamic_pointer_cast<::margelo::nitro::HybridObject>(nativeState);
    if (hybrid == nullptr) {
      throw jsi::JSError(runtime, "The Nitro HybridObject is not a native HybridObject.");
    }
    std::shared_ptr<TDependency> result = std::dynamic_pointer_cast<TDependency>(hybrid);
    if (result == nullptr) {
      throw jsi::JSError(runtime, "The Nitro HybridObject has an unexpected type.");
    }
    return result;
  }

  static jsi::Value toJSI(jsi::Runtime& runtime, const T& arg) {
    if (arg == nullptr) {
      throw jsi::JSError(runtime, "Cannot convert a null HybridObject to JavaScript.");
    }
    std::shared_ptr<::margelo::nitro::HybridObject> hybrid =
        std::dynamic_pointer_cast<::margelo::nitro::HybridObject>(arg);
    if (hybrid == nullptr) {
      throw jsi::JSError(runtime, "The HybridObject is not a JSI HybridObject.");
    }
    return hybrid->toObject(runtime);
  }

  static bool canConvert(jsi::Runtime& runtime, const jsi::Value& value) {
    if (!value.isObject()) return false;
    jsi::Object object = value.getObject(runtime);
    if (!object.hasNativeState(runtime)) return false;
    std::shared_ptr<jsi::NativeState> nativeState = object.getNativeState(runtime);
    if (nativeState == nullptr) return false;
    std::shared_ptr<::margelo::nitro::HybridObject> hybrid =
        std::dynamic_pointer_cast<::margelo::nitro::HybridObject>(nativeState);
    if (hybrid == nullptr) return false;
    return std::dynamic_pointer_cast<TDependency>(hybrid) != nullptr;
  }
};

} // namespace margelo::nitro

// Declares the Nitro HybridClass descriptor of an implementation class. The
// generated metadata file defines `Class::get()` and registers the class.
#define NITRO_HARMONY_CLASS_MEMBERS(ImplName, JsName, BaseType)                                                                \
  /* Disambiguate the JSI base from Nitrogen's plain Harmony base. */                                                          \
  using HybridObject = ::margelo::nitro::HybridObject;                                                                         \
  struct Class final {                                                                                                         \
    using Base = BaseType;                                                                                                     \
    static constexpr const char* name = JsName;                                                                                \
    static const std::shared_ptr<const ::margelo::nitro::HybridClass>& get();                                                  \
  };                                                                                                                           \
  const std::shared_ptr<const ::margelo::nitro::HybridClass>& getHybridClass() override { return Class::get(); }

// Declares the descriptor of a static-only HybridClass (no C++ instances).
#define NITRO_HARMONY_STATIC_CLASS_MEMBERS(JsName)                                                                             \
  struct Class final {                                                                                                         \
    using Base = void;                                                                                                         \
    static constexpr const char* name = JsName;                                                                                \
    static const std::shared_ptr<const ::margelo::nitro::HybridClass>& get();                                                  \
  };

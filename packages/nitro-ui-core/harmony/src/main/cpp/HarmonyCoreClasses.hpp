#pragma once

#include "HybridAnimationFrameSchedulerSpec.hpp"
#include "HybridLinkingSpec.hpp"
#include "HybridLoggerSpec.hpp"
#include "HybridNativeURLSearchParamsSpec.hpp"
#include "HybridNativeURLSpec.hpp"
#include "HybridPerformanceSpec.hpp"
#include "HybridPlatformSpec.hpp"
#include "HybridTimersSpec.hpp"
#include "NitroHarmonyJsiBridge.hpp"
#include "NitroUICoreTypes.hpp"

#include <ada.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace margelo::nitro::core::harmony {

using namespace ::margelo::nitro::harmony;
using ::margelo::nitro::harmony::Callback;
using ::margelo::nitro::harmony::Promise;
using ::margelo::nitro::harmony::ArrayBuffer;
using ::margelo::nitro::harmony::AnyJSON;
using ::margelo::nitro::harmony::NullType;

class HybridLogger final {
public:
  NITRO_HARMONY_STATIC_CLASS_MEMBERS("core.Logger")

  static void debug(const std::string& message);
  static void info(const std::string& message);
  static void warn(const std::string& message);
  static void error(const std::string& message);
};

class HybridPlatform final {
public:
  NITRO_HARMONY_STATIC_CLASS_MEMBERS("core.Platform")

  static PlatformOS getOS();
};

class HybridLinking final {
public:
  NITRO_HARMONY_STATIC_CLASS_MEMBERS("core.Linking")

  static Promise<void> openURL(const std::string& url);
};

class HybridPerformance final : public virtual HybridPerformanceSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridPerformance, "core.Performance", void)

  HybridPerformance();
  static std::shared_ptr<HybridPerformance> constructor();

  double getTimeOrigin() override;
  double now() override;

private:
  double _timeOrigin = 0;
  double _monotonicStart = 0;
};

class HybridTimers final : public virtual HybridTimersSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridTimers, "core.Timers", void)

  HybridTimers() = default;
  static std::shared_ptr<HybridTimers> constructor();

  double setTimeout(const Callback<void()>& callback, double ms) override;
  void clearTimeout(double id) override;
  double setInterval(const Callback<void()>& callback, double ms) override;
  void clearInterval(double id) override;
};

class HybridAnimationFrameScheduler final : public virtual HybridAnimationFrameSchedulerSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridAnimationFrameScheduler, "core.AnimationFrameScheduler", void)

  HybridAnimationFrameScheduler();
  ~HybridAnimationFrameScheduler() override;
  static std::shared_ptr<HybridAnimationFrameScheduler> constructor();

  double requestAnimationFrame(const Callback<void(double timestamp)>& callback) override;
  void cancelAnimationFrame(double id) override;

private:
  struct FrameState {
    std::mutex mutex;
    std::unordered_map<uint64_t, Callback<void(double timestamp)>> callbacks;
  };
  std::shared_ptr<FrameState> _state;
};

class HybridNativeURL final : public virtual HybridNativeURLSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridNativeURL, "core.NativeURL", void)

  explicit HybridNativeURL(ada::url_aggregator url);

  static std::optional<std::shared_ptr<HybridNativeURLSpec>> parse(const std::string& input, const std::optional<std::string>& base);
  static bool canParse(const std::string& input, const std::optional<std::string>& base);

  std::string getOrigin() override;
  std::string getHref() override;
  std::string getProtocol() override;
  void setProtocol(const std::string& protocol) override;
  std::string getUsername() override;
  void setUsername(const std::string& username) override;
  std::string getPassword() override;
  void setPassword(const std::string& password) override;
  std::string getHost() override;
  void setHost(const std::string& host) override;
  std::string getHostname() override;
  void setHostname(const std::string& hostname) override;
  std::string getPort() override;
  void setPort(const std::string& port) override;
  std::string getPathname() override;
  void setPathname(const std::string& pathname) override;
  std::string getSearch() override;
  void setSearch(const std::string& search) override;
  std::string getHash() override;
  void setHash(const std::string& hash) override;
  bool setHref(const std::string& value) override;

private:
  ada::url_aggregator _url;
};

class HybridNativeURLSearchParams final : public virtual HybridNativeURLSearchParamsSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridNativeURLSearchParams, "core.NativeURLSearchParams", void)

  explicit HybridNativeURLSearchParams(const std::string& query);
  static std::shared_ptr<HybridNativeURLSearchParams> constructor(const std::string& query);

  double getSize() override;
  void reset(const std::string& query) override;
  void append(const std::string& name, const std::string& value) override;
  void remove(const std::string& name, const std::optional<std::string>& value) override;
  std::optional<std::string> get(const std::string& name) override;
  std::vector<std::string> getAll(const std::string& name) override;
  bool has(const std::string& name, const std::optional<std::string>& value) override;
  void set(const std::string& name, const std::string& value) override;
  void sort() override;
  std::string serialize() override;
  std::tuple<std::string, std::string> entry(double index) override;

private:
  ada::url_search_params _params;
};

} // namespace margelo::nitro::core::harmony

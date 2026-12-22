#include "HarmonyCoreClasses.hpp"

#include "HarmonyPlatform.hpp"

#include <hilog/log.h>
#include <NitroModules/GlobalErrorHandler.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace margelo::nitro::core::harmony {

using namespace ::margelo::nitro::harmony_runtime;

namespace {

void reportAsyncError(::margelo::nitro::ErrorSource source) noexcept {
  ::margelo::nitro::GlobalErrorHandler::reportError(source, std::current_exception());
}

double normalizeTimeoutDelay(double ms) {
  if (!(ms > 0) || ms > 2147483647.0) {
    return 0;
  }
  return ms;
}

bool timerIdFromDouble(double id, uint64_t& out) {
  if (!std::isfinite(id) || id <= 0) {
    return false;
  }
  out = static_cast<uint64_t>(id);
  return true;
}

} // namespace

// HybridLogger

void HybridLogger::debug(const std::string& message) {
  logMessage(LOG_DEBUG, "NitroUI/Core", "%s", message.c_str());
}

void HybridLogger::info(const std::string& message) {
  logMessage(LOG_INFO, "NitroUI/Core", "%s", message.c_str());
}

void HybridLogger::warn(const std::string& message) {
  logMessage(LOG_WARN, "NitroUI/Core", "%s", message.c_str());
}

void HybridLogger::error(const std::string& message) {
  logMessage(LOG_ERROR, "NitroUI/Core", "%s", message.c_str());
}

// HybridPlatform

PlatformOS HybridPlatform::getOS() {
  return PlatformOS::HARMONY;
}

// HybridLinking

Promise<void> HybridLinking::openURL(const std::string& url) {
  if (!hostHasOpenURLCallback()) {
    logMessage(LOG_WARN, "NitroUI/Core", "openURL: the ArkTS host did not provide an openURL callback");
    return Promise<void>::rejected(
        std::make_exception_ptr(std::runtime_error("No app could open " + url + ".")));
  }
  auto promise = Promise<void>::pending();
  hostOpenURL(url, [promise, url](bool success, const std::string& error) {
    try {
      if (success) {
        promise.resolve();
        return;
      }
      if (!error.empty()) {
        logMessage(LOG_WARN, "NitroUI/Core", "openURL: host failed to open %s: %s", url.c_str(), error.c_str());
      }
      promise.reject(std::make_exception_ptr(std::runtime_error("No app could open " + url + ".")));
    } catch (...) {
    }
  });
  return promise;
}

// HybridPerformance

HybridPerformance::HybridPerformance() {
  _monotonicStart = monotonicTimeMilliseconds();
  const double epochNow = std::chrono::duration<double, std::milli>(
                              std::chrono::system_clock::now().time_since_epoch())
                              .count();
  _timeOrigin = epochNow - _monotonicStart;
}

std::shared_ptr<HybridPerformance> HybridPerformance::constructor() {
  return std::make_shared<HybridPerformance>();
}

double HybridPerformance::getTimeOrigin() {
  return _timeOrigin;
}

double HybridPerformance::now() {
  return monotonicTimeMilliseconds() - _monotonicStart;
}

// HybridTimers

std::shared_ptr<HybridTimers> HybridTimers::constructor() {
  return std::make_shared<HybridTimers>();
}

double HybridTimers::setTimeout(const Callback<void()>& callback, double ms) {
  const double delay = normalizeTimeoutDelay(ms);
  const uint64_t id = scheduleTimer(delay, 0, [callback]() {
    try {
      callback.callSync();
    } catch (...) {
      reportAsyncError(::margelo::nitro::ErrorSource::Timer);
    }
  });
  return static_cast<double>(id);
}

void HybridTimers::clearTimeout(double id) {
  uint64_t timerId = 0;
  if (!timerIdFromDouble(id, timerId)) {
    return;
  }
  cancelTimer(timerId);
}

double HybridTimers::setInterval(const Callback<void()>& callback, double ms) {
  const double delay = std::max(1.0, normalizeTimeoutDelay(ms));
  const uint64_t id = scheduleTimer(delay, delay, [callback]() {
    try {
      callback.callSync();
    } catch (...) {
      reportAsyncError(::margelo::nitro::ErrorSource::Timer);
    }
  });
  return static_cast<double>(id);
}

void HybridTimers::clearInterval(double id) {
  uint64_t timerId = 0;
  if (!timerIdFromDouble(id, timerId)) {
    return;
  }
  cancelTimer(timerId);
}

// HybridAnimationFrameScheduler

HybridAnimationFrameScheduler::HybridAnimationFrameScheduler() : _state(std::make_shared<FrameState>()) {}

HybridAnimationFrameScheduler::~HybridAnimationFrameScheduler() {
  std::unordered_map<uint64_t, Callback<void(double timestamp)>> pending;
  {
    std::lock_guard<std::mutex> lock(_state->mutex);
    pending.swap(_state->callbacks);
  }
  for (const auto& entry : pending) {
    cancelFrame(entry.first);
  }
}

std::shared_ptr<HybridAnimationFrameScheduler> HybridAnimationFrameScheduler::constructor() {
  return std::make_shared<HybridAnimationFrameScheduler>();
}

double HybridAnimationFrameScheduler::requestAnimationFrame(const Callback<void(double timestamp)>& callback) {
  auto state = _state;
  auto idSlot = std::make_shared<uint64_t>(0);
  const uint64_t id = requestFrame([state, idSlot](double timestamp) {
    Callback<void(double timestamp)> target;
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      auto it = state->callbacks.find(*idSlot);
      if (it == state->callbacks.end()) {
        return;
      }
      target = std::move(it->second);
      state->callbacks.erase(it);
    }
    try {
      target.callSync(timestamp);
    } catch (...) {
      reportAsyncError(::margelo::nitro::ErrorSource::AnimationFrame);
    }
  });
  *idSlot = id;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    state->callbacks.emplace(id, callback);
  }
  return static_cast<double>(id);
}

void HybridAnimationFrameScheduler::cancelAnimationFrame(double id) {
  uint64_t frameId = 0;
  if (!timerIdFromDouble(id, frameId)) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(_state->mutex);
    _state->callbacks.erase(frameId);
  }
  cancelFrame(frameId);
}

// HybridNativeURL

HybridNativeURL::HybridNativeURL(ada::url_aggregator url) : _url(std::move(url)) {}

std::optional<std::shared_ptr<HybridNativeURLSpec>> HybridNativeURL::parse(const std::string& input, const std::optional<std::string>& base) {
  ada::result<ada::url_aggregator> parsedBase;
  if (base.has_value()) {
    parsedBase = ada::parse(*base);
    if (!parsedBase) {
      return std::nullopt;
    }
  }
  auto url = ada::parse(input, base.has_value() ? &*parsedBase : nullptr);
  if (!url) {
    return std::nullopt;
  }
  return std::make_shared<HybridNativeURL>(std::move(*url));
}

bool HybridNativeURL::canParse(const std::string& input, const std::optional<std::string>& base) {
  if (!base.has_value()) {
    return ada::can_parse(input);
  }
  std::string_view baseView(*base);
  return ada::can_parse(input, &baseView);
}

std::string HybridNativeURL::getOrigin() {
  return std::string(_url.get_origin());
}

std::string HybridNativeURL::getHref() {
  return std::string(_url.get_href());
}

std::string HybridNativeURL::getProtocol() {
  return std::string(_url.get_protocol());
}

void HybridNativeURL::setProtocol(const std::string& protocol) {
  _url.set_protocol(protocol);
}

std::string HybridNativeURL::getUsername() {
  return std::string(_url.get_username());
}

void HybridNativeURL::setUsername(const std::string& username) {
  _url.set_username(username);
}

std::string HybridNativeURL::getPassword() {
  return std::string(_url.get_password());
}

void HybridNativeURL::setPassword(const std::string& password) {
  _url.set_password(password);
}

std::string HybridNativeURL::getHost() {
  return std::string(_url.get_host());
}

void HybridNativeURL::setHost(const std::string& host) {
  _url.set_host(host);
}

std::string HybridNativeURL::getHostname() {
  return std::string(_url.get_hostname());
}

void HybridNativeURL::setHostname(const std::string& hostname) {
  _url.set_hostname(hostname);
}

std::string HybridNativeURL::getPort() {
  return std::string(_url.get_port());
}

void HybridNativeURL::setPort(const std::string& port) {
  _url.set_port(port);
}

std::string HybridNativeURL::getPathname() {
  return std::string(_url.get_pathname());
}

void HybridNativeURL::setPathname(const std::string& pathname) {
  _url.set_pathname(pathname);
}

std::string HybridNativeURL::getSearch() {
  return std::string(_url.get_search());
}

void HybridNativeURL::setSearch(const std::string& search) {
  _url.set_search(search);
}

std::string HybridNativeURL::getHash() {
  return std::string(_url.get_hash());
}

void HybridNativeURL::setHash(const std::string& hash) {
  _url.set_hash(hash);
}

bool HybridNativeURL::setHref(const std::string& value) {
  return _url.set_href(value);
}

// HybridNativeURLSearchParams

HybridNativeURLSearchParams::HybridNativeURLSearchParams(const std::string& query) {
  reset(query);
}

std::shared_ptr<HybridNativeURLSearchParams> HybridNativeURLSearchParams::constructor(const std::string& query) {
  return std::make_shared<HybridNativeURLSearchParams>(query);
}

double HybridNativeURLSearchParams::getSize() {
  return static_cast<double>(_params.size());
}

void HybridNativeURLSearchParams::reset(const std::string& query) {
  _params = ada::url_search_params(query);
}

void HybridNativeURLSearchParams::append(const std::string& name, const std::string& value) {
  _params.append(name, value);
}

void HybridNativeURLSearchParams::remove(const std::string& name, const std::optional<std::string>& value) {
  if (value) {
    _params.remove(name, *value);
  } else {
    _params.remove(name);
  }
}

std::optional<std::string> HybridNativeURLSearchParams::get(const std::string& name) {
  auto value = _params.get(name);
  if (!value) {
    return std::nullopt;
  }
  return std::string(*value);
}

std::vector<std::string> HybridNativeURLSearchParams::getAll(const std::string& name) {
  return _params.get_all(name);
}

bool HybridNativeURLSearchParams::has(const std::string& name, const std::optional<std::string>& value) {
  if (value) {
    return _params.has(name, *value);
  }
  return _params.has(name);
}

void HybridNativeURLSearchParams::set(const std::string& name, const std::string& value) {
  _params.set(name, value);
}

void HybridNativeURLSearchParams::sort() {
  _params.sort();
}

std::string HybridNativeURLSearchParams::serialize() {
  return _params.to_string();
}

std::tuple<std::string, std::string> HybridNativeURLSearchParams::entry(double index) {
  if (!(index >= 0 && index < static_cast<double>(_params.size()))) {
    throw std::out_of_range("Invalid URLSearchParams index");
  }
  return _params[static_cast<size_t>(index)];
}

} // namespace margelo::nitro::core::harmony

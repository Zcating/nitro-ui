#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace margelo::nitro::networking::harmony::http {

// In-memory, process-wide cookie jar used by fetch and FormData downloads.
class CookieJar {
public:
  // Stores one Set-Cookie field received for the given request URL parts.
  void storeFromSetCookie(const std::string& requestHost, bool requestTls, const std::string& requestPath,
                          const std::string& setCookie);
  // Returns the Cookie header value for a request, or an empty string.
  std::string cookieHeader(const std::string& requestHost, bool requestTls, const std::string& requestPath) const;
  // Removes every stored cookie.
  void clear();

private:
  enum class SameSite { Unspecified, Strict, Lax, None };

  struct StoredCookie {
    std::string name;
    std::string value;
    std::string domain;
    bool hostOnly = true;
    std::string path;
    bool secure = false;
    bool httpOnly = false;
    SameSite sameSite = SameSite::Unspecified;
    bool hasExpiry = false;
    std::chrono::system_clock::time_point expires{};
    uint64_t sequence = 0;
  };

  mutable std::mutex _mutex;
  mutable std::vector<StoredCookie> _cookies;
  uint64_t _nextSequence = 0;
};

CookieJar& cookieJar();

} // namespace margelo::nitro::networking::harmony::http

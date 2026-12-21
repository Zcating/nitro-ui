# NitroUINetworking for HarmonyOS

HarmonyOS (OpenHarmony) implementation of `nitro-networking`. The module links into
`libnitroui.so` with mbedTLS 3.6.5 and libwebsockets 4.x from `third-party/`, a
decoder-only subset of google/brotli v1.1.0 (MIT) under `third-party/brotli/`, the
Public Suffix List rules under `third-party/psl/` (MPL-2.0), zlib from the OpenHarmony
NDK sysroot, and the Nitrogen-generated JSI specs under `nitrogen/generated/harmony/`.

## Sources

- `src/main/cpp/HarmonyHttp.{hpp,cpp}` contains the HTTP/1.1 client used by
  `Networking.fetch`: URL parsing and redirect resolution, nonblocking POSIX sockets,
  mbedTLS with the bundled `cacert.pem` CA chain (plus append-only runtime CAs) and
  hostname verification, streaming gzip/deflate/brotli decoding, chunked/Content-Length/
  until-close body framing, a bounded keep-alive connection pool, request deadlines,
  interruptible DNS resolution, proxy routing (HTTP, HTTPS-to-proxy with nested TLS
  tunnels, SOCKS5), and cancellation polling. It also exposes
  `http::get(url, cancelled, timeout)`, which returns the status and decoded body without
  throwing on non-2xx responses; the HarmonyOS dev session uses it to download dev
  bundles while sharing the same cookie jar, proxy and connection pool.
- `src/main/cpp/HttpDecoding.{hpp,cpp}` implements streaming gzip (including concatenated
  multi-member streams), deflate (zlib-wrapped or raw) and brotli decoding with chained
  `Content-Encoding` support.
- `src/main/cpp/HttpCookies.{hpp,cpp}` implements the process-wide cookie jar, persisted
  to `filesDirectory()/nitro-networking/cookies.txt`, with Public Suffix List checks.
- `src/main/cpp/HttpProxy.{hpp,cpp}` parses proxy environment variables, HTTP/HTTPS/SOCKS5
  proxy URLs, CIDR/domain/port `NO_PROXY` rules and `Proxy-Authorization` values without
  echoing credentials in errors.
- `src/main/cpp/FetchState.{hpp,cpp}` implements the response body state machine
  (`arrayBuffer`, `json`, `text`, `readBodyChunk`, `cancelBody`) and the fetch worker
  (multipart encoding, remote `FormData` file downloads, redirect method/header rules,
  cookie replay, and response metadata).
- `src/main/cpp/HybridNetworking.cpp`, `HybridResponse.cpp` and
  `HybridFetchCancellation.cpp` implement the specs. `fetch` copies `ArrayBuffer` and
  `FormData` inputs on the JS thread, starts a detached worker thread, and resolves the
  Nitro promise from the worker.
- `HybridWebSocket.{hpp,cpp}`, `WebSocketState.{hpp,cpp}` and
  `WebSocketRuntime.{hpp,cpp}` are the Android C++ WebSocket implementation adapted to
  `margelo::nitro::networking::harmony`, sharing `third-party/nitro-fetch`'s
  `WebSocketConnection.cpp` and `LwsContext.cpp` (patched for `__OHOS__`). The runtime
  installs `WebSocketRuntime` at startup and closes tracked sockets in `stopRuntime()`.
  Active fetch states are tracked and cancelled by `shutdownFetching()` during
  `stopRuntime()` as well; that shutdown also clears the HTTP idle pool.
- `packages/nitro-ui-runtime/harmony/CMakeLists.txt` builds the mbedTLS and libwebsockets
  static targets, compiles the vendored brotli decoder sources, generates
  `cacert_pem.cpp` and `psl_data.cpp`, compiles the generated networking specs and HTTP
  helpers, links the NDK's `z` library, and registers the classes through
  `NitroUINetworkingHarmonyAutolinking`.
- `NitroUIHarmonyNapi.cpp` calls
  `margelo::nitro::networking::harmony::registerHarmonyClasses()`.

## Coverage and gaps

- `Networking.fetch` supports GET, HEAD, POST, PUT, PATCH, DELETE, and OPTIONS, string
  and `ArrayBuffer` bodies, multipart `FormData` with inline bytes, local file URIs and
  remote HTTP(S) file references, request headers, cancellation shared by one
  `FetchCancellation`, redirects (including 303 POST-to-GET and 307/308 body
  preservation, cross-origin `Authorization`/`Cookie` stripping, and a 20 redirect
  limit), and response `headers`/`headerEntries`/`status`/`ok`/`url`/`redirected`/`type`/
  `bodyUsed`. Caller-supplied `Host`, `Content-Length`, `Connection` and proxy headers
  are ignored and recomputed for each request hop.
- Streaming through `readBodyChunk()` is implemented with backpressure and `cancelBody()`.
  `Response.statusText` is empty (matching the other platforms) and `Response.type` is
  always `BASIC`. There is no CORS filtering, intentionally matching iOS `URLSession`
  and Android Cronet and `packages/nitro-networking/src/specs/Response.nitro.ts:36-37`
  (native requests produce a `basic` response).
- Content decoding: requests send `Accept-Encoding: gzip, deflate, br` unless the caller
  sets it. Responses with `Content-Encoding: gzip`/`x-gzip`, `deflate` (zlib-wrapped or
  raw) or `br`/`brotli` (including chained codings) are decoded with streaming zlib or
  brotli in `BodyReader`, so `arrayBuffer`, `json`, `text`, `readBodyChunk` and FormData
  remote downloads all receive decoded bytes. Concatenated multi-member gzip streams are
  merged, including chained `gzip, gzip`; a gzip member followed by non-member trailing
  bytes and a truncated stream both raise decode errors. `Content-Length` frames the
  compressed wire body; it is not treated as the decoded length. When a response is
  decoded, `content-encoding` and the wire `content-length` are omitted from JS-visible
  `headers` and `headerEntries`, and all decoded bytes are returned. Unknown encodings
  reject with a clear error. Brotli is provided by the vendored MIT-licensed
  google/brotli v1.1.0 decoder subset in `third-party/brotli/`.
- Connection reuse: plain HTTP and HTTPS keep-alive connections are pooled by origin
  (scheme+host+port) plus proxy route. The pool holds at most 8 idle connections total
  and 2 per origin/proxy route. Responses with `Connection: close`, HTTP/1.0 without keep-alive, or
  until-close framing are not pooled; redirects discard their connection. Idle sockets
  are checked before reuse, and an idempotent request (GET/HEAD/PUT/DELETE/OPTIONS) that
  hits a stale reused socket retries once on a fresh connection. TLS state is retained
  only within the matching origin, pending TLS data invalidates an idle socket, and
  `shutdownFetching()` clears the pool and invalidates late releases. Cancellation is
  polled while connect, read and write waits are blocked.
- TLS trust: the bundled Mozilla CA chain is used by default. At first TLS use, PEM
  certificates from `NITRO_UI_NETWORKING_CA_BUNDLE` (a file path) and from
  `filesDirectory()/nitro-networking/cacert.pem` (when the file exists) are parsed with
  `mbedtls_x509_crt_parse_file` and appended to the bundled chain. The override is
  additive (not a replacement), is process-wide, and takes effect for fetch connections;
  an unparseable explicit bundle fails TLS setup with an error naming the path.
- HTTP version: HTTP/1.1 only. HTTP/2 is not implemented because no h2 framing/HPACK
  client is bundled, `LWS_WITH_HTTP2` is OFF in CMake, and ALPN is not advertised. Adding
  it requires an h2 library plus reworking the connection pool, `Transport`,
  `BodyReader` and `FetchState` and negotiating ALPN.
- Timeouts: `NITRO_UI_NETWORKING_TIMEOUT_MS` sets a positive request timeout in
  milliseconds (default 30000, maximum 24 hours). One deadline covers DNS, connect,
  write, response headers, redirect hops and body reads; poll waits use the remaining
  deadline, timeouts close the socket and raise an explicit `timed out after N ms ...`
  error, and cancellation is checked first. DNS resolution runs `getaddrinfo` (`AF_UNSPEC`)
  on a detached helper thread, delivers the result over a pipe, and polls it in <=100 ms
  slices via `waitFd`, so a stuck resolver is interrupted with
  `timed out after N ms while resolving host`; the helper frees its result if the caller
  abandoned it. Resolution failures keep the `Could not resolve host "<host>": ...`
  message.
- Cookies: a process-wide jar parses `Set-Cookie` (`name=value`, `Domain`, `Path`,
  `Expires`, `Max-Age`, `Secure`, `HttpOnly`, `SameSite`), matches host/domain, path and
  secure requests, honors expiry and cookie ordering, and replays `Cookie` on same-origin
  reuse and redirect hops. `Secure` cookies are only accepted from HTTPS requests. The
  jar is persisted to `filesDirectory()/nitro-networking/cookies.txt` (never committed;
  header `# nitro-networking cookies v1`, tab-separated percent-escaped fields,
  absolute epoch-second expiry, atomic temp+rename) whenever it changes, loaded on
  first use in a new process, and renumbered in sequence order; `clear()` writes an
  empty jar. A domain must not be a public suffix: the embedded Public Suffix List
  (ICANN + private sections, `third-party/psl`) rejects `Domain=co.uk`, `Domain=com`,
  `Domain=github.io` and similar; when the public suffix equals the request host,
  RFC 6265 treats the cookie as host-only. `HttpOnly` and `SameSite` are parsed and
  stored but not enforced: native fetch has no JS cookie API (`document.cookie` does not
  exist), so those attributes are unobservable to JavaScript.
- Proxies: `http_proxy`/`HTTP_PROXY`, `https_proxy`/`HTTPS_PROXY` and
  `no_proxy`/`NO_PROXY` are read from the environment per request (`ALL_PROXY` is not
  read). Proxy URLs accept `http://`, `https://`, `socks5://` and `socks5h://` (default
  ports 80, 443 and 1080). Plain HTTP through an HTTP proxy uses absolute-form request
  targets plus `Proxy-Connection: keep-alive`; HTTPS through an HTTP proxy sends
  `CONNECT host:port` (with proxy auth) and then runs TLS to the origin inside the
  tunnel. An `https://` proxy runs TLS to the proxy (SNI/verification use the proxy host,
  separate from the origin host), then either absolute-form HTTP inside that TLS session
  or `CONNECT` followed by TLS-in-TLS to the origin with nested mbedTLS contexts. SOCKS5
  performs the RFC 1928 greeting/CONNECT exchange (no-auth or RFC 1929 username/password
  from the URL), supports IPv4, IPv6 and domain targets, and then sends origin-form
  HTTP or TLS to the origin. Proxy URL credentials are percent-decoded and turned into
  `Proxy-Authorization: Basic ...` (HTTP/HTTPS proxies) or SOCKS5 credentials without
  being logged or included in errors. `NO_PROXY` matches `*`, exact hosts/IPs,
  domain/subdomain suffixes (including leading `.` or `*.`), optional ports, and IPv4 or
  IPv6 CIDR ranges (`10.0.0.0/8`, `2001:db8::/32`) using `inet_pton` and bit-mask matching.
- `WebSocket` uses the shared libwebsockets transport for `ws://` and `wss://` with
  text/binary messages, listener subscriptions, buffering limits and close handling.
  It is exercised on device through the dev HMR path: `packages/bundler/src/client/index.ts:4`
  imports `WebSocket` from `nitro-networking` and connects to `/hmr?platform=harmony`,
  and HMR patches were applied live on 2026-12-21. Independent device evidence (temporary
  probe, removed): `new WebSocket('ws://localhost:19876/ws/echo')` connected through
  `hdc rport` and echoed `ws-device-hello`. Custom handshake headers, subprotocols,
  readyState, close codes and reconnect are not exposed (same as the shared transport).
- Verification (2026-12-21, item 131): host-side temporary executable outside the repo
  checked brotli, multi-member and chained gzip, truncated/trailing gzip errors, custom
  CA append through `NITRO_UI_NETWORKING_CA_BUNDLE` and
  `filesDirectory()/nitro-networking/cacert.pem`, HTTPS proxy absolute-form and nested
  CONNECT, SOCKS5 no-auth/auth/domain, CIDR `NO_PROXY` hits and misses, cookie
  persistence across a fresh process plus PSL rejections, and a slow-DNS timeout
  (250 ms, `while resolving host`, helper thread not blocked). Device probe in dev mode
  (temporary JS, removed) confirmed `Accept-Encoding: gzip, deflate, br`, byte-exact
  brotli and multi-member gzip decoding, cookie set then reloaded in a second process
  (`devicepersist=yes`, file present under the app files directory), and WebSocket
  echo. `build-ohos.sh` exited 0 and `dev-mode-device-check.sh --device
  23EGL24523000052 --bundle com.actions.utils` passed 10/10. `apps/example/test-server/server.ts`
  gained `/text?brotli`, `/text?gzipMulti`, `/cookies/set` and `/cookies/get` endpoints.
- On-device HTTPS fetch was verified in an earlier pass with a reachable PNG (HTTP 200
  and full body rendered). The example's `raw.githubusercontent.com` URL was unreachable
  on the test network (TCP connect timeout or TLS handshake `ECONNRESET`). Apps must
  declare `ohos.permission.INTERNET`; the example and the CLI template do.

`nitro.json` names the module `NitroUINetworking` through `harmony.harmonyModuleName`.

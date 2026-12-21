# NitroUINetworking for HarmonyOS

HarmonyOS (OpenHarmony) implementation of `nitro-networking`. The module links into
`libnitroui.so` with mbedTLS 3.6.5 and libwebsockets 4.x from `third-party/`, zlib from
the OpenHarmony NDK sysroot, and the Nitrogen-generated JSI specs under
`nitrogen/generated/harmony/`.

## Sources

- `src/main/cpp/HarmonyHttp.{hpp,cpp}` contains the HTTP/1.1 client used by
  `Networking.fetch`: URL parsing and redirect resolution, nonblocking POSIX sockets,
  mbedTLS with the bundled `cacert.pem` CA chain and hostname verification, streaming
  gzip/deflate decoding, chunked/Content-Length/until-close body framing, a bounded
  keep-alive connection pool, request deadlines, proxy routing, and cancellation polling.
  It also exposes `http::get(url, cancelled, timeout)`, which returns the status and
  decoded body without throwing on non-2xx responses; the HarmonyOS dev session uses it
  to download dev bundles while sharing the same cookie jar, proxy and connection pool.
- `src/main/cpp/HttpDecoding.{hpp,cpp}` implements streaming gzip and deflate decoding
  (zlib-wrapped or raw) with chained Content-Encoding support.
- `src/main/cpp/HttpCookies.{hpp,cpp}` implements the process-wide in-memory cookie jar.
- `src/main/cpp/HttpProxy.{hpp,cpp}` parses proxy environment variables, `NO_PROXY`
  rules and `Proxy-Authorization` values without echoing credentials in errors.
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
  static targets, generates `cacert_pem.cpp`, compiles the generated networking specs
  and HTTP helpers, links the NDK's `z` library, and registers the classes through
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
  always `BASIC`.
- Content decoding: requests send `Accept-Encoding: gzip, deflate` unless the caller sets
  it. Responses with `Content-Encoding: gzip`/`x-gzip` or `deflate` (including chained
  codings) are decoded with streaming zlib in `BodyReader`, so `arrayBuffer`, `json`,
  `text`, `readBodyChunk` and FormData remote downloads all receive decoded bytes.
  `Content-Length` frames the compressed wire body; it is not treated as the decoded
  length. When a response is decoded, `content-encoding` and the wire `content-length`
  are omitted from JS-visible `headers` and `headerEntries`, and all decoded bytes are
  returned. Brotli is not bundled and is not advertised; a `br`/unknown encoding rejects
  with a clear error. Concatenated multi-member gzip streams are not merged.
- Connection reuse: plain HTTP and HTTPS keep-alive connections are pooled by origin
  (scheme+host+port) plus proxy route. The pool holds at most 8 idle connections total
  and 2 per origin/proxy route. Responses with `Connection: close`, HTTP/1.0 without keep-alive, or
  until-close framing are not pooled; redirects discard their connection. Idle sockets
  are checked before reuse, and an idempotent request (GET/HEAD/PUT/DELETE/OPTIONS) that
  hits a stale reused socket retries once on a fresh connection. TLS state is retained
  only within the matching origin, pending TLS data invalidates an idle socket, and
  `shutdownFetching()` clears the pool and invalidates late releases. Cancellation is
  polled while connect, read and write waits are blocked.
- Timeouts: `NITRO_UI_NETWORKING_TIMEOUT_MS` sets a positive request timeout in
  milliseconds (default 30000, maximum 24 hours). One deadline covers connect, write,
  response headers, redirect hops and body reads; poll waits use the remaining deadline,
  timeouts close the socket and raise an explicit `timed out after N ms ...` error, and
  cancellation is checked first. DNS resolution uses blocking `getaddrinfo` and is not
  interruptible by this timeout.
- Cookies: a process-wide in-memory jar parses `Set-Cookie`
  (`name=value`, `Domain`, `Path`, `Expires`, `Max-Age`, `Secure`, `HttpOnly`,
  `SameSite`), matches host/domain, path and secure requests, honors expiry and cookie
  ordering, and replays `Cookie` on same-origin reuse and redirect hops. `Secure`
  cookies are only accepted from HTTPS requests; `HttpOnly` and `SameSite` are parsed
  and stored but not enforced, the jar is not persisted to disk, and no Public Suffix
  List is bundled (only a minimal no-dot domain guard is applied).
- Proxies: `http_proxy`/`HTTP_PROXY`, `https_proxy`/`HTTPS_PROXY` and
  `no_proxy`/`NO_PROXY` are read from the environment per request. Plain HTTP through a
  proxy uses absolute-form request targets plus `Proxy-Connection: keep-alive`; HTTPS
  through a proxy sends `CONNECT host:port` (with proxy auth) and then runs TLS to the
  origin inside the tunnel. Proxy URL credentials are percent-decoded and turned into
  `Proxy-Authorization: Basic ...` without being logged or included in errors. `NO_PROXY`
  matches `*`, exact hosts/IPs, domain/subdomain suffixes (including leading `.` or
  `*.`), and optional ports. Only HTTP proxy endpoints are supported; HTTPS-to-proxy TLS
  and SOCKS are not implemented, and `NO_PROXY` has no CIDR support.
- `WebSocket` uses the shared libwebsockets transport for `ws://` and `wss://` with
  text/binary messages, listener subscriptions, buffering limits and close handling.
  The class is registered on device; no WebSocket connection has been exercised yet.
- Verification this pass was local only (the device was offline): a temporary host
  executable exercised gzip/deflate/raw/chained and chunked decoding, cookie
  domain/path/secure/expiry matching and redirect replay, proxy absolute-form/CONNECT
  auth and `NO_PROXY` bypass, header and body timeouts, cancellation priority and cleanup,
  stale keep-alive retry, and the 8-connection idle pool bound. A second temporary host
  harness with a local CA also exercised HTTPS keep-alive reuse, TLS gzip, secure-cookie
  replay, an HTTPS CONNECT tunnel reused across requests, TLS-handshake timeout and socket
  cleanup. `build-ohos.sh` completed with the OHOS toolchain. These additions have not
  been re-verified on a device.
- On-device HTTPS fetch was verified in an earlier pass with a reachable PNG (HTTP 200
  and full body rendered). The example's `raw.githubusercontent.com` URL was unreachable
  on the test network (TCP connect timeout or TLS handshake `ECONNRESET`). Apps must
  declare `ohos.permission.INTERNET`; the example and the CLI template do.

`nitro.json` names the module `NitroUINetworking` through `harmony.harmonyModuleName`.

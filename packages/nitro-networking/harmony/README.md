# NitroUINetworking for HarmonyOS

HarmonyOS (OpenHarmony) implementation of `nitro-networking`. The module links into
`libnitroui.so` with mbedTLS 3.6.5 and libwebsockets 4.x from `third-party/`, using the
Nitrogen-generated JSI specs under `nitrogen/generated/harmony/`.

## Sources

- `src/main/cpp/HarmonyHttp.{hpp,cpp}` contains the HTTP/1.1 client used by
  `Networking.fetch`: URL parsing and redirect resolution, nonblocking POSIX sockets,
  mbedTLS with the bundled `cacert.pem` CA chain and hostname verification,
  chunked/Content-Length/until-close body framing, and cancellation polling.
- `src/main/cpp/FetchState.{hpp,cpp}` implements the response body state machine
  (`arrayBuffer`, `json`, `text`, `readBodyChunk`, `cancelBody`) and the fetch worker
  (multipart encoding, remote `FormData` file downloads, redirect method/header rules,
  and response metadata).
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
  `stopRuntime()` as well.
- `packages/nitro-ui-runtime/harmony/CMakeLists.txt` builds the mbedTLS and libwebsockets
  static targets, generates `cacert_pem.cpp`, compiles the generated networking specs
  and registers them through `NitroUINetworkingHarmonyAutolinking`.
- `NitroUIHarmonyNapi.cpp` calls
  `margelo::nitro::networking::harmony::registerHarmonyClasses()`.

## Coverage and gaps

- `Networking.fetch` supports GET, HEAD, POST, PUT, PATCH, DELETE, and OPTIONS, string
  and `ArrayBuffer` bodies, multipart `FormData` with inline bytes, local file URIs and
  remote HTTP(S) file references, request headers, cancellation shared by one
  `FetchCancellation`, redirects (including 303 POST-to-GET and 307/308 body
  preservation, cross-origin `Authorization` stripping, and a 20 redirect limit), and
  response `headers`/`headerEntries`/`status`/`ok`/`url`/`redirected`/`type`/`bodyUsed`.
  Caller-supplied `Host`, `Content-Length` and `Connection` headers are ignored and
  recomputed for each request hop.
- Streaming through `readBodyChunk()` is implemented with backpressure and `cancelBody()`.
  `Response.statusText` is empty (matching the other platforms) and `Response.type` is
  always `BASIC`.
- Gaps: no gzip/deflate/brotli content decoding (responses are returned as received),
  no HTTP proxy or cookie jar, no CORS filtering, no connection reuse (one connection
  per request with `Connection: close`), no HTTP/2, and no explicit request timeout
  beyond the 30 second connect timeout. DNS uses `getaddrinfo`; TLS trust uses only the
  bundled CA bundle.
- `WebSocket` uses the shared libwebsockets transport for `ws://` and `wss://` with
  text/binary messages, listener subscriptions, buffering limits and close handling.
  The class is registered on device; no WebSocket connection has been exercised yet.
- On-device HTTPS fetch is verified with a reachable PNG (HTTP 200 and full body
  rendered). The example's `raw.githubusercontent.com` URL was unreachable on the test
  network (TCP connect timeout or TLS handshake `ECONNRESET`). Apps must declare
  `ohos.permission.INTERNET`; the example and the CLI template do.

`nitro.json` names the module `NitroUINetworking` through `harmony.harmonyModuleName`.

# TRANSPORT: WEBSOCKET BRIDGE

WebSocket automation bridge only. The native `/mcp` HTTP/SSE transport is a SEPARATE lifecycle under `../MCP/Transport/` (see `../MCP/AGENTS.md`). Do not document or edit it here; do not route around either boundary.

Two subdirs, 24 source files (`WebSocket/` 13, `Connection/` 11), and `McpListenPort.{h,cpp}` beside them, which takes a port for every listener of the plugin. The plugin only listens; it never dials out. `WebSocket/` owns sockets, framing, TLS, handshakes. `Connection/` owns the connection manager: auth, per-socket rate limits, request/socket correlation, cancellation, telemetry.

## STRUCTURE

WebSocket/
- `McpBridgeWebSocket.cpp` / `.h` / `McpBridgeWebSocketPrivate.h` — socket core, recv/send loop, listen socket lifecycle.
- `McpBridgeWebSocketServer.cpp` — listen bind + **loopback gate** (fail-closed).
- `McpBridgeWebSocketServerHandshake.cpp` — HTTP upgrade, **origin rejection (close 4403)**, subprotocol, the handshake header cap (8192 bytes); the frame and message size limits are in `McpBridgeWebSocketFrameReceive.cpp`.
- `McpBridgeWebSocketServerClients.cpp` — connected client registry.
- `McpBridgeWebSocketClient.cpp` — `RunClient()`: the per-accepted-connection loop (server side, despite the name).
- `McpBridgeWebSocketFrameReceive.cpp` (rejects unmasked client frames) / `McpBridgeWebSocketFrameSend.cpp` / `McpBridgeWebSocketRawIO.cpp` / `McpBridgeWebSocketUtilities.cpp` — frame encode/decode, raw socket IO, helpers.
- `McpBridgeWebSocketTls.cpp` — TLS establish (the bridge only accepts); preserve cert/key validation. UE 5.7 and later (it hands OpenSSL the socket through `FSocket::ReleaseNativeSocket`); the module's own OpenSSL initialises itself, the engine's SSL manager is not asked. `McpBridgeWebSocketOpenSsl.h` is the one way OpenSSL is included.

Connection/
- `McpConnectionManager.cpp` / `McpConnectionManagerPrivate.h` (public header in `../../Public/McpConnectionManager.h`) — manager core, rate-limit map teardown.
- `McpConnectionManagerAuthority.cpp` — resolves the authenticated principal and its scopes from the presented token.
- `McpConnectionManagerConnection.cpp` — connect/disconnect, socket auth state.
- `McpConnectionManagerMessages.cpp` — message routing, `bridge_hello` token, handshake gate, rate-limit calls.
- `McpConnectionManagerSocketEvents.cpp` — socket events; clears per-socket rate state on teardown.
- `McpConnectionManagerCancellation.cpp` — request cancellation (scoped, advisory).
- `McpConnectionManagerResponses.cpp` — replies and progress back to the originating socket (the request-to-socket route), the log subscribers and their fan-out. A line goes only to a socket with a principal on record that may read it (`LogRecipients`); none on record is sent nothing, and one resolved under an older authority revision is sent nothing and unsubscribed, as its next request's `REAUTHENTICATION_REQUIRED` would do. The revision is `RecentAuthorityRevision`, which reads the token file at most once per `RecentAuthorityWindowSeconds` (0.25 s), not once per line: a replaced file is seen by every line sent more than that after it, a settings edit at once. A request's check stays `AuthorityRevision`, which reads the file every time.
- `McpConnectionManagerTelemetry.cpp` — per-request telemetry: the action a request id names and how it ended.
- `McpConnectionManagerContentRoots.cpp` — the editor's content roots, for a client that checks paths before it sends them (`bridge_ack.contentRoots`, `content_roots_changed`).
- `McpConnectionManagerChanges.cpp` — `changes_moved` (the change journal's cursor) from the ticker, at most once a second, to authenticated sockets whose principal holds Read; `bridge_ack.changesCursor` under the same rule. It tells a WebSocket client that `ue://changes` has more to read; the native `/mcp` transport announces the same move with its own `notifications/resources/updated`.

## CONNECTION LIFECYCLE

1. **Bind gate** — `McpBridgeWebSocketServer.cpp` computes `bIsLoopback` (127.0.0.1 / ::1; `localhost` normalizes to 127.0.0.1). Loopback binds. Non-loopback binds ONLY if `bAllowNonLoopback` AND `bRequireCapabilityToken` AND `bEnableTls` are set (the token travels in `bridge_hello`): with `bAllowNonLoopback` on and either of the other two off it destroys the listen socket and returns 0, and with it off a non-loopback `ListenHost` falls back to 127.0.0.1 with a warning. No implicit `0.0.0.0` fallback. The listener's own loopback-ness rides on each client socket (`IsListenerLoopback`): the authority hop reads that, never the peer address. At most `MaxWebSocketClients` (32) at once.
2. **Upgrade / origin** — `ServerHandshake` validates the HTTP upgrade. Any non-empty `Origin` header is rejected with close 4403 BEFORE `101 Switching Protocols`.
3. **bridge_hello** — client MUST send `bridge_hello` first. Missing `capabilityToken` when required => `INVALID_CAPABILITY_TOKEN`, close 4005. Socket joins `AuthenticatedSockets`. The `bridge_ack` also carries `contentRoots` (the editor's mount table); mounts and dismounts are pushed as a `content_roots_changed` automation_event from the ticker, never from inside the engine's mount callback.
4. **Token** — compared with `McpConstantTimeTokenEquals` (full UTF-8 span, XOR-accumulate, length folded in, no early exit).
5. **Request** — `automation_request` before auth => `HANDSHAKE_REQUIRED`, close 4004. Payload keys starting with `_` are dropped (a handler's own retry markers). A `requestId` holding `#` (the server's mark for the steps a request runs) is refused `INVALID_REQUEST_ID`, and one still in flight `REQUEST_ID_IN_USE`, before authorization. A principal resolved under an older authority revision (settings edit, token file replaced) de-authenticates the socket (`REAUTHENTICATION_REQUIRED`); `ForgetSocketPrincipal` drops its log subscription with its principal, so it subscribes again after its next `bridge_hello`. RequestId/Action mapped to socket for routing; a cancel is honoured only for a request that socket sent and that is still tracked.
6. **Response / heartbeat** — responses routed ONLY to the originating socket (never broadcast). Heartbeats are per authenticated socket; a timeout closes only that socket (4000). A frame write waits at most 2 s for the socket, then stops it, so a client that stops reading cannot hold the game thread; under TLS too, which runs on a non-blocking socket (`EstablishTls`), and a pong the worker cannot write ends the connection the same way. The upgrade's 101 response is written the same way. Every `SSL_read` and `SSL_write` goes under `SslMutex`, never held while waiting on the socket: OpenSSL lets one thread at a time use a connection. A write takes it inside `SendMutex`; the worker's read (`RecvRaw`) takes it alone, so holding `SendMutex` keeps other writes out, never a read. The handshake runs on the worker on an `SSL` object of its own, outside both locks, and is published as `SslHandle` under both once it completes. `ShutdownTls` (`SSL_shutdown`, `SSL_free`) takes neither lock: it runs in the destructor once the worker has ended, or in a `Close` that frees the socket itself, which it does only when no worker owns the socket or when it runs on that worker. Teardown destroys the socket under `SendMutex` and shuts the TLS one's OS socket down there, so its peer sees the connection end while an owner still holds it.
7. **Teardown** — delegates unbound, per-socket rate state removed, pending requests cleared. A connection tears down once (`bTornDown`). Its worker thread can outlive the last reference to it (the destructor waits for the worker), so what the worker hands the game thread carries `WorkerSelf`, the weak handle Connect and Listen take while an owner holds the connection; `AsWeak()` fails inside the destructor. Closing from another thread sends the close frame only when no write holds `SendMutex` and the socket takes it at once, interrupts the TLS socket, then wakes the worker under `SendMutex`: `InterruptNativeSocket` for TLS, a socket shutdown for a plain one blocked in its read; TLS takes the OS socket over from the `FSocket` under the same lock (`EstablishTls`), so the shutdown never meets an `FSocket` being freed. Connect marks the worker as the socket's owner under that lock (`bWorkerOwnsSocket`) before the thread starts, and Close decides under it whether to wake the worker or free the socket itself, so a worker that has not reached `Run` never meets a freed socket. Connect starts no worker once Close has begun before its check under that lock; a Close that begins after the check finds the worker the socket's owner, so it shuts the socket down and leaves `bStopping` set, and the worker, once it starts, finds both and ends. [machine-enforced: `tests/unit/plugin/websocket_teardown_contracts.test.ts`; automation `EngineWire.Transport.SocketTeardown`, `EngineWire.Transport.SocketTls`]

## SECURITY INVARIANTS (non-negotiable)

- **Loopback fail-closed.** Non-loopback bind requires `bAllowNonLoopback`, `bRequireCapabilityToken` AND `bEnableTls`. Any one of them alone is rejected (`WebSocket/McpBridgeWebSocketServer.cpp`). [machine-enforced: `tests/unit/plugin/security_contracts.test.ts`]
- **A port is one editor's.** Bind through `McpBindAlone`, never with `SetReuseAddr` of your own: on Windows that option let a second editor listen on a port in use, and a call landed in either. A taken port is tried again for half a minute (`RetryNative`, and `HandleServerConnectionError`, which also drops the listener that did not open), never longer: taken over later, it would bring another project's clients here. [machine-enforced: `tests/unit/plugin/listen_port_contracts.test.ts`; automation `EngineWire.Transport.ListenerRetry`]
- **Constant-time token compare.** Only `McpConstantTimeTokenEquals` (`../Foundation/McpSecureTokenCompare.h`). Replacing with `==`/`Equals` fails the contract test. [machine-enforced: `tests/unit/plugin/security_contracts.test.ts`]
- **Origin rejection.** Non-empty `Origin` => close 4403 before upgrade. Never downgrade to allow browsers. [machine-enforced: `tests/unit/plugin/websocket_origin_contracts.test.ts`]
- **Per-socket response correlation.** No automation response may reach an unrelated socket. [machine-enforced: `tests/unit/plugin/security_contracts.test.ts`]
- **Rate limiting.** `UpdateRateLimit` under `RateLimitMutex`; per-socket state in `SocketRateLimits`, cleared on teardown. Exceeding returns `RATE_LIMIT_EXCEEDED` (close 4008).
- **Handshake before automation.** No request before `bridge_hello` auth.
- **Frame/handshake byte limits.** Enforce header (8192) and frame size caps.

## CONVENTIONS

- Defaults: the listener off (it starts only with **Always Listen**, `bAlwaysListen`; MCP clients use native `/mcp`); when on, host `127.0.0.1`, ports `8090,8091`, multi-listen on, non-loopback off.
- Close codes are named once, in `McpWsClose` (`WebSocket/McpBridgeWebSocket.h`); the numbers in this guide are their values.
- Keep editor API work OFF socket threads. Hand it to the Core game-thread queue (`../Core/AGENTS.md`).
- 250 pure-line ceiling + ≤25 files/folder apply.

## ANTI-PATTERNS

- Don't add an implicit `0.0.0.0` / non-loopback fallback when the token flag is off.
- Don't swap `McpConstantTimeTokenEquals` for `==`/`Equals` (timing oracle).
- Don't weaken or remove origin rejection.
- Don't broadcast responses; correlation is per-socket.
- Don't run editor work on socket threads; don't bypass the Core queue.
- Don't document native `/mcp` sessions/SSE here; that is `../MCP/AGENTS.md`.

# MCP Protocol & Gateway Transport Contract

This document describes the protocol behavior of the native MCP transport, the
stdio proxy in front of it, and how the single `unreal` gateway tool is exposed.
It is the source of truth for the contract tests in `tests/unit/plugin/` and
`tests/unit/`.

## One gateway, two ways in

| Aspect | stdio proxy | Native MCP (`/mcp`) |
|--------|-------------|---------------------|
| Path | `node dist/cli.js` → HTTP → the plugin's `/mcp` | Plugin Streamable HTTP/SSE, no Node.js |
| Public surface | Whatever `/mcp` lists: the single `unreal` gateway tool | Permanent single `unreal` gateway tool (no opt-out) |
| Capability token | Read from `UE_PROJECT_PATH`, sent as `X-MCP-Capability-Token` | `X-MCP-Capability-Token` header |
| Requires | Node.js 20.19.0+, `unreal-engine-mcp-server` | UE 5.0–5.9, no Node.js |

The proxy (`src/proxy/native-proxy.ts`) answers `initialize` and `ping` itself
and relays every other message. While the editor is down a `tools/call` answers
`NOT_CONNECTED` (listings answer from its cache, or empty), and the first request
after the editor is back opens a new upstream session; an HTTP 404 (the editor
restarted and forgot the session) opens one and resends once. An HTTP 401 on a
session (the token changed since it opened) opens one with the current token and
resends once; a 401 at `initialize` answers `TOKEN_REFUSED`: the editor runs and
refused the token, with which one was sent and what to change. SSE notifications
reach the client as they stream.

The proxy sends to `UNREAL_MCP_URL` when set; otherwise, with `UE_PROJECT_PATH`, to
the port the editor wrote in `Saved/MCP/endpoint.json` (`src/proxy/endpoint.ts`),
and to `http://127.0.0.1:3000/mcp` when there is no project path or no endpoint file. An endpoint file whose editor
closed or died gives no upstream at all (that port may have a new owner, which must
not get the token), and `NOT_CONNECTED` then names how the editor ended and, from
`inflight.json` or `last-crash.json`, the call it was running. On a cold cache the
first `initialize` waits up to 3 s for the editor's instructions; a session call the
editor's rate limit refused is sent again after the wait it asked for (up to 5 times
and 60 s, reported as progress when the call carries a progress token; a `2026-07-28`
request is relayed once, as it is); and when its client goes, the proxy ends its editor
session with `DELETE`, so short-lived clients do not hold the editor's session slots.

The plugin binds loopback by default. The native MCP HTTP/SSE transport never
binds anything else: it has no TLS, so a capability token would cross the
network in clear text; reach it from another machine through an SSH tunnel or a
TLS proxy to loopback. The WebSocket bridge's listen socket binds a non-loopback
host only with `bAllowNonLoopback`, `bRequireCapabilityToken` and `bEnableTls`
all on.

## Permanent single-tool surface

The single `unreal` gateway tool is **permanent**. There is no opt-out: the
native `bEnableNativeGateway` project setting has been removed, and there is no
legacy 23-tool direct listing to restore. The 23 canonical parent tools stay
registered privately and are reachable only through `unreal.execute`.

`tools/list` returns only `{ "unreal" }` to every client on this machine. An app
signed in through remote access ([`remote-access.md`](remote-access.md)) is also
listed `unreal_look`: search, describe and execute, with execute restricted to
capabilities whose effect is `read`, annotated `readOnlyHint`. ChatGPT uses that
annotation to classify a tool: by default it asks the user to confirm a call of
a tool without it (`unreal`) and runs `unreal_look` calls without asking. The
annotation is no confirmation guarantee: an approval the user let ChatGPT
remember for the conversation, or an app or workspace policy, can let `unreal`
calls run without a prompt. The proxy announces
`notifications/tools/list_changed` once, when the editor's real listing replaces
the placeholder or cached one it started with.

`unreal_look` is routed for any caller, listed or not: it runs search, describe
and execute like `unreal`, and refuses with `READ_ONLY_TOOL`, before anything is
queued, `configure` and an execute of a capability whose effect is not `read`.

A `tools/call` whose name is neither `unreal` nor `unreal_look` is **not
routed**. It returns a bounded, copy-paste-executable `DIRECT_TOOL_CALL_REMOVED`
receipt instead of executing. The receipt carries a `nextCall` that drills
exactly one level, never a full schema dump:

- unknown tool name -> `{ "operation": "search" }`
- known tool, no action supplied -> `{ "operation": "describe", "tool": "<tool>" }`
- known tool with an action -> `{ "operation": "execute", "tool": "<tool>",
  "action": "<action>", "params": { ... } }`

Re-running the `nextCall` through the `unreal` tool completes the migration. The
receipt is built in `McpNativeGatewayDirectCallMigration.cpp` and sent from
`McpNativeTransportGateway.cpp`.

`initialize` returns the `instructions` text the native server reads from
`Resources/MCP/server-info.json` (plus the project's **Server Instructions**);
the proxy hands it on and adds one line about itself. It states the search ->
describe -> execute procedure a client should follow and how to recover from
each guided error.

## Progressive gateway discovery

Discovery is **never a full schema dump**; `describe` drills down one level per
call, and `perActionSchemas: false` marks the `{ tool }` summary alone (no other
reply carries the field):

1. `describe {}` -> the 12 intent families, then the domains; `{ intent }` -> that
   family's capabilities; `{ domain }` -> its families; `{ domain?, family }` -> its
   capabilities.
2. `describe { tool }` -> tool summary + its action names (all of them unless
   `limit` is sent, no `inputSchema` body), plus a `browse` call: `search`
   filtered to that tool, whose rows carry per-action summaries.
3. `describe { capability }` or `{ tool, action }` -> the exact contract of that
   capability: only the parameters the action declares, never a parent-tool
   union.
4. `describe { ..., param }` -> exactly one parameter's full schema.

`search` returns capability rows (`capability`, `parentTool`, `action`,
`domain`, `family`, `intent`, a one-line `summary`, `effect`, `runnable` and a
`describe` `nextCall`; `availability` only when the capability does not run here,
`policy` only when it needs consent) without `inputSchema` bodies. A clear first hit
that needs no consent also carries `signature` and `executeCall`, so describe may be
skipped. The envelope says how it ranked (`ranking`: `lexical` until the dense
encoder has loaded, then `hybrid`), pages with `nextCursor`, ranks the caller's whole
task when `goal` is sent (`forGoal`), and lists this project's saved recipes that fit
(`recipes`: on an unfiltered first page, for a caller that may read the project). A
capability whose handler this build compiles out (a feature its
`availability.compiled` lists that the build left out) reads
`status: "unavailable"` with reason `not_compiled`, `missingFeature` and
`runnable: false`, and `execute` refuses it with `FEATURE_UNAVAILABLE`. A
handler that reaches the engine only by reflection lists the engine roles it
needs (`availability.roles`: ids from `Resources/EngineRoles/*.json`, or a
table's domain); where nothing plays one on the running engine it reads reason
`engine_role` with `missingRole` and `missingRoleWhy`, and `execute` refuses it
`FEATURE_UNAVAILABLE` too. `inspect` `describe_engine_roles` lists every role
and what plays it here. No record is gated by an engine version (a summary may
still say which engines have a feature). Every
invalid `search` or `describe` call returns a structured, **guided error** with
an executable `nextCall` payload, and closest-match `suggestions` where a name
was not recognised (a missing action, a bad cursor or an unknown grammar carries
the `nextCall` alone; a catalog that failed to load carries neither). Discovery is
served from the generated capability store
(`Private/MCP/Gateway/McpNativeGatewayCapabilityStore.cpp` over the
`Private/MCP/Generated/` shards, generated from the capability records).

## Protocol version negotiation

The native transport implements full negotiation. Supported versions, in
`Private/MCP/Transport/McpNativeTransportPrivate.h` (`McpSupportedProtocolVersions`):

- `2025-11-25` (latest)
- `2025-06-18`
- `2025-03-26`

Behavior:

- At `initialize`, the server picks the highest version mutually supported, or
  the latest for an unknown well-formed request. The proxy answers `initialize`
  itself with the same three versions and the same rule, so a client pinned to
  a legacy version (`2024-11-05`, `2024-10-07`) is answered with `2025-11-25`.
- `McpLatestProtocolVersion()` returns `2025-11-25`.
- `FMcpNativeTransport::GuardProtocolVersionHeader()` validates the
  `MCP-Protocol-Version` header on every post-initialize request. A request
  that **omits** the header is **NOT rejected**: it is taken as it is (the
  transport keeps no version per session and has no default to fall back on),
  so **no HTTP 400 is returned for an absent header**. Only a
  **present but unsupported** (or malformed) header returns HTTP 400; the
  response is sent through `SendAndClose(ClientSocket, 400, ...)`.

### `server/discover` (2026-07-28 discovery)

The native transport answers `server/discover` without a session, handshake or
`MCP-Protocol-Version` header (the capability-token check still applies):
`resultType: "complete"`, `supportedVersions: ["2026-07-28"]` (the version a request
names in its `_meta`; `initialize` negotiates the older ones), the same `capabilities`
and `instructions` as `initialize`, the server identity under
`_meta["io.modelcontextprotocol/serverInfo"]`, and the cache hints `ttlMs: 3600000`
and `cacheScope: "public"`. `capabilities.extensions` also lists
`io.modelcontextprotocol/tasks`. Through the proxy, a `server/discover` sent while the
editor is down fails, and a client that probes with it falls back to `initialize`.

### 2026-07-28 requests

The native transport serves a request whose
`params._meta["io.modelcontextprotocol/protocolVersion"]` is `2026-07-28` with no
`initialize` and no session; its client capabilities ride in the same `_meta`. The
proxy sends such a request on its own, outside its session, with the headers below
filled from the body. The native transport:

- requires `MCP-Protocol-Version`, `Mcp-Method` and (for `tools/call`,
  `resources/read`, `prompts/get`, `tasks/get`, `tasks/update` and `tasks/cancel`)
  `Mcp-Name` headers that match the body
  (HTTP 400, `-32020`; a `=?base64?…?=` name is decoded first), and answers an
  unsupported version with HTTP 400, `-32022` and the supported list;
- stamps `resultType` on every result and `ttlMs`/`cacheScope` on listings and reads;
- answers HTTP 404 `-32601` for `ping`, `logging/setLevel`, `initialize` and any
  unknown method;
- asks for consent through the client: a call that needs a grant and has none answers
  `resultType: "input_required"` with a yes/no form elicitation and a signed
  `requestState` when the client declared `elicitation`; the retry with the user's yes
  runs once;
- with the `io.modelcontextprotocol/tasks` extension declared, a call still open near
  the client's time limit answers a task handle (`resultType: "task"`); `tasks/get`
  carries the result once it has ended, `tasks/cancel` acknowledges and leaves a task
  whose running step cannot be interrupted working, and `tasks/update` is refused (no
  task waits for input). See **Task support**.

Older clients keep `initialize`, sessions and describe's `consentGrant` unchanged.
`2026-07-28` is not an `initialize` version, so `McpSupportedProtocolVersions` still
ends the negotiable set at `2025-11-25`.

## Cancellation

`notifications/cancelled` is implemented on the native `/mcp` transport, and the
proxy relays it on its session. It maps to the queued operation and, once
cancelled, a late response for that operation is suppressed (the SSE socket
closes without a result). A queued request is dropped before it runs. Work that
registered a way to stop (`RegisterAutomationRequestCancellation`: `package_project`
and its cook, `run_ubt`, lighting and HLOD builds, a Movie Render Queue render, a
take recording, the wait for a media player to open and for a replay to seek,
frame-budget and budget-allocation measurements, write-contract mining, a sim cache
recording, a lane-agent verification) is stopped. A destruction collapse test registers
one too, but cancelling it only ends the watch: the piece it took out is already
released and the collapse keeps simulating. Any other in-flight editor operation cannot
be interrupted, so it runs to completion and only its late response is suppressed. The behavior is **session-scoped and
bounded**:

- Cancellation correlates only to the caller's in-flight request, keyed by the
  client JSON-RPC id and the owning session id, so one session cannot cancel
  another.
- The cancel-marker maps are capped (`MaxCancelledMarkers`) with oldest-first
  eviction, so they cannot grow without limit.
- A client-supplied `_meta.progressToken` is captured and echoed verbatim
  (type-preserving) in `notifications/progress`.

2026-07-28 has no client notifications over HTTP (closing a call's stream is what
cancels it), so the proxy does not relay a cancel for a modern call; that call runs
to the end.

Not covered by an automated test; verified against a live editor.

## Progress tokens

A client-supplied `_meta.progressToken` is preserved and echoed verbatim
(type-preserving) in the corresponding notification, never rewritten. A call
sent without one still receives `notifications/progress` (the 8-second pings of
an open call among them), carrying as the token an id the plugin made for the
call (a GUID, not the JSON-RPC id); send a `progressToken` to correlate them.

## Task support

A long call becomes a task in one of three ways, and every way reads back the same
store (`MCP/Tasks/McpTaskStore`):

- **Any client**: a `tools/call` still open at 27 s answers a success receipt whose
  `task.state` is `running` or `queued`; the work goes on, and
  `manage_tools get_task_result` / `cancel_task` read and stop it.
- **2025-11-25 session clients**: `initialize` advertises
  `capabilities.tasks { list, cancel, requests.tools.call }` and the `unreal` tool
  carries `execution.taskSupport: "optional"`. A `tools/call` with `params.task`
  answers `CreateTaskResult` (`{ task }`); `tasks/get`, `tasks/result` (held open as
  an SSE stream until the task ends, then the call's own result with
  `_meta["io.modelcontextprotocol/related-task"]`), `tasks/list` and `tasks/cancel`
  follow the spec. A tool result with `isError` reports `failed`; `tasks/cancel` on
  an ended task answers `-32602`.
- **2026-07-28 with the tasks extension**: see above.

Tasks are bound to the principal that sent the call: another principal's id answers
not found. Each principal keeps up to 32 tasks: a new one drops that principal's
oldest ended task, never another principal's and never one still working, so a
principal with more than 32 still working keeps them all until they end. Each task
is written to `Saved/MCP/Tasks/<id>.json` before its handle is answered. A task the editor was
still running when it closed or crashed reads back after the restart as `failed`
(`-32603`, "The editor closed while this task was still running…"); a finished one
still answers its result. No `ttl` is promised (`null`): tasks are kept by count.

Cancel is honest. A call still queued is dropped: the queue checks and drops it under
one lock, so a call that starts at that moment is treated as running work instead.
Work that registered a way to stop is stopped and reports `cancelled`. A step that cannot be interrupted is never
reported stopped: `cancel_task` and the extension leave it `working` with a status
message saying so; 2025-11-25, whose `tasks/cancel` must end the task, marks it
`cancelled` with a message saying Unreal finishes the step, and keeps what it did.

## Gateway manifest generation

The neutral gateway manifest is generated from
`src/tools/catalog/capabilities/generated/parent-tool-definitions.generated.ts` into:

- `src/gateway/gateway-manifest.generated.json` (read by the parameter audit, `tests/parameter-audit-context.mjs`)

The manifest, like the TypeScript registry files it is built from, is not tracked in git: `npm install` runs
`npm run generate`, which writes both. Run:

```bash
npm run generate                                                         # registry, then manifest
node --loader ts-node/esm scripts/generate-gateway-manifest.ts --check  # CI gate: fail on drift
```

The `manifest:check` npm script wraps the `--check` form. Never hand-edit the
generated artifacts.

## Version sources

The canonical version is `package.json` (`version`); `npm version` rewrites it
together with `package-lock.json`. `tests/unit/version-consistency.test.ts`
asserts these sources agree:

- `package.json` (`version`) and `package-lock.json` (`version`)
- `server.json` (`version` and the npm package `version`)
- every `plugins/EngineWire*/EngineWire*.uplugin` (`VersionName`, and the numeric
  `Version` in step with it): EngineWire, its bridge plugins and EngineWireRuntime

The proxy reports its version from `package.json` at runtime and the native
server from the `.uplugin` `VersionName`, so neither carries a copy.

> **Removed:** the experimental `UnrealAgent` in-editor OpenCode ACP panel has been removed. External consumers that previously drove OpenCode over ACP through the editor panel must now target the native `/mcp` `unreal` gateway endpoint (or the stdio proxy in front of it) instead.

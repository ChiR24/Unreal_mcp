<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/protocol-dark.avif">
    <img src="../Public/docs/protocol.webp" alt="CLIENT and EDITOR stand at the ends of two streets, and messages cross between them. The client sends initialize: do you speak 2025-11-25? The editor answers: 2025-11-25, yes, here is how to use me. tools/list is answered with one tool, unreal. tools/call, execute control_actor.spawn, is answered with notifications/progress, still at it, and then the result and its receipt." width="100%">
  </picture>
</p>

# MCP Protocol & Gateway Transport Contract

This document describes the protocol behavior of the native MCP transport, the stdio proxy in front of it, and how the single `unreal` gateway tool is exposed. It is the source of truth for the contract tests in `tests/unit/plugin/` and `tests/unit/`.

Two generations of MCP clients are served side by side:

| | A client that sends `initialize` | A `2026-07-28` client |
| --- | --- | --- |
| Versions | `2025-11-25`, `2025-06-18`, `2025-03-26` | `2026-07-28` |
| Opens with | [`initialize`](#protocol-version-negotiation) and a session | nothing: [every request](#2026-07-28-requests) carries its version |
| Learns about the server from | the `initialize` result | [`server/discover`](#serverdiscover-2026-07-28-discovery) |
| Is asked for consent by | `describe`'s `consentGrant` | a form of its own, when it declared `elicitation` |
| Hears that something changed through | `resources/subscribe` | `subscriptions/listen` ([both](mcp-primitives.md)) |
| Stops a call with | [`notifications/cancelled`](#cancellation) | closing the call's stream |
| Follows a long call through | [tasks](#task-support) (`2025-11-25`) | the tasks extension |

## One gateway, two ways in

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/wiring-dark.avif">
    <img src="../Public/docs/wiring.webp" alt="Every way into the editor, as wires. Claude Code, Cursor and VS Code speak HTTP straight to a red box, the EngineWire plugin. Claude Desktop speaks stdio to a relay in Node.js, whose wire joins theirs. ChatGPT and claude.ai come from a cloud over HTTPS. From the plugin one wire goes into the word EDITOR.">
  </picture>
</p>

A client on this machine has two ways in: HTTP straight to the plugin, or stdio to the proxy in front of it. A cloud app has a third, over HTTPS: the tunnel of [remote access](remote-access.md), which ends at a port of its own.

| Aspect | stdio proxy | Native MCP (`/mcp`) |
|--------|-------------|---------------------|
| Path | `node dist/cli.js` → HTTP → the plugin's `/mcp` | Plugin Streamable HTTP/SSE, no Node.js |
| Public surface | Whatever `/mcp` lists: the single `unreal` gateway tool | Permanent single `unreal` gateway tool (no opt-out) |
| Capability token | Read from `UE_PROJECT_PATH`, sent as `X-MCP-Capability-Token` | `X-MCP-Capability-Token` header |
| Requires | Node.js 20.19.0+, `unreal-engine-mcp-server` | UE 5.0–5.9, no Node.js |

The plugin binds loopback by default. The native MCP HTTP/SSE transport never binds anything else: it has no TLS, so a capability token would cross the network in clear text; reach it from another machine through an SSH tunnel or a TLS proxy to loopback. The WebSocket bridge's listen socket binds a non-loopback host only with `bAllowNonLoopback`, `bRequireCapabilityToken` and `bEnableTls` all on.

### What the proxy does for its client

The proxy (`src/proxy/native-proxy.ts`) answers `initialize` and `ping` itself and relays every other message. SSE notifications reach the client as they stream.

| When | The proxy |
| --- | --- |
| the editor is down | answers a `tools/call` with `NOT_CONNECTED`; listings answer from its cache, or empty |
| the editor is back | opens a new upstream session with the first request |
| HTTP 404: the editor restarted and forgot the session | opens one and resends once |
| HTTP 401 on a session: the token changed since it opened | opens one with the current token and resends once |
| HTTP 401 at `initialize` | answers `TOKEN_REFUSED`: the editor runs and refused the token, with which one was sent and what to change |
| the editor's rate limit refused a session call | sends it again after the wait it asked for (up to 5 times and 60 s, reported as progress when the call carries a progress token). A `2026-07-28` request is relayed once, as it is |
| the first `initialize` meets a cold cache | waits up to 3 s for the editor's instructions |
| its client goes | ends its editor session with `DELETE`, so short-lived clients do not hold the editor's session slots |

**Where it sends** (`src/proxy/endpoint.ts`), the first that applies:

1. `UNREAL_MCP_URL`, when set.
2. With `UE_PROJECT_PATH`, the port the editor wrote in `Saved/MCP/endpoint.json`. An endpoint file whose editor closed or died gives no upstream at all (that port may have a new owner, which must not get the token), and `NOT_CONNECTED` then names how the editor ended and, from `inflight.json` or `last-crash.json`, the call it was running.
3. `http://127.0.0.1:3000/mcp`, when there is no project path or no endpoint file.

## Permanent single-tool surface

The single `unreal` gateway tool is **permanent**. There is no opt-out: the native `bEnableNativeGateway` project setting has been removed, and there is no legacy 23-tool direct listing to restore. The 23 canonical parent tools stay registered privately and are reachable only through `unreal.execute`.

| Caller | `tools/list` returns |
| --- | --- |
| every client on this machine | only `{ "unreal" }` |
| an app signed in through [remote access](remote-access.md) | `unreal`, and `unreal_look`: search, describe and execute, with execute restricted to capabilities whose effect is `read`, annotated `readOnlyHint` |

- **`unreal_look` is routed for any caller**, listed or not: it runs search, describe and execute like `unreal`, and refuses with `READ_ONLY_TOOL`, before anything is queued, `configure` and an execute of a capability whose effect is not `read`.
- **The annotation is no confirmation guarantee.** ChatGPT uses it to classify a tool: by default it asks the user to confirm a call of a tool without it (`unreal`) and runs `unreal_look` calls without asking. An approval the user let ChatGPT remember for the conversation, or an app or workspace policy, can let `unreal` calls run without a prompt.
- **`notifications/tools/list_changed`** is announced once by the proxy, when the editor's real listing replaces the placeholder or cached one it started with.
- **`initialize` returns the `instructions` text** the native server reads from `Resources/MCP/server-info.json` (plus the project's **Server Instructions**); the proxy hands it on and adds one line about itself. It names every area the catalogue covers, then the search -> describe -> execute procedure and how to recover from a guided error, within 2,048 characters with the line the proxy adds: a client may cut a longer text without saying so.

### A call to any other name

A `tools/call` whose name is neither `unreal` nor `unreal_look` is **not routed**. It returns a bounded, copy-paste-executable `DIRECT_TOOL_CALL_REMOVED` receipt instead of executing. The receipt carries a `nextCall` that drills exactly one level, never a full schema dump:

| Called | `nextCall` |
| --- | --- |
| unknown tool name | `{ "operation": "search" }` |
| known tool, no action supplied | `{ "operation": "describe", "tool": "<tool>" }` |
| known tool with an action | `{ "operation": "execute", "tool": "<tool>", "action": "<action>", "params": { ... } }` |

Re-running the `nextCall` through the `unreal` tool completes the migration. The receipt is built in `McpNativeGatewayDirectCallMigration.cpp` and sent from `McpNativeTransportGateway.cpp`.

## Progressive gateway discovery

Discovery is **never a full schema dump**. `describe` drills down one level per call, and `perActionSchemas: false` marks the `{ tool }` summary alone (no other reply carries the field):

1. `describe {}` -> the 12 intent families, then the domains; `{ intent }` -> that family's capabilities; `{ domain }` -> its families; `{ domain?, family }` -> its capabilities.
2. `describe { tool }` -> tool summary + its action names (all of them unless `limit` is sent, no `inputSchema` body), plus a `browse` call: `search` filtered to that tool, whose rows carry per-action summaries.
3. `describe { capability }` or `{ tool, action }` -> the exact contract of that capability: only the parameters the action declares, never a parent-tool union.
4. `describe { ..., param }` -> exactly one parameter's full schema.

**`search` returns rows without `inputSchema` bodies.** A row is what the next call needs; `describe` answers the rest (`McpSearchRow` in `Private/MCP/Gateway/McpNativeGatewayCatalog.cpp`):

| In a row | When |
| --- | --- |
| `capability`, a one-line `summary`, `effect` and the `nextCall` | always |
| `policy` | only when the call needs consent |
| `runnable: false` and `availability` | only when the capability does not run here |
| `signature` and `executeCall`, so describe may be skipped | only on a clear first hit that needs no consent |

**A first row that does not clearly answer the request** has the reply open with `noClearMatch` instead: the rows are only the nearest, and what to try when none of them does the job.

**Its envelope** says how it ranked (`ranking`: `lexical` until the dense encoder has loaded, then `hybrid`), pages with `nextCursor`, ranks the caller's whole task when `goal` is sent (`forGoal`), and lists this project's saved recipes that fit (`recipes`: on an unfiltered first page, for a caller that may read the project).

**Why a capability may not run here**, as `availability` says it. An engine version is never the reason: no record is gated by one (a summary may still say which engines have a feature).

| `status` | `reasons` | What is missing | `execute` refuses it with |
| --- | --- | --- | --- |
| `disabled` | `parent_tool_disabled` | its parent tool was switched off; the row's `nextCall` switches it on | `TOOL_DISABLED` |
| `switched_off` | `switched_off` | an opt-in integration is off (`switchedOff`, `howToTurnOn`) | `SWITCHED_OFF` |
| `unavailable` | `not_compiled` | a feature its `availability.compiled` lists was left out of this build (`missingFeature`) | `FEATURE_UNAVAILABLE` |
| `unavailable` | `engine_role` | nothing on the running engine plays a role it needs (`missingRole`, `missingRoleWhy`). A handler that reaches the engine only by reflection lists its roles in `availability.roles`: ids from `Resources/EngineRoles/*.json`, or a table's domain | `FEATURE_UNAVAILABLE` |

`inspect` `describe_engine_roles` lists every role and what plays it here.

**An invalid `search` or `describe` call** returns a structured, **guided error** with an executable `nextCall` payload, and closest-match `suggestions` where a name was not recognised (a missing action, a bad cursor or an unknown grammar carries the `nextCall` alone; a catalog that failed to load carries neither).

Discovery is served from the generated capability store (`Private/MCP/Gateway/McpNativeGatewayCapabilityStore.cpp` over the `Private/MCP/Generated/` shards, generated from the capability records). The whole of it, from a client's side: [Gateway client guide](gateway-client-guide.md#discovery-is-progressive-never-a-schema-dump).

## Protocol version negotiation

The native transport implements full negotiation. Supported versions, in `Private/MCP/Transport/McpNativeTransportPrivate.h` (`McpSupportedProtocolVersions`):

- `2025-11-25` (latest)
- `2025-06-18`
- `2025-03-26`

| Sent | Answered |
| --- | --- |
| `initialize` with a version both sides support | the highest one mutually supported |
| `initialize` with an unknown, well-formed one, or a legacy one (`2024-11-05`, `2024-10-07`) | `2025-11-25`, the latest (`McpLatestProtocolVersion()`) |
| a later request **without** an `MCP-Protocol-Version` header | taken as it is: the transport keeps no version per session and has no default to fall back on, so it is **NOT rejected** and **no HTTP 400 is returned for an absent header** |
| a later request whose header is **present but unsupported** (or malformed) | HTTP 400, sent through `SendAndClose(ClientSocket, 400, ...)` |

The proxy answers `initialize` itself with the same three versions and the same rule. The header is judged on every post-initialize request by `FMcpNativeTransport::GuardProtocolVersionHeader()`.

### `server/discover` (2026-07-28 discovery)

The native transport answers `server/discover` without a session, handshake or `MCP-Protocol-Version` header (the capability-token check still applies):

| Field | Value |
| --- | --- |
| `resultType` | `"complete"` |
| `supportedVersions` | `["2026-07-28"]`: the version a request names in its `_meta`; `initialize` negotiates the older ones |
| `capabilities`, `instructions` | the same as `initialize`; `capabilities.extensions` also lists `io.modelcontextprotocol/tasks` |
| `_meta["io.modelcontextprotocol/serverInfo"]` | the server identity |
| `ttlMs`, `cacheScope` | `3600000`, `"public"`: how long a client may keep it |

Through the proxy, a `server/discover` sent while the editor is down fails, and a client that probes with it falls back to `initialize`.

### 2026-07-28 requests

The native transport serves a request whose `params._meta["io.modelcontextprotocol/protocolVersion"]` is `2026-07-28` with no `initialize` and no session; its client capabilities ride in the same `_meta`. The proxy sends such a request on its own, outside its session, with the headers below filled from the body.

- **Headers that match the body.** It requires `MCP-Protocol-Version`, `Mcp-Method` and (for `tools/call`, `resources/read`, `prompts/get`, `tasks/get`, `tasks/update` and `tasks/cancel`) `Mcp-Name` (HTTP 400, `-32020`; a `=?base64?…?=` name is decoded first). An unsupported version is answered with HTTP 400, `-32022` and the supported list.
- **Stamped results.** Every result carries `resultType`, and listings and reads carry `ttlMs`/`cacheScope`.
- **Methods it no longer has.** HTTP 404 `-32601` answers `ping`, `logging/setLevel`, `initialize` and any unknown method.
- **Consent through the client.** A call that needs a grant and has none answers `resultType: "input_required"` with a yes/no form elicitation and a signed `requestState` when the client declared `elicitation`; the retry with the user's yes runs once.
- **Tasks.** With the `io.modelcontextprotocol/tasks` extension declared, a call still open near the client's time limit answers a task handle (`resultType: "task"`). `tasks/get` carries the result once it has ended, `tasks/cancel` acknowledges and leaves a task whose running step cannot be interrupted working, and `tasks/update` is refused (no task waits for input). See [Task support](#task-support).

Older clients keep `initialize`, sessions and describe's `consentGrant` unchanged. `2026-07-28` is not an `initialize` version, so `McpSupportedProtocolVersions` still ends the negotiable set at `2025-11-25`.

## Cancellation

`notifications/cancelled` is implemented on the native `/mcp` transport, and the proxy relays it on its session. It maps to the queued operation and, once cancelled, a late response for that operation is suppressed (the SSE socket closes without a result).

| The operation | What a cancel does |
| --- | --- |
| is still queued | it is dropped before it runs |
| registered a way to stop (`RegisterAutomationRequestCancellation`): `package_project` and its cook, `run_ubt`, lighting and HLOD builds, a Movie Render Queue render, a take recording, the wait for a media player to open and for a replay to seek, frame-budget and budget-allocation measurements, write-contract mining, a sim cache recording, a lane-agent verification | it is stopped |
| is a destruction collapse test | only the watch ends: the piece it took out is already released and the collapse keeps simulating |
| is any other in-flight editor operation | it cannot be interrupted, so it runs to completion and only its late response is suppressed |

The behavior is **session-scoped and bounded**:

- Cancellation correlates only to the caller's in-flight request, keyed by the client JSON-RPC id and the owning session id, so one session cannot cancel another.
- The cancel-marker maps are capped (`MaxCancelledMarkers`) with oldest-first eviction, so they cannot grow without limit.
- A client-supplied `_meta.progressToken` is captured and echoed verbatim (type-preserving) in `notifications/progress`.

2026-07-28 has no client notifications over HTTP (closing a call's stream is what cancels it), so the proxy does not relay a cancel for a modern call; that call runs to the end.

Not covered by an automated test; verified against a live editor.

## Progress tokens

A client-supplied `_meta.progressToken` is preserved and echoed verbatim (type-preserving) in the corresponding notification, never rewritten. A call sent without one still receives `notifications/progress` (the 8-second pings of an open call among them), carrying as the token an id the plugin made for the call (a GUID, not the JSON-RPC id); send a `progressToken` to correlate them.

## Task support

A long call becomes a task in one of three ways, and every way reads back the same store (`MCP/Tasks/McpTaskStore`):

| Client | How a call becomes a task | How it is read and stopped |
| --- | --- | --- |
| **Any** | a `tools/call` still open at 27 s answers a success receipt whose `task.state` is `running` or `queued`; the work goes on | `manage_tools get_task_result` (`waitSeconds`, up to 25, holds the answer until the task ends) / `cancel_task` |
| **2025-11-25 session** | `initialize` advertises `capabilities.tasks { list, cancel, requests.tools.call }` and the `unreal` tool carries `execution.taskSupport: "optional"`. A `tools/call` with `params.task` answers `CreateTaskResult` (`{ task }`) | `tasks/get`, `tasks/result` (held open as an SSE stream until the task ends, then the call's own result with `_meta["io.modelcontextprotocol/related-task"]`), `tasks/list` and `tasks/cancel` follow the spec. A tool result with `isError` reports `failed`; `tasks/cancel` on an ended task answers `-32602` |
| **2026-07-28 with the tasks extension** | a call still open near the client's time limit answers a task handle | `tasks/get` and `tasks/cancel`: [see above](#2026-07-28-requests) |

**Whose they are.** Tasks are bound to the principal that sent the call: another principal's id answers not found. Each principal keeps up to 32 tasks: a new one drops that principal's oldest ended task, never another principal's and never one still working, so a principal with more than 32 still working keeps them all until they end.

**They outlive a crash.** Each task is written to `Saved/MCP/Tasks/<id>.json` before its handle is answered. A task the editor was still running when it closed or crashed reads back after the restart as `failed` (`-32603`, "The editor closed while this task was still running…"); a finished one still answers its result. No `ttl` is promised (`null`): tasks are kept by count.

**Cancel is honest.**

- A call still queued is dropped: the queue checks and drops it under one lock, so a call that starts at that moment is treated as running work instead.
- Work that registered a way to stop is stopped and reports `cancelled`.
- A step that cannot be interrupted is never reported stopped. `cancel_task` and the extension leave it `working` with a status message saying so; 2025-11-25, whose `tasks/cancel` must end the task, marks it `cancelled` with a message saying Unreal finishes the step, and keeps what it did.

## Gateway manifest generation

The neutral gateway manifest is generated from `src/tools/catalog/capabilities/generated/parent-tool-definitions.generated.ts` into `src/gateway/gateway-manifest.generated.json` (read by the parameter audit, `tests/parameter-audit-context.mjs`).

The manifest, like the TypeScript registry files it is built from, is not tracked in git: `npm install` runs `npm run generate`, which writes both. Run:

```bash
npm run generate                                                         # registry, then manifest
node --loader ts-node/esm scripts/generate-gateway-manifest.ts --check  # CI gate: fail on drift
```

The `manifest:check` npm script wraps the `--check` form. Never hand-edit the generated artifacts.

## Version sources

The canonical version is `package.json` (`version`); `npm version` rewrites it together with `package-lock.json`. `tests/unit/version-consistency.test.ts` asserts these sources agree:

- `package.json` (`version`) and `package-lock.json` (`version`)
- `server.json` (`version` and the npm package `version`)
- every `plugins/EngineWire*/EngineWire*.uplugin` (`VersionName`, and the numeric `Version` in step with it): EngineWire, its bridge plugins and EngineWireRuntime

The proxy reports its version from `package.json` at runtime and the native server from the `.uplugin` `VersionName`, so neither carries a copy.

> **Removed:** the experimental `UnrealAgent` in-editor OpenCode ACP panel has been removed. External consumers that previously drove OpenCode over ACP through the editor panel must now target the native `/mcp` `unreal` gateway endpoint (or the stdio proxy in front of it) instead.

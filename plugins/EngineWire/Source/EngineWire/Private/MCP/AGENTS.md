# NATIVE MCP

Direct plugin MCP implementation for Streamable HTTP/SSE at `/mcp`. This subtree owns protocol metadata, sessions, dynamic tool visibility, and translation into the bridge subsystem; it does not own editor action implementations.

## STRUCTURE
| Area | Responsibility |
|------|----------------|
| `DynamicTools/` (5) | Enabled state, categories, protected tools |
| `Tasks/` (5) | `McpTaskStore` (its files on disk in `McpTaskStoreDisk.cpp`): calls that became tasks, bound to their principal, up to 32 per principal (never one still working) kept on disk (`Saved/MCP/Tasks`) so a restart reports a running one lost; `McpTaskWire`: the task's wire shapes for 2025-11-25 and the 2026-07-28 extension |
| `Execute/` (25, at cap; `Request/` 15) | Native execute pipeline: request parse, folded pins, vector-shape coercion and schema validation, output projection, receipts, result pages (`McpNativeResultPages`); `Execute/Request/McpNativeGatewayLoopGuard` refuses a call that failed the same way three times in a row (REPEATED_FAILURE); `Execute/Request/McpNativeGatewayStringLimits` holds every input string and key to its `maxLength` or the 1023 an FName holds, boundary interiors included (an FName past that asserts and closes the editor); `Execute/Request/McpExecuteContractOptions` parses `options.expect`/`require` (judged by `Domains/Debug/Contracts/McpContracts`: require before the handler, expect in the reply funnel); `Execute/Request/McpExecuteAggregate` applies `options.aggregate` where the receipt is built (the pending connection carries it to completion); `Execute/Request/McpExecuteSelect` trims the published data by `options.select`/`omit` after the output contract passes, and keeps the undo block |
| `Gateway/` (23; `Search/` 6) | The gateway: catalog, capability store, describe, search, guidance, folding (`McpNativeGatewayFolding`: legacy pairs, pins, `dispatchBy`); `Gateway/Search/McpSearchCamelCase` reads an engine name the same typed whole or spaced: the query is split at its CamelCase boundaries before lower-casing ("GameplayEffect" -> "gameplay effect"), and a topic or summary that spells a name whole ('PlayerController') holds each word of the query span it joins; `Gateway/Search/McpSearchTypos` reads a query word no record carries as the nearest catalog word (`corrected` in the reply); `Gateway/Search/McpSearchIntent` holds the read/delete intent words and ties a lead verb that is a whole action ("move the crate") to its object |
| `Generated/` (24) | **ALL GENERATED** capability shards (`npm run registry:generate`). Never hand-edit |
| `Primitives/` (8) | Prompts (catalog, playbooks, rendering), completions, resource revision |
| `Protocol/` (12) | JSON-RPC parse/build helpers, MCP tool-result envelopes, and the 2026-07-28 request pieces (`McpModernRequest`, `McpModernConsent`); no transport members |
| `Registry/` (5) | Canonical-name gate, `FMcpToolDefinition` (name/description/category), `McpSchemaBuilder`, cached schemas |
| `RemoteAccess/` (10; `Net/` 12, `OAuth/` 21, `Tunnel/` 13) | Cloud AI apps (`docs/remote-access.md`): the remote door (`McpRemoteDoor`, a second loopback port; every request on it is `McpRemoteDoor::IsRemoteRequest` and ends with one `LogMcpRemoteAccess` line, `McpRemoteDoorScope.cpp`), its router (OAuth endpoints, Bearer admission, Host check), the config from `UEngineWireRemoteAccessSettings`, the owner tools on `manage_tools` (`McpRemoteTools`); `OAuth/` the authorization server (grants in `Saved/MCP/remote-access.json`, secrets stored as SHA-256, CIMD/DCR clients, private_key_jwt); `Net/` its HTTP, outbound TLS fetch, crypto and JWS; `Tunnel/` the built-in OpenTunnel client (TLS ends in the editor) |
| `Resources/` (8) | `ue://` resource catalog and readers |
| `Tools/` (1) | `McpGeneratedParentRegistry.cpp`: **GENERATED** from the capability records; registers one `FMcpToolDefinition` per parent |
| `Transport/` (21) | `FMcpNativeTransport` itself: bind/listen, the run loop, HTTP parsing and replies, sessions and their principals (admitted by `McpNativeSessionAdmission`), the keepalive thread (`McpNativeTransportKeepalive.cpp`), cleanup, shutdown. Every file defining its members lives here or in `Methods/` |
| `Transport/Methods/` (15) | The JSON-RPC methods and streams it answers: initialize and discovery, tools/call through the gateway (`McpNativeTransportGateway`, `...GatewayExecute`, `...GatewayStream`, `...PendingRequests`), local tool calls, primitives, cancellation, notification streams, the 2026-07-28 path (`McpNativeTransportModern.cpp`) and subscriptions (`McpNativeTransportListen.cpp`) |

## CANONICAL SURFACE
`FMcpToolRegistry::Register()` accepts exactly these 23 names:

```text
manage_tools, manage_asset, manage_blueprint, control_actor, control_editor, manage_level
build_environment, animation_physics, system_control, manage_sequence, inspect
manage_audio, manage_geometry, manage_effect, manage_gas, manage_character, manage_combat
manage_ai, manage_inventory, manage_interaction, manage_networking, manage_level_structure, manage_pcg
```

- Registration is generated (`Tools/McpGeneratedParentRegistry.cpp`); `Registry/McpToolRegistry.cpp` accepts only canonical names and ignores duplicates.
- Adding a canonical registrar entry alone cannot expose a new parent tool. Update the canonical gate deliberately (the records generate both the TypeScript definitions and the native shards), and justify context growth.
- `tools/list` filters accepted registry entries by dynamic enabled state; `tools/call` enforces the same state before dispatch.

## TOOL DEFINITIONS
- `FMcpToolDefinition` is pure data (name, description, category); every tool dispatches on its own name and the handler reads the concrete action from `action`.
- Execute mirrors `action` into `subAction` for handlers that still read the older field. Do not spread additional alias normalization.
- `manage_tools` is intercepted locally and returns a one-shot response; other tool calls queue through `UEngineWireSubsystem` and complete over SSE.

## DYNAMIC TOOLS
- Startup enables all accepted tools when `bLoadAllToolsOnStart` is true; otherwise it enables the `core` category.
- `manage_tools` and `inspect` are protected tools. The `core` category cannot be disabled.
- `DynamicTools` owns the internal tool visibility state (enabled tools/categories) consumed by `unreal.execute`. The public `tools/list` is permanently a single static `unreal` tool, so visibility never changes its shape: `OnToolsListChanged()` returns early and `notifications/tools/list_changed` is suppressed. Preserve locking around tool/category state and cached registry schemas. There is no setting for a 23-tool direct listing: the gateway is the only surface.

## TRANSPORT LIFECYCLE
- `POST /mcp` handles JSON-RPC; `GET /mcp` opens the persistent notification SSE stream; `DELETE /mcp` terminates a session and its streams.
- `initialize` must carry an id and returns `Mcp-Session-Id`. All later requests and notification streams require a valid session header.
- Client notifications receive HTTP 202 after validation. `tools/call` owns its socket until the streamed result completes.
- Return JSON-RPC errors through `McpJsonRpc` and tool outcomes through MCP `content[]` plus `isError`; never leak raw handler JSON as the top-level response.
- Do not block socket threads on Unreal work. Shutdown intentionally pumps game-thread tasks while draining active connections and async writes.
- **Long calls answer before the client gives up**. The keepalive thread (`McpNativeTransportKeepalive.cpp`, never the game thread) pings every open `tools/call` after 8 s of silence with `EngineWire::DescribeEditorWork` (the handler in flight, its running time and last progress, the shader queue) and at 27 s writes a success receipt whose `task.state` is `running` or `queued`; the work goes on, and `bAnsweredRunning` keeps the entry until its completion settles the idempotency slot. `AnswerStillRunning` notes the task in `TaskResults` (with the sender's principal; written to disk) BEFORE it writes the answer, `CompletePendingRequest` stores the compacted reply as its outcome and settles held `tasks/result` streams, and `TryHandleLocalToolCall` answers `get_task_result` / `cancel_task` from that store (queued / running with live progress / done / cancelled / lost), only to the same principal. Cancel (`CancelTask`, `Methods/McpNativeTransportTasks.cpp`) stops a queued call or work with a registered cancellation and calls `CancelAutomationRequest` only after the reply is written; an answered call with a registered cancellation is not cut off at `MaxLifetimeSeconds`. Nothing on that thread may take `AutomationRequestExecutionMutex` (a running handler holds it): no `CancelAutomationRequest` there. A handler that reports progress (`SendProgressUpdate`) is what makes these replies say how far it has got.

## SECURITY
- Empty/`localhost` listen hosts normalize to loopback. A disallowed non-loopback host falls back to `127.0.0.1`.
- **Loopback only**: the native transport refuses every non-loopback bind (`SECURITY: refusing to bind native MCP to non-loopback` in `Transport/McpNativeTransportLifecycle.cpp`): it is plain HTTP, so a token sent over a network is readable by anyone on the path. A remote client comes in through an SSH tunnel or a TLS proxy that forwards to loopback.
- **Remote apps** (`RemoteAccess/`): their principals carry `bRemote`; they are never `admin`, never run Python, create/edit/remove C++ or compile code (run_ubt, package_project, the LiveCoding and Module console commands) (`REMOTE_NOT_PERMITTED`), are listed `unreal_look` beside `unreal`, and hold at most half the sessions and notification streams (`McpSessionAdmission::Decide` in `Transport/McpNativeSessionAdmission.cpp`, `RemoteStreamsFullLocked`).
- When capability auth is enabled, require `X-MCP-Capability-Token` before method dispatch. Each request re-resolves its token: a session's stored principal is refreshed when the identity matches (`VerifySessionPrincipal`), so a narrowed or rotated token takes effect on the next call. Loopback-ness is the listener's (`McpSetNativeListenerLoopback`), never the peer address.
- `configure` runs the pre-queue gate as `manage_tools` with its action as `subAction`; a search lists recipes only for Read in this project (`CheckProject`); a page cursor's continuation re-checks project and paths.
- **Constant-time token checks**: `McpConstantTimeTokenEquals` (`Private/Foundation/McpSecureTokenCompare.h`) compares the token with no data-dependent early exit, so timing never leaks how much of a token matched.
- **Session-scoped bounded cancellation**: `notifications/cancelled` correlates only to the caller's in-flight request, keyed by the client JSON-RPC id and the owning session id, so one session cannot cancel another. The cancel-marker maps (`CancelledInternalRequestIds` + `CancelledMarkerOrder`) are capped by `MaxCancelledMarkers` with oldest-first eviction, and a late response for a cancelled request is suppressed (the SSE socket closes without a result). See `Transport/Methods/McpNativeTransportCancellation.cpp`.
- Browser Origin/CORS access is allowed only under capability-token protection; preserve origin rejection and preflight behavior.
- Keep request-size limits, session expiry, method/path checks, write serialization, and socket ownership accounting intact.

## PROTOCOL VERSION NEGOTIATION (intentional legacy asymmetry)
The native transport supports **exactly the three modern MCP versions**:
`2025-11-25` (latest), `2025-06-18`, and `2025-03-26` (see `McpSupportedProtocolVersions` in `Transport/McpNativeTransportPrivate.h`). At `initialize` it echoes the highest mutually supported version, or the latest for an unknown well-formed request. A post-initialize request that omits the `MCP-Protocol-Version` header is accepted; only a present-but-unsupported value is refused (HTTP 400).

- **`2026-07-28` is served per request, beside them** (`Transport/Methods/McpNativeTransportModern.cpp`; it stays out of `McpSupportedProtocolVersions`, which is the initialize set). A request whose `_meta` names it skips initialize and sessions: `HandleModernRequest` checks the version (`-32022`, HTTP 400), the `MCP-Protocol-Version`/`Mcp-Method`/`Mcp-Name` headers against the body (`-32020`, HTTP 400, base64 sentinel decoded), then serves it on one implicit session per principal (salted id, never sent) so the rate limits, pending-call caps and principal checks apply unchanged. `McpModern::FScope` marks the transport thread for the synchronous part: `SendHttpResponse` stamps `resultType` and the `ttlMs`/`cacheScope` hints, `StreamToolCall` copies `bModern`/`bTasks` onto the connection for the streamed result. Unknown methods (ping, logging/setLevel, initialize included) answer 404 `-32601`.
- **Consent through the client** (`Protocol/McpModernConsent.cpp`): when the gate refuses only for a missing grant and the client declared form elicitation, the call answers `input_required` with a yes/no form and an HMAC-signed `requestState` (per-run key, principal, `McpCanonicalFingerprint` of the call, 10-minute expiry, nonce). A verified yes becomes the grant describe would mint, its nonce single-use through `FMcpConsentLedger`; a no refuses without the describe nextCall. An unattended editor (`-unattended`) never asks (`Transport/Methods/McpNativeTransportModern.cpp` clears the form flag): the call is refused with the describe nextCall, as for a client without forms.
- **Subscriptions** (`Transport/Methods/McpNativeTransportListen.cpp`, the same wire shapes as the TypeScript SDK): `subscriptions/listen` validates the filter (`-32602`), gates each `resourceSubscriptions` URI with `McpAuthorizePrimitiveRead` as a read would be, takes a notification-stream slot (`-32603` "Subscription limit reached" in band, never 429), and parks the socket as an SSE answer: `notifications/subscriptions/acknowledged` first (only resource subscriptions are honored: no list ever changes), then `notifications/resources/updated` for `ue://changes`, each stamped with `_meta["io.modelcontextprotocol/subscriptionId"]` = the listen id. Earlier versions send `resources/subscribe` (`ChangesSubscribedSessions`, guarded by `LogEventSubscriptionsMutex`) and hear on their GET stream. `SweepChangeNotifications` runs on the keepalive thread each second, comparing each stream's `ChangesSeq` with `McpChangeJournal::LatestSeq()`; shutdown writes each listen's `resultType: "complete"` result before closing it. `resources.subscribe` is advertised for both eras.
- **Tasks** (`Transport/Methods/McpNativeTransportTasks.cpp`, `...TaskWaiters.cpp`): with `io.modelcontextprotocol/tasks` declared, a call still open at 27 s answers a `resultType: "task"` handle; `tasks/get` reads `TaskResults` (the stored tool result once done), `tasks/cancel` acks and stops what can stop, `tasks/update` refuses (no task waits for input). 2025-11-25 sessions get `capabilities.tasks`, `execution.taskSupport: "optional"`, `params.task` (a handle at once), `tasks/get`, `tasks/result` (held open until the task ends, pinged by the keepalive thread), `tasks/list` and `tasks/cancel`.
- **The stdio proxy** (`src/proxy/native-proxy.ts`, the npm package) answers `initialize` itself with the same three versions, relays session requests on its own upstream session, and sends a `2026-07-28` request sessionless with the `MCP-Protocol-Version`/`Mcp-Method`/`Mcp-Name` headers `HandleModernRequest` checks. A client pinned to a legacy version (`2024-11-05`, `2024-10-07`) is answered with `2025-11-25`.

## GATEWAY DISCOVERY
The native surface permanently exposes the single `unreal` tool; it is the only gateway (the npm package relays to it). `describe` drills one level per call and never dumps the catalog:
- `describe {}` -> the domains, `{ domain }` -> its families, `{ domain?, family }` -> its capabilities (`McpNativeGatewayDescribeOverview.cpp`; 50 rows unless `limit` is sent).
- `describe { tool }` -> the parent summary: every action name unless `limit` is sent, and a `browse` call (search filtered to the tool).
- `describe { capability }` or `{ tool, action }` -> that capability's exact contract (`perActionSchemas` true: only the parameters it declares). `{ ..., param }` -> one parameter's schema (`scope: "parameter"`).
- `search` rows are built by `McpSearchRow` in `McpNativeGatewayCatalog.cpp`; the envelope echoes `filters` and `maxBytes`, pages with `c:<offset>` cursors and reports clamped integers as `coercions`. An unfiltered first page also lists the saved recipes the request names under `recipes`, for a session whose principal holds Read (project data: Write does not imply Read) and may reach this project (`McpRecipes::SearchRows`, Domains/Scripts: files and JSON only, since search answers on the socket thread). The query is cut to 512 characters before matching (the eval ranker mirrors it).

Every view is sourced from the generated capability store (`McpNativeGatewayCapabilityStore.cpp` over the `Generated/` shards), generated from the TypeScript records.

## VALIDATION
```bash
npm run registry:check   # generated shards and parent registry match the records
npm run test:params
```

- Source contracts under `tests/unit/plugin/` read the C++ as text; behaviour is checked live through the `unreal` tool.
- Folded families: `McpNativeGatewayValidation.cpp` applies `McpApplyFoldedPins` before defaults and schema validation and `McpResolveDispatchAction` after them; `FindByParentAction` falls back to any legacy pair, so every former name still resolves. An alias a member declared rides on that member's pair (`legacyIds[n].aliases`), and `McpRequestedLegacyAction` names the pair for a call by it, so it runs that variant. A consent grant may name the capability by its canonical id, an alias, or a folded `tool.action` pair (`FMcpCapabilityDemand::ConsentNames`).

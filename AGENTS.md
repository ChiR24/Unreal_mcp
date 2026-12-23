# PROJECT KNOWLEDGE BASE

MCP tooling for Unreal Engine 5.0-5.9. Server package version `0.6.1-beta-c`; plugin version `0.6.1-beta-c` (`EngineWire.uplugin`, and every plugin released beside it carries the same). The plugin does all the work and serves MCP itself at `/mcp`; the npm package is a stdio proxy in front of it, plus the capability records every contract is generated from.

Area-specific guidance lives in nested `AGENTS.md` files (see **AREA GUIDES** below). This root file is the workspace-wide view; do not duplicate their detail here.

## STRUCTURE
```
./
|-- src/                         # NodeNext ESM (strict): the stdio proxy + the contract records
|   |-- cli.ts constants.ts      # bin entry -> proxy/
|   |-- proxy/               (4) # stdio in front of the plugin's native /mcp (the whole runtime), the editor's endpoint files, doctor/init
|   |-- gateway/             (1) # the gateway manifest's types; the manifest itself is generated (untracked)
|   |-- services/            (1) # telemetry schema (a generator input)
|   |-- tools/                   # catalog/ (records = contracts, generated/), definitions/
|   `-- utils/                   # commands (console policy rules), config, logging, serialization, validation
|-- plugins/EngineWire/          # the editor plugin, editor-only UE: 19 modules in EngineWire.uplugin
|   |-- Source/EngineWire/{Public (37), Private/}   # the core: native MCP, WebSocket bridge, security, queue, handler table, most domains
|   |   Private/ (.cpp/.h, subfolders included, 2026-12-23): Core(158) Domains(2293 / 55 domains) Foundation(359) MCP(311) Safety(25) Transport(24) Tests(158) UI(5)
|   |-- Source/EngineWire<Pack>/  # domain packs: World, GameplayAI, Physics, Cinematics, Character, Rendering, Online, Infra (loaded in every project), PCG and OnlineSessions (only where their engine plugin is on)
|   |-- Source/EngineWireFab/     # Fab asset-store adapter module (optional)
|   |-- Source/EngineWireValidation/ # lint_blueprint's rules as a Data Validation validator
|   |-- Source/EngineWireModularRig/, EngineWireFullBodyIK/ # the Character pack's Control Rig and Full Body IK solvers
|   `-- Source/EngineWireASP/, EngineWireSpatial/, EngineWireClingo/, EngineWireManifold/ # answer set solver and spatial core, over vendored clingo and Manifold
|-- plugins/EngineWire<Name>/     # 16 bridge plugins, off by default: the actions that link one optional engine plugin (DMX, Groom, USD, ZoneGraph, Epic's MCP...)
|-- plugins/EngineWireRuntime/ # opt-in DeveloperTool plugin (never in Shipping): loopback reads of, and key presses in, a running Development/Test game, started with -EngineWireRuntime
|-- tests/                       # Vitest unit tests + custom MCP integration runner
|-- scripts/                     # generators, packaging, sync
|-- docs/                        # protocol, security, testing, gateway client guide, generated action reference
`-- .github/workflows/           # pinned CI, release, bump-version
```
There is no TypeScript gateway or action layer: search, describe, execute and configure run in the plugin, and the proxy only relays JSON-RPC. The TypeScript records are build-time input: they generate the plugin's `MCP/Generated/` shards and the gateway manifest.

**NAMING TRAPS — get these wrong and you edit the wrong layer:**
- `src/gateway/` holds the manifest's hand-written types and the generated manifest **data** (untracked); the routing engine is native (`.../Private/MCP/Gateway/`, `.../Private/MCP/Execute/`).
- The experimental in-editor assistant panel was removed from this tree in `c5caab21`; do not document or import it as a shipping surface.

## WHERE TO LOOK
| Task | Location | Notes |
|------|----------|-------|
| The stdio server | `src/cli.ts` -> `src/proxy/native-proxy.ts`, `src/proxy/endpoint.ts` | Relays to `UNREAL_MCP_URL` when set, else to the port the editor wrote in `<UE_PROJECT_PATH>/Saved/MCP/endpoint.json`, else `http://127.0.0.1:3000/mcp`: NOT_CONNECTED while the editor is down (naming the call it crashed in, from `inflight.json`/`last-crash.json`), a new upstream session after a restart, cached tool list, rate-limit waits retried, 2026-07-28 requests sent sessionless |
| The `doctor` / `init` commands | `src/cli.ts` -> `src/proxy/doctor.ts`, `src/proxy/init.ts` | One-shot terminal commands: Node, token source (never the value), the editor's initialize and versions; a client's MCP config shown, saved only with `--write` |
| Add/change a tool contract | `src/tools/catalog/capabilities/records/<parent>/` (the eight gameplay parents under `records/gameplay/`, the three world parents as files under `records/world/`) + `records/parent-metadata.ts` | **THE source of truth.** Every `*.generated.*` is an OUTPUT. See `src/tools/catalog/AGENTS.md` |
| Regenerate contract artifacts | `npm run generate` (registry, then gateway manifest; `npm install` runs it), then `registry:check` / `manifest:check` | Records -> generated defs + gateway manifest + native registry/shards + action reference doc. The TypeScript registry and the manifest are untracked; the native shards and the action reference are committed |
| Change gateway routing | `.../Private/MCP/Gateway/`, `.../Private/MCP/Execute/` | Native search/describe/execute/configure |
| Change capability auth (scopes/consent/paths/quota) | `.../Private/Foundation/McpCapabilityAuthorization.h` (predicates), `.../Private/Core/Security/` (composition) | The plugin is the sole authority |
| Change execute idempotency | `.../Private/Foundation/McpIdempotencyLedger.{h,cpp}` | Cap 4096 |
| Change Unreal request routing | `.../Private/Core/` | Queue, game-thread drain, the one handler table |
| Add Unreal bridge behavior | `.../Private/Domains/<Domain>/`, or a domain pack / bridge plugin | Reached from its parent in `Core/Subsystem/...HandlerRegistration.cpp`; a pack's actions through `Public/McpDomainPack.h` / `McpActionPack.h`, which the route asks first |
| Native MCP | `.../Private/MCP/` | Tool metadata is generated from the records; no hand-authored per-tool classes |
| Shared Unreal helpers | `.../Private/Foundation/` | Reflection, Blueprint, paths, responses |
| Fix UE save/load/delete crashes | `.../Private/Safety/` | Use the wrappers; preserve verification/cleanup |
| Change bridge sockets | `.../Private/Transport/` | Framing/TLS, connection auth, rate limits |
| Console command policy | `src/utils/commands/console-command-policy-rules.ts` -> `npm run headers:generate` | Generates `McpConsolePolicy.generated.h`; the plugin enforces it |
| Integration tests | `tests/integration.mjs`, `tests/mcp-tools/` (cases), `tests/test-runner.mjs` (harness) | Unreal-dependent |
| Version bump | Run the `bump-version.yml` workflow | Rewrites every version file (see NOTES); do not hand-bump |
| Plugin packaging | `node scripts/package-plugin.mjs <UE_ROOT> [out]` | Runs RunUAT BuildPlugin; fetches the OR-Tools libraries first (`npm run ortools:fetch`, pinned by SHA-256 in `scripts/fetch-ortools.mjs`) |

## CODE MAP
| Symbol | Type | Location | Role |
|--------|------|----------|------|
| `startNativeProxy()` | TS fn | `src/proxy/native-proxy.ts` | The stdio server: stdin JSON-RPC -> HTTP `/mcp`, replies and SSE notifications -> stdout |
| `readCapabilityToken()` | TS fn | `src/proxy/native-proxy.ts` | `MCP_AUTOMATION_CAPABILITY_TOKEN`, else `<UE_PROJECT_PATH>/Saved/MCP/capability-token`; never logged |
| `UEngineWireSubsystem` | C++ class | `.../Public/EngineWireSubsystem.h` (+ `Private/Core/Subsystem/`) | Request queue + `AutomationHandlers`, native MCP startup |
| `ProcessPendingAutomationRequests()` | C++ method | `.../Private/Core/Subsystem/...RequestQueue.cpp` | Game-thread queue drain (16/tick); every editor action passes here |
| `FMcpNativeTransport` | C++ class | `.../Private/MCP/Transport/McpNativeTransport.h` | Native `/mcp` HTTP/SSE JSON-RPC endpoint |

## CONVENTIONS
### Transport Surfaces
1. **Native MCP**: plugin HTTP/SSE under `Private/MCP/`; `GET /mcp` opens SSE, `POST /mcp` handles JSON-RPC, `DELETE /mcp` tears down sessions. Default port `3000` (`0` = a port of the project's own), on by default (`bEnableNativeMCP`); the editor writes the port it bound to `Saved/MCP/endpoint.json`. Permanently exposes the single `unreal` gateway tool to local clients (an app signed in through remote access also gets its read-only twin `unreal_look`); no mode flag, no 23-tool listing.
2. **stdio proxy** (`npx unreal-engine-mcp-server`): a client of (1); it answers `initialize` and `ping` itself and relays everything else.
3. **WebSocket bridge**: off unless **Always Listen** (`bAlwaysListen`) is on; then loopback `8090,8091`. Nothing in this repository is its client any more; removing it is a separate change, since every domain handler takes its socket type.
4. **Remote access** (`Private/MCP/RemoteAccess/`, `docs/remote-access.md`): off by default, and on only where it was switched on in the editor of that machine (`Saved/MCP/remote-access-switch.txt`), whatever the project's settings say; a second loopback port behind a tunnel for cloud AI apps.

### Security Boundaries
- Loopback-only by default. Non-loopback requires `bAllowNonLoopback` (plugin).
- **Fail-closed LAN posture**: the native MCP transport never binds non-loopback (it has no TLS, so a token would cross the network in clear text; remote clients use an SSH tunnel or a TLS proxy to loopback). Cloud AI apps come in through remote access (`Private/MCP/RemoteAccess/`, `docs/remote-access.md`): a second loopback port behind a tunnel, OAuth 2.1 or scoped Bearer tokens only, never the capability token, `admin`, Python or C++. The WebSocket bridge binds non-loopback only with `bAllowNonLoopback`, `bRequireCapabilityToken` and `bEnableTls`. A browser `Origin` the endpoint does not allow is refused.
- Capability-token auth: `X-MCP-Capability-Token` (native MCP) and `bridge_hello.capabilityToken` (WebSocket) when enabled. **On by default since 0.6.0-beta-a** (`bRequireCapabilityToken` default `true`; 0.5.30 and earlier shipped with it off): the plugin auto-generates a per-install token at `<ProjectRoot>/Saved/MCP/capability-token` (raw UTF-8, 64 lowercase hex chars, no trailing newline; C++ is the sole writer: the editor plugin, or EngineWire Runtime where no token exists yet, the proxy reads it on every request via `UE_PROJECT_PATH`, resolution order = env `MCP_AUTOMATION_CAPABILITY_TOKEN` → token file, fail-closed, never logged). Tokens are compared in **constant time** (`McpConstantTimeTokenEquals` in `plugins/EngineWire/Source/EngineWire/Private/Foundation/McpSecureTokenCompare.h`) on both transports, so comparison time never leaks how much of a token matched.
- Paths limited to `/Game`, `/Engine`, `/Script`, `/Temp`, `/Niagara` and the content mounts the editor has. A file the plugin opens on disk is resolved inside the project folder (`McpResolveProjectFilePath`), never under a content mount. Preserve `/Game/...` normalization; do not add code depending on unnormalized `/Content/...`. The `/Content` alias is mapped in ONE shared canonicalizer — route new path handling through it rather than re-implementing the alias.

### Capability Authorization (fail-closed, plugin is the sole authority)
Every automation request is gated **before it reaches the editor queue**.
- **Scopes** (`Public/McpCapabilityScopes.h`): `Read`/`Write`/`Destructive`/`Admin`. **Exact-set membership with an `Admin` wildcard — NOT rank-based. `Write` does NOT imply `Read`.** A capability that does not resolve in the canonical catalogue demands `Admin`, so an unknown action is refused by default.
- **Predicates vs composition**: pure, side-effect-free predicates live in `Private/Foundation/McpCapabilityAuthorization.h` (Foundation-only deps, shared by BOTH transports, reproducible in a no-editor test). Composition with the catalogue, console-command policy, and quota ledger happens one layer up in `Private/Core/Security/`. Do not make the predicate header reach into `Domains/` or `MCP/`.
- **Consent** modes `none` | `explicit` | `elevated`. Consent arrives as an `automation_request` **envelope sibling — never a handler param** — and is re-validated plugin-side. A grant is honoured only when it names *that* capability. Never infer consent from loopback, a prior call, idempotency, or preview. A plain write asks for none: it adds something or leaves an undo step that gives everything back. The writes that ask are listed with why in `tests/unit/capability-records/asking-writes.test.ts`; where one parameter alone can cost something (`overwrite`), `consentRaisedBy` asks for that call only.
- **Refusal codes**, in the gate's order (`Core/Security/McpPrequeueGate.cpp`): `SCOPE_NOT_GRANTED`, `CONSENT_REQUIRED` (a consent window, when one is open, stands in for the grant), `PROJECT_NOT_PERMITTED`, `PATH_NOT_PERMITTED` (paths, then path coverage), `COMMAND_BLOCKED`, `LEASE_HELD` (another caller's lease on what a write names), `CONSENT_REUSED` / `CONSENT_NOT_ISSUED` (the single-use nonce burns here), `QUOTA_EXCEEDED`, `AUTOMATION_QUEUE_FULL`. Before the gate, native execute refuses `REPEATED_FAILURE` (the same call failed three times within a minute, `MCP/Execute/Request/McpNativeGatewayLoopGuard.cpp`). Past the gate, the handlers that run code refuse a remote-access app `REMOTE_NOT_PERMITTED` themselves.
- **Path gating scans VALUES, not an allowlist of key names**, canonicalizing first so the gate sees the string the handler will resolve. The scan is depth- and node-bounded and reports `bTruncated` honestly — a truncated scan proves nothing, so it must fail closed. `CheckPathCoverage()` closes what value scanning structurally cannot see (folder/name joins, omitted optional path params that hit a server-side default, bare-relative values): a path-restricted principal running a mutating capability that declares a path parameter must present at least one provable in-prefix target from a scan that ran to completion, under a parameter the action that runs reads (a folded family's action reads only what it declares).
- **Scoped tokens** (`FMcpScopedCapabilityToken`) carry profile, scopes, allowed path prefixes, allowed projects, and per-minute request/tool-call quotas. A scoped token may list only `Read`/`Write`/`Destructive`, **never `Admin`**; a scoped token colliding with the legacy token wins (narrower). The secret is never emitted in a log, receipt, authority descriptor, principal identity, or evidence file.

### Execute Idempotency
- Principal-scoped ledger: `Private/Foundation/McpIdempotencyLedger.{h,cpp}` (cap **4096**). Default TTL 24h.
- The slot is `SHA-256(principal ∥ capabilityId ∥ key)` — the **raw idempotency key is never the map's key**, so it cannot reach a log line, the receipt ledger or an evidence file (the caller's own receipt echoes it as `idempotencyId`). Keep it that way.
- **A failure is never cached**: `abandon` deletes the entry so the key stays retryable, and a refusal (which never reaches `begin`) can never be replayed as a success.
- **Eviction only removes COMPLETED entries.** Evicting an in-flight entry would admit a concurrent duplicate as a second real mutation — the exact thing the ledger exists to prevent.
- A key replayed with a different request fingerprint is a `conflict` that discloses no prior receipt.
- Native execute stage order is normative (`MCP/Execute/McpNativeGatewayValidation.h`): resolve form/alias and check options -> read-only tool (`unreal_look` runs reads only) -> registry -> dynamic enabled state -> defaults -> exact per-action input schema -> string lengths (`maxLength`, else 959 characters: the 1023 an `FName` holds less room for the prefixes and suffixes a name takes, boundary interiors and keys included; a long-text param declares its own) -> availability (`SWITCHED_OFF`/`FEATURE_UNAVAILABLE`, then the editor state a change needs) -> a pinned `options.expectedCatalogRevision` (`INVALID_OPTIONS`/`STALE_STATE`); under an idempotency key the editor-state refusal is held until the key's earlier call has been looked up, so a stale pin is answered before it. Then the loop guard and the pre-queue gate. Nothing reaches the subsystem queue until every stage passes.

### UE Safety
- Do not call `UPackage::SavePackage()` directly. Use `McpSafeAssetSave`, `McpSafeLevelSave`, or `McpSafeLoadMap` wrappers.
- Blueprint component templates must be owned by SCS nodes: `SCS->CreateNode()`, then `SCS->AddNode()` for a root or the parent node's `AddChildNode()` for a child (`McpAddScsNode`).
- Do not introduce `ANY_PACKAGE`; use modern lookup (`nullptr` / project helper).
- Editor API work enters via the subsystem queue and runs on the game thread; unsafe save/GC/async-load states are deferred.

### TypeScript Standards
- Strict NodeNext TypeScript (`strict`, `noUnusedLocals/Parameters`, `noImplicitReturns`). No `as any`, `@ts-ignore`, or runtime `console.log`.
- stdout carries only JSON-RPC: logs go through `Logger` to stderr. CI runs `npx eslint . --max-warnings=0`: warnings fail CI.
- The package has no runtime dependencies and ships only the proxy's files (`package.json` `files`); keep it that way.

## TESTING
- **Unit (`npm run test:unit`)**: Vitest over `src/**/*.test.ts` + `tests/unit/**/*.test.ts`. No Unreal, no build. Record tests look records up through `tests/unit/support/capability-index.ts` and check schemas with `tests/unit/support/schema-validate.ts`; plugin contract tests read the C++ as text.
- **No mocks or fakes**: no fake upstream, mock connection or in-memory server. Behaviour is checked against the real editor.
- **Integration (`npm test`)**: `tests/integration.mjs` is the case list; the harness is `tests/test-runner.mjs`, which spawns `dist/cli.js` (the proxy) and needs a live editor serving `/mcp`. It auto-builds a stale `dist/`; a failed build aborts the run (`UNREAL_MCP_ALLOW_TS_FALLBACK=1` runs source instead).
- **Native automation tests** (`EngineWire.*` in the Session Frontend; in `Private/Tests/` and beside the code they test in `Core/`, `Domains/`, `Foundation/`, `MCP/` and the packs) need an editor; a play test kept by `options.expect` is also the Automation test `EngineWire.Generated.<id>`. A test runs a handler with `McpCaptureResponse(Id, [&] { ... }, false)` (`Core/Requests/McpResponseCaptureRegistry.h`), which gives back its reply instead of sending it; `Domains/GAS/McpGASEffectValuesTests.cpp` is a small example. They also run without a window: `UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests EngineWire.GAS; Quit" -unattended -nullrhi`.
- **Parameter audit (`npm run test:params`)**: static + strict + optional-strict. Every declared optional param needs a covering case, and no case may send an undeclared param or a removed action.
- **Expectation grammar**: split on `|` (or ` or `); first token is `success`/`error`/`timeout`. Narrow alternatives (`already exists`, `not found`) only on success-primary cases. Forbidden: `success|error`, or `timeout` after `error`.
- **CI order** (`.github/workflows/ci.yml`, on pushes and pull requests to `main` and `dev`; `lint` job): `npx eslint . --max-warnings=0` → `type-check` → `test:unit` → `registry:check` → `manifest:check` → `headers:check` → OR-Tools pins (`fetch-ortools.mjs all`, then `--check all`) → `tiers:check` → `caps:check` → `test:params` → `eval:check`. A separate `dependency-audit` job runs `npm audit --omit=dev --audit-level=moderate` (blocking) and a full-tree audit (informational). A matrix job (Node 20.19.x + 26.x) adds `build`. Two opt-in jobs, switched on by repository variables, need an engine: plugin packaging (`UNREAL_ENGINE_ROOT`) and the live integration suite on a self-hosted runner (`UNREAL_LIVE_TESTS`).
- **NOT in hosted CI**: `npm test` (needs a live editor), `native:check` and `lint:cpp`.

## ANTI-PATTERNS (THIS PROJECT)
- Rebuilding gateway logic in TypeScript: search, describe, execute and every check belong to the plugin. The proxy relays.
- Unvalidated external input: commands via the generated console policy, paths via the shared canonicalizer.
- LAN exposure by accident: no `0.0.0.0` / non-loopback without explicit opt-in and a capability token.
- Editing generated artifacts (`*.generated.*`, `capabilities/generated/`, plugin `MCP/Generated/`, `MCP/Tools/McpGeneratedParentRegistry.cpp`): edit the records, regenerate.
- A record param the C++ never reads, or a read param the record never declares: the strict gateway refuses undeclared params.
- AGENTS files in `dist/`, `build/`, `coverage/`, `tests/reports/`, `tmp/`, plugin `Binaries/`/`Intermediate/`.
- **Folder budget** (≤25 `.cpp`/`.h` files per folder under the core module's `Private/`, `source_structure.test.ts`; counted 2026-12-23): at 25 — `Core/Journal`, `Core/Security`, `Domains/AssetWorkflow/Operations`, `Domains/Audio/Acoustics`, `Domains/Audio/Soundscape`, `Domains/AudioAuthoring`, `Domains/Audio`, `Domains/BlueprintGraph/Code`, `Domains/Sequence/MovieRender`, `Domains/SystemControl`, `Domains/Texture`, `Foundation/BridgeHelpers/Blueprints`, `Foundation`, `MCP/Execute`, `Safety`, `Tests/Gateway`, `Tests/PathGate`; at 24 — `Domains/AssetWorkflow/EGraph`, `Domains/AssetWorkflow/Structs`, `Domains/Audio/Music`, `Domains/ControlActor`, `Domains/ControlEditor`, `Domains/Inspect`, `Domains/LevelStructure`, `Domains/Performance/Allocate`, `Domains/Sequence/Planner`, `Domains/Sequence`, `Foundation/BridgeHelpers/Security`, `Foundation/Datalog`, `MCP/Gateway/Search`, `MCP/Gateway`, `MCP/Generated`, `Tests`. Split into a subdirectory before adding.
- **Source-contract gates** (Vitest reads C++ text): 250 pure-line ceiling per file under `plugins/EngineWire/Source` (the bridge plugins beside it are not scanned); ≤25 files per folder; no split artifacts; every local `Mcp*` include resolves; no `UPackage::SavePackage`; constant-time token compare; no non-loopback bind without `bRequireCapabilityToken`; no browser-origin WS upgrade; `/Script` reflection targets refused; identity redaction on replies; no raw Python in logs.
- **Lint**: `no-explicit-any` and `no-console` are `error` for `src/**`; `scripts/` and `tests/` are exempt, and `logger.ts` is the sanctioned console sink.
- **Never `localeCompare`** for ordering: use `src/utils/serialization/ordering.ts` so generated shards agree byte-for-byte.
- **No knip / ts-prune** (evaluated 2026-09-19, rejected): integration cases load at run time and source-contract tests read files as text, so its findings are noise. Dead code is found by reading; `noUnusedLocals`/`noUnusedParameters` are on.

## UNIQUE STYLES
- 23 canonical parent tools hide their actions behind action enums; 795 records (242 of them folded families) keep 1,980 `{tool, action}` pairs callable.
- Dynamic tool management is native (`MCP/DynamicTools/`); `manage_tools` and `inspect` are protected, the `core` category is fixed.
- The plugin is responsibility-split: `Core` routes, `Domains` implement, `Foundation` shares primitives, `Safety` wraps hazardous editor ops, `Transport` owns sockets.
- Discovery is progressive and never dumps full schemas; invalid calls return `suggestions` plus an executable `nextCall`. A direct call to a canonical tool name returns a `DIRECT_TOOL_CALL_REMOVED` receipt whose `nextCall` re-runs it through `unreal`.
- Protocol versions: native `/mcp` and the proxy negotiate `2025-11-25`, `2025-06-18`, `2025-03-26` (a client asking for an older one is answered with `2025-11-25`, as the spec says); `2026-07-28` requests carry their own version and need no session.

## COMMANDS
```bash
npm run build              # clean + tsc to dist/
npm run dev                # ts-node-esm src/cli.ts (no build)
npm run lint               # CI runs `npx eslint . --max-warnings=0`
npm run type-check         # src + tests
npm run test:unit
npm test                   # integration, Unreal-dependent
npm run test:params
npm run generate           # registry:generate + manifest:generate (npm install runs it)
npm run registry:generate  # records -> generated TS, manifest inputs, native registry/shards, action reference
npm run registry:check
npm run manifest:check
npm run headers:generate    # console policy rules
npm run headers:check
npm run eval:check         # retrieval corpus over the native ranker's TS copy, own vitest config
npm run tiers:check        # module tier rules (add -- --engine <root> to tell plugin from engine modules)
npm run caps:check         # a cap that drops entries from a reply says how many it left out
npm run names:check        # a value has one name in every reply
npm run version:check      # every version file agrees
npm run ortools:fetch      # OR-Tools CP-SAT libraries for this platform (-- all for every one)
npm run native:check -- -EngineRoots <root>[,<root>]   # compile and headless-smoke the plugin against each engine root (Windows)
npm run automation:sync
npx vitest run tests/unit/<file>.test.ts
```

## NOTES
- **Version sources**: `package.json` (canonical) + `package-lock.json`, `server.json`, and the `VersionName` and `Version` of every `plugins/EngineWire*/EngineWire*.uplugin` (EngineWire's is read at runtime by the native server; the proxy reports package.json's; the bridge plugins ship beside it and carry the same, as EngineWireRuntime does, which the plugin archive leaves out). `bump-version.yml` rewrites all of them; `tests/unit/version-consistency.test.ts` asserts they agree.
- **External GitHub Actions** are pinned to full commit SHAs.
- Not instruction targets: `tests/reports/`, root `build/`, `tmp/`, `.cache/`, and build outputs.

## AREA GUIDES (read the closest one)
**TypeScript (records + proxy)**
- `src/tools/AGENTS.md` — the 23 canonical parents.
- `src/tools/catalog/AGENTS.md` — capability records (contract source of truth) + generation pipeline.
- `src/utils/AGENTS.md` — console policy rules, config, logging, ordering.

**Unreal plugin** (all under `plugins/EngineWire/`)
- `AGENTS.md` — plugin scope, cross-surface rules, packaging.
- `Source/EngineWire/Private/Core/AGENTS.md` — request queue, game-thread dispatch, the handler table.
- `.../Private/Domains/AGENTS.md` — 55 domain implementations + dispatch contract.
- `.../Private/Domains/BlueprintGraph/Behaviour/AGENTS.md` — `McpBlueprintBehaviour::Author`: gameplay logic written into Blueprint assets from recipe files.
- `.../Private/Foundation/AGENTS.md` — reflection, handler utils, shared primitives.
- `.../Private/Safety/AGENTS.md` — safe wrappers for hazardous editor operations.
- `.../Private/Transport/AGENTS.md` — sockets, TLS, capability-token auth, loopback gate.
- `.../Private/MCP/AGENTS.md` — native MCP registry/session/transport lifecycle.

**Other**
- `tests/AGENTS.md` — integration harness, expectation grammar, parameter audit.
- `tests/unit/plugin/AGENTS.md` — plugin source-contract gates.
- `.github/copilot-instructions.md` — workspace-wide architecture + critical constraints.

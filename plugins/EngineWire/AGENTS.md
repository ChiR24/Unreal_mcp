# MCP AUTOMATION BRIDGE PLUGIN

Editor-only UE 5.0-5.8 plugin. It owns the native `/mcp` HTTP/SSE server (the only gateway; the npm package is a stdio proxy in front of it), the WebSocket automation bridge, the delay-loaded Fab adapter module, a Data Validation module that runs lint_blueprint's rules, and a game features module. It is the sole authority on security. Version: the `VersionName` of `EngineWire.uplugin`, rewritten by the `bump-version.yml` workflow with the other version files.

## SCOPE MAP
| Area | Owner | Notes |
|------|-------|-------|
| Manifest/config/docs | plugin root | `.uplugin`, `Config/`, `README.md`, `CHANGELOG.md` |
| Module dependencies | `Source/EngineWire/EngineWire.Build.cs` | Optional-module detection; keep the compatibility macros |
| Fab adapter | `Source/EngineWireFab/` | Delay-loaded; compiles away when Fab/Megascans are absent |
| Lint validator | `Source/EngineWireValidation/` | lint_blueprint's rules as a Data Validation validator (Validate Assets, saves, commandlets); its own module because a validator UCLASS needs DataValidation at compile time; LoadingPhase None, loaded by EngineWire's startup only where DataValidation is on |
| Rig solvers | `Source/EngineWireModularRig/`, `Source/EngineWireFullBodyIK/` | The Character pack's two solvers whose code links an engine plugin: assemble_modular_rig's Control Rig half and compile_foot_lock's Full Body IK solve. LoadingPhase None, loaded by EngineWire's startup only where the ControlRig or IKRig module loads; each registers its solver in `Public/McpRigSolvers.h` (the shared skeleton and chain types, the requests and results), and the pack refuses the action while none is registered |
| Answer set solver | `Source/EngineWireASP/` | `Public/McpAsp.h` over clingo's C interface: a program in, answer sets (proven optimal or not) or the conflicting assumptions out, under a time budget; no clingo type leaves the module. EngineWire's own code, built with the engine's defaults (no exceptions or RTTI). Used by generate_dungeon, generate_scenario and audit_project |
| Spatial core | `Source/EngineWireSpatial/` | `Public/McpSpatialCore.h` over Manifold: booleans, fast winding numbers, topology checks, the repair to manifold. EngineWire's own code with the engine's default warnings; exceptions on, because Manifold throws: every public function catches them and reports an error, so none leaves the module |
| Vendored libraries | `Source/EngineWireClingo/`, `Source/EngineWireManifold/` | clingo 5.8.3 (Potassco, MIT) and Manifold v3.5.5 (Apache-2.0), built from their sources under `ThirdParty/` (what was changed from upstream is in each README). Upstream code only, built as upstream builds it: exceptions (and RTTI for clingo), non-unity, no PCH, the upstream code's shadow, undefined-macro and unreachable-code warnings off (`EngineWireVendoredModule` in `EngineWireClingo.Build.cs`). Those settings belong only here; no EngineWire code goes in these modules |
| Bridge plugins | `../EngineWire<Name>/` (DMX, LiveLink, NDisplay, Mutable, Flesh, GameFeatures, PlanarCut, ZoneGraph, USD, USDStage, EpicMcp) | Actions whose code links an engine plugin EngineWire.uplugin does not list. Each is a plugin of its own beside EngineWire, EnabledByDefault false, listing EngineWire and its engine plugin, so UBT never warns that EngineWire does not list it and a project that never uses the plugin never gets it. The L3 pack keeps an entry with `Bridge` set (`Public/McpActionPack.h`) that refuses `<NAME>_NOT_BUILT` while the bridge is off; enable_plugin and disable_plugin switch the bridge with its plugin. Never name such a plugin in EngineWire.uplugin with "Enabled": false: the plugin manager ignores that flag and enables it at run time where the target receipt lists it as built. `npm run tiers:check -- --engine <root>` applies UBT's rule. |
| Public API/settings | `Source/EngineWire/Public/` | Subsystem, settings, connection manager, queue fairness |
| Core | `Private/Core/` (48) | Queue, game-thread drain, the one handler table, pre-queue gate — nested `AGENTS.md` |
| Domains | `Private/Domains/` (1,491 files, 56 domains; counts include subfolders, 2026-11-13) | Action implementations — nested `AGENTS.md` |
| Shared helpers | `Private/Foundation/` (170) | Reflection, Blueprint, path, JSON, response helpers — nested `AGENTS.md` |
| Native MCP | `Private/MCP/` (158) | Registry/session/transport, generated shards — nested `AGENTS.md` |
| Hazardous UE ops | `Private/Safety/` (20) | Save/load/delete wrappers — nested `AGENTS.md` |
| WebSocket transport | `Private/Transport/` (24) | Auth, sockets, framing, TLS, rate limits — nested `AGENTS.md` |
| Native C++ tests | `Private/Tests/` (43) | Automation tests |
| Editor UI | `Private/UI/` (4) | Thin Slate presentation: the status bar item, Tools > Connect AI Apps (remote access) |

## CROSS-SURFACE RULES
- Both transports authorize through the pre-queue gate, enqueue into `UEngineWireSubsystem`, and resolve through the handler table in `Core/Subsystem/...HandlerRegistration.cpp`.
- Native MCP tool metadata is generated from the TS capability records (`Private/MCP/Generated/`, `Private/MCP/Tools/McpGeneratedParentRegistry.cpp`); accepted calls dispatch back through the same queue.
- A new behaviour needs a domain implementation, a route in the handler table, a capability record, and an integration case.
- Exactly one game-thread dequeuer drains the queue (`Public/McpQueueFairness.h`).
- A capability id never becomes a metric label (`Core/Security/McpPrequeueGate.h`).
- Use `McpSafeAssetSave`, `McpSafeLevelSave`, `McpSafeLoadMap` and the delete wrappers; never `UPackage::SavePackage()` directly.
- WebSocket clients must complete `bridge_hello` before automation requests.

## VERSION AND SECURITY
- Defaults: `127.0.0.1`, native `/mcp` on at port `3000`, WebSocket ports `8090,8091`, non-loopback disabled.
- LAN binding requires explicit `bAllowNonLoopback`; never add an implicit `0.0.0.0` fallback. Native `/mcp` refuses every non-loopback bind (no TLS); the WebSocket listener binds one only with `bRequireCapabilityToken` and `bEnableTls` also on.
- `bRequireCapabilityToken` is on by default: the plugin generates a per-install token at `<ProjectRoot>/Saved/MCP/capability-token` (64 lowercase hex chars); the stdio proxy reads it and never writes it. A token set in Project Settings wins. Both transports compare with `McpConstantTimeTokenEquals`.
- Cancellation: queued requests are dropped; work that registered a cancellation (`RegisterAutomationRequestCancellation`: package and cook, run_ubt, MRQ renders, take recording) is stopped; any other executing editor operation runs to completion.

## PACKAGING
- `node scripts/package-plugin.mjs <UnrealEngineRoot> [output-dir]` runs `RunUAT BuildPlugin`, stages with `Installed: true`, and excludes `Intermediate/` and debug symbols.
- `npm run automation:sync` copies this plugin into an Engine or Project plugin directory; it is not a build.
- Never edit `Binaries/`, `Intermediate/`, `Saved/`, `DerivedDataCache/` or root `build/`.

## VALIDATION
```bash
npm run test:unit      # source-contract gates in tests/unit/plugin/
npm run test:params
node scripts/package-plugin.mjs <UnrealEngineRoot> /tmp/mcp-plugin-package
```

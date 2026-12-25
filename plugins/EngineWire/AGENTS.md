# EngineWire editor plugin

Editor-only UE 5.0-5.9 plugin, 19 modules. It owns the native `/mcp` HTTP/SSE server (the only gateway; the npm package is a stdio proxy in front of it), remote access for cloud AI apps (off by default), the WebSocket automation bridge (off unless **Always Listen**), the Fab adapter module, a Data Validation module that runs lint_blueprint's rules, the domain packs, and the solver modules over vendored clingo and Manifold. The bridge plugins beside it (`../EngineWire<Name>/`) hold the actions that link an optional engine plugin. It is the sole authority on security. Version: the `VersionName` of `EngineWire.uplugin` (every plugin beside it carries the same), rewritten by the `bump-version.yml` workflow with the other version files.

## SCOPE MAP
| Area | Owner | Notes |
|------|-------|-------|
| Manifest/config/docs | plugin root | `.uplugin`, `Config/`, `README.md`, `CHANGELOG.md` |
| Module dependencies | `Source/EngineWire/EngineWire.Build.cs` | Optional-module detection; keep the compatibility macros |
| Fab adapter | `Source/EngineWireFab/` | Delay-loaded; compiles away when Fab/Megascans are absent |
| Domain packs | `Source/EngineWire<Pack>/` | Handlers that need an optional engine plugin, each a module of its own (`Public/McpDomainPack.h`); the core route asks a tool's packs first. The L3 packs (World, GameplayAI, Physics, Cinematics, Character, Rendering, Online, Infra) reach their plugins by reflection, load in every project and refuse an action whose plugin is off (`<PLUGIN>_PLUGIN_NOT_ENABLED`, `Public/McpActionPack.h`); PCG (all of `manage_pcg`) and OnlineSessions link theirs and load only where that plugin's module does. LoadingPhase None, loaded by EngineWire's startup (`Core/Module/EngineWireModule.cpp`) |
| Lint validator | `Source/EngineWireValidation/` | lint_blueprint's rules as a Data Validation validator (Validate Assets, saves, commandlets); its own module because a validator UCLASS needs DataValidation at compile time; LoadingPhase None, loaded by EngineWire's startup only where DataValidation is on |
| Rig solvers | `Source/EngineWireModularRig/`, `Source/EngineWireFullBodyIK/` | The Character pack's two solvers whose code links an engine plugin: assemble_modular_rig's Control Rig half and compile_foot_lock's Full Body IK solve. LoadingPhase None, loaded by EngineWire's startup only where the ControlRig or IKRig module loads; each registers its solver in `Public/McpRigSolvers.h` (the shared skeleton and chain types, the requests and results), and the pack refuses the action while none is registered |
| Answer set solver | `Source/EngineWireASP/` | `Public/McpAsp.h` over clingo's C interface: a program in, answer sets (proven optimal or not) or the conflicting assumptions out, under a time budget; no clingo type leaves the module. EngineWire's own code, built with the engine's defaults (no exceptions or RTTI). Used by generate_dungeon, generate_scenario, audit_project, compile_boss_encounter, compile_physics_puzzle and audit_physics_puzzle, allocate_budgets, and the exact extraction of simplify_blueprint_graph and simplify_material_graph |
| Spatial core | `Source/EngineWireSpatial/` | `Public/McpSpatialCore.h` over Manifold: booleans, fast winding numbers, topology checks, the repair to manifold. EngineWire's own code with the engine's default warnings; exceptions on, because Manifold throws: every public function catches them and reports an error, so none leaves the module |
| Vendored libraries | `Source/EngineWireClingo/`, `Source/EngineWireManifold/` | clingo 5.8.3 (Potassco, MIT) and Manifold v3.5.5 (Apache-2.0), built from their sources under `ThirdParty/` (what was changed from upstream is in each README). Upstream code only, built as upstream builds it: exceptions (and RTTI for clingo), non-unity, no PCH, the upstream code's shadow, undefined-macro and unreachable-code warnings off (`EngineWireVendoredModule` in `EngineWireClingo.Build.cs`). Those settings belong only here; no EngineWire code goes in these modules |
| Bridge plugins | `../EngineWire<Name>/` (16: ChaosCache, Cloth, DMX, EpicMcp, Flesh, GameFeatures, Groom, LiveLink, Mutable, NDisplay, PlanarCut, RigLogic, TextureGraph, USD, USDStage, ZoneGraph) | Actions whose code links an engine plugin EngineWire.uplugin does not list. Each is a plugin of its own beside EngineWire, EnabledByDefault false, listing EngineWire and its engine plugin, so UBT never warns that EngineWire does not list it and a project that never uses the plugin never gets it. The L3 pack keeps an entry with `Bridge` set (`Public/McpActionPack.h`) that refuses `<NAME>_NOT_BUILT` while the bridge is off; enable_plugin and disable_plugin switch the bridge with its plugin. Never name such a plugin in EngineWire.uplugin with "Enabled": false: the plugin manager ignores that flag and enables it at run time where the target receipt lists it as built. `npm run tiers:check -- --engine <root>` applies UBT's rule. |
| Public API/settings | `Source/EngineWire/Public/` | Subsystem, settings (the remote-access and write-contract settings have no page of their own: `Private/UI/McpSettingsPage` shows all three), connection manager, queue fairness; what other modules and plugins build on: `IEngineWireCapabilityProvider.h` (extensions), `McpDomainPack.h` / `McpActionPack.h` (packs), the bridge interfaces (`McpUsdBridge.h`, `McpPlanarCutBridge.h`, `McpGameFeaturesProvider.h`, `McpEpicMcpProvider.h`, `McpFabProvider.h`), `McpRigSolvers.h`, the e-graph and graph IR headers |
| Core | `Private/Core/` | Queue, game-thread drain, the one handler table, pre-queue gate, change journal, agents sharing an editor (`Swarm/`) — nested `AGENTS.md` |
| Domains | `Private/Domains/` | Action implementations — nested `AGENTS.md` |
| Shared helpers | `Private/Foundation/` | Reflection, Blueprint, path, JSON, response helpers — nested `AGENTS.md` |
| Native MCP | `Private/MCP/` | Registry/session/transport, gateway and search, execute, receipt ledger, tasks, remote access, extensions, generated shards — nested `AGENTS.md` |
| Hazardous UE ops | `Private/Safety/` | Save/load/delete wrappers — nested `AGENTS.md` |
| WebSocket transport | `Private/Transport/` | Auth, sockets, framing, TLS, rate limits — nested `AGENTS.md` |
| Native C++ tests | `Private/Tests/` | Automation tests (`EngineWire.*`); more sit beside the code they test, in `Core/`, `Domains/`, `Foundation/`, `MCP/` and the packs |
| Editor UI | `Private/UI/` | Thin Slate presentation: the status bar item; the one settings page (`McpSettingsPage` lays it out: `SMcpSettingsHome` with the first line and the cards for local and cloud apps, the latter `SMcpConnectAppsPanel`, then every other setting under Advanced by its `Category`; `McpSettingsLook.h` is how it looks), which Tools > Connect AI Apps opens; and `McpOwnerOnly.h`, the controls only the owner may press. A new setting needs only its `Category`; one read as the editor starts also `ConfigRestartRequired` |

## CROSS-SURFACE RULES
- Both transports authorize through the pre-queue gate, enqueue into `UEngineWireSubsystem`, and resolve through the handler table in `Core/Subsystem/...HandlerRegistration.cpp`.
- Native MCP tool metadata is generated from the TS capability records (`Private/MCP/Generated/`, `Private/MCP/Tools/McpGeneratedParentRegistry.cpp`); accepted calls dispatch back through the same queue.
- A new behaviour needs a domain implementation, a route in the handler table, a capability record, and an automation test.
- Exactly one game-thread dequeuer drains the queue (`Public/McpQueueFairness.h`).
- A capability id never becomes a metric label (`Core/Security/McpPrequeueGate.h`).
- Use `McpSafeAssetSave`, `McpSafeLevelSave`, `McpSafeLoadMap` and the delete wrappers; never `UPackage::SavePackage()` directly.
- WebSocket clients must complete `bridge_hello` before automation requests.

## VERSION AND SECURITY
- Defaults: `127.0.0.1`, native `/mcp` on at port `3000` (`0` = a port of the project's own, written to `Saved/MCP/endpoint.json`), the WebSocket listener off (`bAlwaysListen`; ports `8090,8091` when on), remote access off, non-loopback disabled.
- LAN binding requires explicit `bAllowNonLoopback`; never add an implicit `0.0.0.0` fallback. Native `/mcp` refuses every non-loopback bind (no TLS); the WebSocket listener binds one only with `bRequireCapabilityToken` and `bEnableTls` also on.
- `bRequireCapabilityToken` is on by default: the plugin generates a per-install token at `<ProjectRoot>/Saved/MCP/capability-token` (64 lowercase hex chars); the stdio proxy reads it and never writes it. A token set in Project Settings wins. Both transports compare with `McpConstantTimeTokenEquals`.
- Cancellation (`notifications/cancelled`, `tasks/cancel`, `manage_tools cancel_task`): queued requests are dropped; work that registered a cancellation (`RegisterAutomationRequestCancellation`: package and cook, run_ubt, lighting and HLOD builds, MRQ renders, take recording, the wait for media to open and for a replay to seek, frame-budget and budget-allocation measurements, write-contract mining, collapse tests, sim cache recordings, lane-agent verification) is stopped; any other executing editor operation runs to completion.

## PACKAGING
- `node scripts/package-plugin.mjs <UnrealEngineRoot> [output-dir]` fetches the OR-Tools libraries for the platform it builds (SHA-256 pinned in `scripts/fetch-ortools.mjs`) and checks they are in the result, runs `RunUAT BuildPlugin`, stages with `Installed: true`, and excludes `Intermediate/` and debug symbols. The bridge plugins are built after it, each against the built `EngineWire` and the bridges its descriptor requires (`bridgeBuildPlan`: `EngineWireUSDStage` after `EngineWireUSD`), and go in the same archive beside it (as source where the engine's BuildPlugin takes no `-Dependencies`).
- `npm run automation:sync` copies this plugin into an Engine or Project plugin directory; it is not a build.
- Never edit `Binaries/`, `Intermediate/`, `Saved/`, `DerivedDataCache/` or root `build/`.

## VALIDATION
```bash
npm run test:unit      # source-contract gates in tests/unit/plugin/
node scripts/package-plugin.mjs <UnrealEngineRoot> /tmp/mcp-plugin-package
```

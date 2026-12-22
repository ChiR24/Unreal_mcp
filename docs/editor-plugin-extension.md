# Extending the EngineWire plugin

How to add editor behaviour to the plugin in `plugins/EngineWire/`. Every capability a client sees is generated from the TypeScript capability records; the plugin implements them. The [Development](https://github.com/ChiR24/Unreal_mcp/wiki/Development) wiki page covers the TypeScript side, and the `AGENTS.md` file in each plugin folder holds that area's detailed rules.

## How a request reaches a handler

1. **Transport.** The native MCP server (`Private/MCP/`, whose gateway validates calls against the generated records in `Private/MCP/Generated/`; the stdio server is a proxy in front of it), or the WebSocket listener (`Private/Transport/`, which nothing in this repository uses any more).
2. **Pre-queue gate.** `Private/Core/Security/McpPrequeueGate` checks scope, consent, paths and quota on both transports before anything is queued. The plugin is the security authority; the TypeScript side relays and checks nothing of its own.
3. **Queue.** `QueueAutomationRequest()` appends the request, and the game thread drains up to 16 per tick in `ProcessPendingAutomationRequests()`. There is exactly one dequeuer.
4. **Handler table.** `InitializeHandlers()` in `Private/Core/Subsystem/EngineWireSubsystemHandlerRegistration.cpp` maps 22 of the 23 parent tools, plus `console_command`, to a domain handler (`manage_tools` is answered by the native server itself, before the queue). `Route(Parent, Fallback, { FSubRoute... })` sends the sub-actions a sibling domain claims to that domain.
5. **Domain dispatcher.** `Handle<Domain>Action` in `Private/Domains/<Domain>/Mcp<Tag>Handlers.cpp` reads the action from `subAction` or `action` (the gateway stamps both, and dispatchers differ in which they read) and calls the leaf handler through a compare chain or a table of action names.
6. **Leaf handler.** It does the work and replies with `SendAutomationResponse` or `SendAutomationError`. The native gateway projects the reply onto the record's declared output schema, validates it and returns it with a receipt (a `run_script` step is projected only, and the WebSocket route does neither).

## Adding an action

### 1. Write the capability record

In `src/tools/catalog/capabilities/records/<tool>/` (the eight gameplay parents under `records/gameplay/`, the three world parents as files under `records/world/`), usually through `buildCoreRecord()` or that parent's builder. Declare exactly the parameters the handler reads and the fields it returns (the gateway refuses anything undeclared), plus effect, scope, consent, cost, and 3 to 6 search topics phrased the way people ask. Its intent family (`discovery.intent`, one of the 12 that search and describe group by) is derived from the parent tool and effect (`records/intents.ts`); name one in the record only where those rules would place it wrongly. A variant of an existing action belongs in `records/folds/<tool>.folds.ts` as a new selector value.

Then regenerate:

```bash
npm run generate        # registry:generate, then manifest:generate
npm run registry:check
npm run manifest:check
```

This rewrites the TypeScript registry and the gateway manifest (both untracked; `npm install` makes them too), the native registry and schema shards under `Private/MCP/Generated/`, and the action reference. Never hand-edit a generated file.

### 2. Declare the handler

Add it to the matching `MCP_SUBSYSTEM_*_DECLARATIONS` list in `Public/EngineWireSubsystem<Area>Declarations.h`:

```cpp
MCP_DECLARE_PAYLOAD_HANDLER(HandleControlActorAddTag); \
```

The macro declares `bool Name(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)` on `UEngineWireSubsystem`.

### 3. Implement it

Put the body in a responsibility `.cpp` in `Private/Domains/<Domain>/`, next to related handlers. Adapted from `ControlActor/McpActorTags.cpp`:

```cpp
bool UEngineWireSubsystem::HandleControlActorAddTag(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString TargetName;
  Payload->TryGetStringField(TEXT("actorName"), TargetName);
  FString TagValue;
  Payload->TryGetStringField(TEXT("tag"), TagValue);
  // ... resolve the actors into Targets ...

  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Add Actor Tag")),
                                          EMcpMutationDurability::EditorStateOnly, Targets);
  for (UObject *Target : Targets) {
    AActor *Actor = CastChecked<AActor>(Target);
    Actor->Tags.AddUnique(FName(*TagValue));
    Actor->MarkPackageDirty();
  }

  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetNumberField(TEXT("taggedCount"), Targets.Num());
  Transaction.DescribeInto(Data);
  SendAutomationResponse(Socket, RequestId, true, TEXT("Tag applied"), Data);
  return true;
}
```

Report failures with `SendAutomationError(Socket, RequestId, Message, Code)` and a SCREAMING_SNAKE code such as `INVALID_PAYLOAD`, `MISSING_PARAMETER` or `NOT_FOUND`.

### 4. Route it

Add the sub-action to the domain's dispatcher, `Mcp<Tag>Handlers.cpp` (its compare chain, or its route table where it has one):

```cpp
if (LowerSub == TEXT("add_tag"))
  return HandleControlActorAddTag(RequestId, Payload, RequestingSocket);
```

If the action belongs to a domain other than its parent tool's default one, add an `FSubRoute` for it in `InitializeHandlers()`.

#### An action that needs an optional engine plugin

The core module links no plugin it does not list in `EngineWire.uplugin`. An action whose engine plugin may be off goes elsewhere, and the parent tool's route asks those first (`Public/McpDomainPack.h`):

- **In a domain pack** (`Source/EngineWire<Pack>/`: World, GameplayAI, Physics, Cinematics, Character, Rendering, Online, Infra), when the handler can reach the plugin by reflection: add an entry to the pack's `FMcpActionPack` for that parent tool, naming the plugins it needs (`Public/McpActionPack.h`). The pack refuses the action `<PLUGIN>_PLUGIN_NOT_ENABLED` while one is off, before the handler runs, so the handler may assume its classes are loaded. Name a class or member that differs between engines as an engine role (`plugins/EngineWire/Resources/EngineRoles/<Domain>.json`, `Foundation/Reflect/McpEngineRoles.h`) and list it in the record's `availability.roles`.
- **In a bridge plugin** (`plugins/EngineWire<Name>/`, `EnabledByDefault` false, depending on EngineWire and the engine plugin), when the code must link the plugin. List that engine plugin first after `EngineWire` in the bridge's `.uplugin`: `enable_plugin` switches a bridge with its first other dependency. The pack keeps the action's entry with `Bridge` set and no handler: it answers `<PLUGIN>_PLUGIN_NOT_ENABLED` while an engine plugin the entry names is off, else `<NAME>_NOT_BUILT` while the bridge is off, and the bridge's own pack answers once `enable_plugin` turns the engine plugin, and with it the bridge, on and the editor has restarted. Never list such a plugin in `EngineWire.uplugin`, even disabled; `npm run tiers:check -- --engine <root>` checks the module rules.

### 5. Test it

- An integration case under `tests/mcp-tools/<category>/`; `npm run test:params` fails until every action and parameter is covered. See the [Testing Guide](testing-guide.md).
- `npm run test:unit`: the source-contract tests in `tests/unit/plugin/` read the C++ and enforce the rules below.
- A search phrasing in `tests/eval/corpus.data.ts` if the capability is hard to find, checked by `npm run eval:check`.
- A live run in the editor, through the `unreal` tool.

## Rules for plugin code

| Rule | Detail |
|------|--------|
| **Game thread only** | Editor work runs through the queue. Never call editor APIs from a socket thread, and never add a second drain path (`Public/McpQueueFairness.h`). |
| **Long solves off the game thread** | A search or solve longer than a frame or two runs on a worker through `McpAnytime::Launch` (`Private/Foundation/Solvers/Anytime/`): engine work goes back to the game thread in short, timed hops, the result is committed there, and the caller's paths stay in force in every hop. An engine that queries the level from the worker watches the part it reads with `FWorldWatch` and solves again when something there changed. |
| **Nothing cut silently** | A reply that caps a list says how many entries it left out (`npm run caps:check`; a cap that drops nothing carries a `// mcp-cap:` reason), and a value has one name in every reply (`npm run names:check`; retired names are listed in `records/reply-names/names.ts`). |
| **Safe save, load and delete** | `McpSafeAssetSave`, `McpSafeLevelSave`, `McpSafeLoadMap` and `McpSafeDeleteFolder` instead of `UPackage::SavePackage()`, `FEditorFileUtils::SaveMap` or `UEditorAssetLibrary::DeleteDirectory` (`Private/Safety/`). |
| **Honest undo** | Wrap editor-state changes in `FMcpScopedEditorTransaction` (`Private/Foundation/`) with the right `EMcpMutationDurability`, and call `DescribeInto()` so the reply says whether undo reverts the change. Only `EditorStateOnly` opens a transaction; disk writes, builds and renders are not undoable. Close it before a Blueprint is compiled or an asset saved: a compile inside an open transaction records the replacement of the placed actors, and undoing that step takes them out of the level. A handler that compiles or saves as it goes is given one by its dispatcher instead: `FMcpBlueprintHandOver` for a Blueprint, `FMcpOwnTransaction::FHandOver` for another asset, which end the step before each compile and save and open the next after it. |
| **Blueprint components** | Owned by SCS nodes created with `SCS->CreateNode()` and added with `SCS->AddNode()` (a root) or the parent node's `AddChildNode()` (a child) |
| **Promised behaviour is authored** | An action that promises gameplay logic writes it into the Blueprint with `McpBlueprintBehaviour::Author` and a recipe under `plugins/EngineWire/Resources/Recipes/<Domain>/`. See `Private/Domains/BlueprintGraph/Behaviour/AGENTS.md`. |
| **Thin dispatchers** | The dispatcher owns the unknown-action error. A leaf handler returns `false` instead of reporting one itself. |
| **Every engine from 5.0 to 5.9** | Detect, don't compare versions: a feature an engine may lack is a `MCP_HAS_*` macro decided from the engine's own files (`Source/EngineWire/FeatureDetection.json`), and a signature difference is a shim in `Private/Core/Compatibility/`; `tests/unit/plugin/no_version_checks.test.ts` fails on a new version comparison anywhere else. No `ANY_PACKAGE`. A capability whose whole handler compiles out of some builds registers a name with `MCP_COMPILED_FEATURE(NAME)` inside that guard (`Private/Core/Compatibility/McpCompiledFeatures.h`) and lists it in its record's `compiled` (`buildCoreRecord`), so search and describe read it unavailable in a build without it and execute refuses it `FEATURE_UNAVAILABLE`. |
| **Optional engine plugins** | An action that needs one lives in a domain pack or a bridge plugin (see *An action that needs an optional engine plugin*). Code in a module that lists the plugin compiles away through the `MCP_HAS_*` defines its `Build.cs` sets (`MCP_HAS_MOVIE_RENDER_PIPELINE`, `MCP_HAS_TAKE_RECORDER`, `MCP_HAS_PCG` in `EngineWirePCG`, ...), and a handler that only exists in some builds registers `MCP_COMPILED_FEATURE` for the record's `availability.compiled`. A missing module must never break the build. |
| **Include what you use** | Non-unity and no-PCH builds compile each file alone, so each file includes what it uses, and every local `Mcp*` include must resolve |
| **Size ceilings** | At most 250 lines of code per file under `plugins/EngineWire/Source`, and 25 files per folder under the core module's `Private/`, with no `Common*` or `Part<N>` split files. Split by responsibility into a subfolder instead. |
| **Reuse Foundation** | Reflection, path, Blueprint, JSON, response and object-resolution helpers live in `Private/Foundation/`. Don't grow domain-local copies. |

## Capabilities from another plugin

A plugin that is not EngineWire can add capabilities on the same path as the built-in ones, without changing EngineWire:

1. **Implement `IEngineWireCapabilityProvider`** (`Public/IEngineWireCapabilityProvider.h`) and register it as a modular feature under `IEngineWireCapabilityProvider::FeatureName()` when your module starts, before the editor finishes starting: providers are read once, when EngineWire builds its catalog.
2. **Records:** `RecordsJson()` returns a JSON array of records in the generated shard shape (`{"record": {...}}`, as `Private/MCP/Generated/` carries them); [`extension-records.schema.generated.json`](extension-records.schema.generated.json) is that shape as a JSON Schema, and `samples/extension-provider/` is a working provider. Every record sits on a parent tool named `ext_<your plugin name in lower case>` (or one starting with it), declares an effect and a `requiredScope`, has consent when its effect is destructive, names one of the 12 intent families in `discovery.intent` (world.query, world.compile, asset.compile, rig.compile, sim.compile, render.compile, audio.compile, logic.compile, verify.prove, patch.apply, job.poll, session.commit; a record without one, written before the field existed, is placed by its effect: world.query for a read, patch.apply otherwise), and takes an id no built-in or other provider has. One record that breaks a rule keeps the whole provider out.
3. **Calls:** `Execute(const FMcpExtensionCall&)` runs on the game thread after the call passed the same gate as a built-in (scope, consent, the record's input schema, paths). Answer it once through `Call.Answer(bSuccess, Message, Data, ErrorCode)`.
4. **Trust:** nothing joins until the user lists your plugin name in Project Settings > EngineWire > Trusted Extension Providers (empty by default). `manage_tools list_extensions` shows every provider EngineWire found, whether it joined, and why not.

`ApiVersion()` returns `IEngineWireCapabilityProvider::CurrentApiVersion` as you built against it; a provider built for another version is refused rather than called.

## Where things live

All paths are under `plugins/EngineWire/Source/EngineWire/`.

| Folder | Holds |
|--------|-------|
| `Public/` | The subsystem, settings, connection manager and handler declarations; the interfaces other modules build on (`IEngineWireCapabilityProvider.h`, `McpDomainPack.h`, `McpActionPack.h`, the bridge interfaces) |
| `Private/Core/` | Request queue, game-thread drain, handler table, pre-queue gate |
| `Private/Domains/` | The editor work, one folder per domain |
| `Private/Foundation/` | Shared helpers: reflection, paths, auth predicates, responses, transactions |
| `Private/MCP/` | Native MCP server and gateway; `Generated/` is generated from the records |
| `Private/Safety/` | Wrappers for hazardous editor operations |
| `Private/Transport/` | WebSocket listener, TLS, token auth, rate limits |
| `Private/Tests/` | Native automation tests |

Beside it in `plugins/EngineWire/Source/`: the domain packs (`EngineWire<Pack>/`); the optional Fab adapter (`EngineWireFab/`); `EngineWireValidation/`, which registers lint_blueprint's rules as a Data Validation validator, so Validate Assets, saves and validation commandlets report them too; the Character pack's rig solvers (`EngineWireModularRig/`, `EngineWireFullBodyIK/`); and the answer set solver and spatial core (`EngineWireASP/`, `EngineWireSpatial/`) over the vendored `EngineWireClingo/` and `EngineWireManifold/`. The bridge plugins are folders of their own beside the plugin (`plugins/EngineWire<Name>/`). Each module's role is in `plugins/EngineWire/AGENTS.md`.

## Related documents

- [Development](https://github.com/ChiR24/Unreal_mcp/wiki/Development) (wiki): the whole codebase, build and checks
- [Testing Guide](testing-guide.md): suites, cases and expectations
- [Security and receipts](security-and-receipts.md): scopes, consent, path gating, refusal codes
- [Protocol](protocol.md): transports, version negotiation, cancellation

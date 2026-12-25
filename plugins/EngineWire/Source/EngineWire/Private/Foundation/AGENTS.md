# Foundation AGENTS.md

Shared primitives for the EngineWire plugin. If you are writing a
handler in `Private/Domains/`, reuse what lives here. Do not grow a
domain-local copy of reflection, path, JSON, or response helpers.

## STRUCTURE (subdir -> what it gives you)

| Subdir | Gives you |
|--------|-----------|
| `Reflection/` | UE property <-> JSON serialization boundary (`McpPropertyReflection*`), calls by reflection (`McpReflectedInvoke`), `McpInstancedStructView.h` |
| `Reflect/` | the engine adapter (`McpEngineRoles`): what plays each role of `Resources/EngineRoles/*.json` on the running engine (exact name, engine rename, the same native name in another module, the one member whose type fits, closest name by a margin); `.compat/check-roles.mjs` (a maintainers' script, not in this repository) runs the same stages over the 5.0-5.9 header trees into `resolved.generated.json` |
| `HandlerUtils/` | action normalization, JSON/path/response/transform helpers, actor lookup by name, project config reads, the held worlds and the held asset registry |
| `Blueprint/` | BP pin/type introspection and struct nodes, declared in `McpBlueprintUtils.h`; `McpBlueprintUndoHistory.cpp`, whether the editor's undo history holds an object a compile replaced (declared in `BridgeHelpers/Blueprints/McpBPDiag.h`) and what a Blueprint edit records (`McpBlueprintUndoStep.h`: `FMcpBlueprintHandOver`); `McpEngineWarningAccepted.h`, for an engine helper that asks before it acts: unattended, its question is cancelled as a no and nothing happens |
| `Diagnostics/` | diagnostics snapshot capture/load/rotation + file-name/schema helpers, `McpWorldTickTimer` |
| `GraphLayout/` | graph node extent geometry, overlap tests, the nearest free slot (`McpGraphFreeSlot.cpp`), the layered layout (`McpLayered`), each search with its test |
| `Solvers/` | general algorithms, one per file (a long one split), each with a known-answer test: `Pratt/` `McpPratt` (the assertion language of execute's `expect`/`require`, with value terms over the Play clock `t` and the time windows `at`, `during`, `eventually`), `McpBoxSat` (boxes turned about Z: separation, depth, containment), `McpKMeans` (weighted k-means, fixed seed), `McpWatershed` (basins of a height over a graph, merged across high saddles), `McpBetweenness` (Brandes route shares of weighted nodes and edges), `McpCassowary` (linear constraints, required or preferred by strength, solved by the incremental simplex Kiwi builds), `McpUnionFind` (the root of a union-find set, halving the path; checked through `McpWatershed`'s test); `LockKey/` `McpLockKey` (lock-and-key reachability: an exhaustive search over room, locks opened, keys taken and goals reached for the shortest play reaching every goal, and a soft-lock proof with its shortest trace); `CpSat/` `McpCpSat` (Google OR-Tools CP-SAT through its C API, the library loaded on first use from what `scripts/fetch-ortools.mjs` fetched); `Linear/` `McpSimplex` (a linear program, one-phase simplex); `ModelCheck/` `McpModelCheck` (explicit-state model checking: every state a finite system reaches, judged by a rule set); `Validated/` dual numbers, intervals and Taylor models (forward-mode differentiation and validated bounds); `Anytime/` `McpAnytime` (a solve on a worker that reaches back to the game thread in short timed hops, its commit run in its call's own brackets) and `McpWorldWatch` (solve again when what it read changed) |
| `Optimize/` | minimizers of a caller's cost, each with a known-answer test: `McpNelderMead` (the downhill simplex, for a cost of a few variables with no gradient: a camera judged by traces), `McpMinSnap` (the minimum-snap path through points, Richter et al.'s closed form), `McpAnneal` (Metropolis annealing over a caller's state), `McpChoiceKnapsack` (at most one option per group: the cheapest pick whose gains reach what is needed), `McpLagrangeChoice` (one option per group under several budgets at once: a Lagrangian relaxation finished by branch and bound, with a lower bound on what any pick could lose) |
| `Datalog/` (`Souffle/`, `Regex/`) | `McpDatalog`: an incremental Datalog engine (stratified, semi-naive, kept current as facts change by Delete and Rederive; aggregates) in clingo's syntax or Soufflé's (`Souffle/`), held to a work budget, with Soufflé's `match` run in linear time (`Regex/`); the audits' rule sets are `Resources/Rules/*.dl` |
| `Image/` | `McpFlip`: FLIP perceptual image difference (Andersson et al. 2020, HDR-FLIP) between a reference and a test frame, with its statistics |
| `Ledger/` | `McpMerkle`: the receipt ledger's Merkle tree over an append-only log (RFC 6962 hashing, BLAKE3), inclusion and consistency proofs; the ledger itself is `../MCP/Ledger/` |
| `SceneCrdt/` | `McpSceneCrdt`: a scene graph that copies change apart and merge in any order to one result (add-wins nodes, a tree move operation, a last-writer-wins register per property), behind `system_control branch` |
| `Budget/` | `McpBudgetManifest`: the project's budget manifest, `enginewire.manifest.json` beside the `.uproject` (frame time, texture memory, texel density, platform caps) |
| `Data/` | `McpTableFields`: a Data Table read as plain rows by field name, for the verifiers of game-specific tables (quests, dialogue, trades) |
| `Render/` | post-process volume resolution, console variable writes, stat overlay state, why a mesh slot draws the default grid (`McpDrawnMaterial`: no material, the grid itself, a domain a mesh cannot draw, shaders that failed to compile) |
| `Spatial/` | planar geometry with a known-answer test: `McpPlanarRegions` (a triangle soup grouped into planes by a normal-and-offset hash, largest first; the exact overlap area of two coplanar triangle sets by polygon clipping, gridded past 1024 pairs) |
| `Viewport/` | the level viewport and the editor windows: the active viewport client, frame reads and settling, the window list and restore, screenshot receipts; `McpViewPin.h`, a viewport client latent work keeps across ticks with the world it was judged in (`Still()` is false once a level load replaced it) |
| `BridgeHelpers/` | umbrella headers, editor includes and shared asset/actor/BP/property/response/security helpers |
| `LiveState/` | `McpLiveStateReach.cpp`: the live-state revisions per set of path prefixes (`FMcpLiveStateRevisions::SnapshotFor`, `AdvanceWithin`, `AdvanceSelection`; the selection is kept by package, so a reach may first be read on any thread), so a caller held to paths reads and pins counters that move only with its own content; the tracker (`McpLiveStateRevisionTracker.cpp`) says which package or level each editor event is about |
| `Authority/` | `McpAuthorityTable`: the tokens a caller may present, built from the settings and the token file, and the revision counting each rebuild (read per request, by a stat of the file per log line) |
| root | `McpSecureTokenCompare.h` (constant-time token equality), capability authorization predicates and the path scan, the request principal and its quota, the idempotency ledger, compensation receipts, live-state revisions, readiness, the scoped editor transaction, and the step a dispatcher hands over, paused across compiles and saves (`McpOwnTransaction.h`), the telemetry registry (screenshot resampling is in `Viewport/`) |

`Foundation` is split finely (<=25 files/folder, 250 pure-line ceiling) so
`tests/unit/plugin/source_structure*.test.ts` passes. Keep it that way.

## WHERE TO LOOK (Need -> use this header)

| Need | Use this header |
|------|-----------------|
| Serialize a UObject/UProperty to JSON | `Reflection/McpPropertyReflection.h` (`McpPropertyReflection`) |
| Apply JSON onto a property | `Reflection/McpPropertyReflection.h` `ApplyJsonValueToProperty` / `ApplyJsonValueToAnyProperty`, one `FProperty` at a time: for several fields of an object, find each property first, then apply each value (`EngineWirePCG/Private/McpPCGSettings.cpp`) |
| Property type name | `Reflection/McpPropertyReflection.h` `GetPropertyTypeName` (a type the write cannot take is said by the write itself) |
| Dispatch an action in a handler | Resolve with `HandlerUtils/McpHandlerUtilsActionsPaths.h` `NormalizeAction`, then an explicit compare chain (see `../Domains/AGENTS.md`) |
| Build an error response | `SendAutomationError(Socket, RequestId, Message, Code)` on the subsystem |
| Normalize/sanitize action + path strings | `HandlerUtils/McpHandlerUtilsActionsPaths.h` |
| Match a name with case, spaces and underscores ignored | `HandlerUtils/McpHandlerUtilsActionsPaths.h` `McpPlainKey` |
| Extract/coerce JSON fields | `HandlerUtils/McpHandlerUtilsJson.h` |
| Standard response builders | `HandlerUtils/McpHandlerUtilsResponses.h` |
| Transform / math helpers; a reply number, or a vector as [x, y, z], to the nearest 1 / Scale | `HandlerUtils/McpHandlerUtilsTransforms.h` (`McpRoundTo`, `RoundedVectorToJsonArray`) |
| BP graph node helpers | `Blueprint/McpBlueprintUtils.h` |
| Resolve / validate `/Game` asset path | `BridgeHelpers/Assets/McpAssetResolve.h` |
| Load a material the caller named, no fallback | `BridgeHelpers/Assets/McpAssetResolve.h` `LoadMaterialForMcp` |
| Create assets / dirs / save registry | `BridgeHelpers/Assets/{McpAssetCreation,McpAssetDirs,McpAssetSaveRegistry}.h` |
| Which packages outside a delete still use an asset (delete safety) | `BridgeHelpers/Assets/McpAssetReferencers.h` |
| Make the package of a new asset | `BridgeHelpers/Assets/McpAssetCreation.h` `McpCreatePackageForNewAsset` (refuses an occupied path and a name the engine does not take) or `McpCreatePackageOrNull` (null where the engine's `CreatePackage` is a Fatal log: a name holding `//`); never the engine call (contract test) |
| Make a folder and a name into a new asset's package path, refusing a bad name (`ValidateAssetCreationPath` rewrites one) | `BridgeHelpers/Assets/McpAssetCreation.h` `McpBuildValidatedAssetPath` |
| Spawn an actor; the level's actor of a class by label or name, or spawned when missing | `BridgeHelpers/Actors/McpActorSpawnHelpers.h` (`SpawnActorInActiveWorld`, `McpFindActorByNameOrClass`, `McpFindOrSpawnActor`) |
| An actor's component by its object name or the property that holds it; the event a Blueprint can override under a name | `BridgeHelpers/Blueprints/McpBPActorBinding.h` (`McpFindActorComponent`, `McpFindComponentProperty`, `McpFindOverridableEvent`) |
| The component a caller named (object name or path, the actor's property that holds it, or a class it has one of), and the refusal listing the actor's components | `BridgeHelpers/Properties/McpComponentNames.h` (`McpFindComponentExactly`, `McpNoComponentMessage`); `FindComponentByName` (`McpComponentLookup.h`) adds the prefix and path fallbacks |
| Find an actor by name or label | `HandlerUtils/McpHandlerUtilsActionsPaths.h` `McpHandlerUtils::FindActorByName` |
| The editor world, the play world, the level's actors, the selection, a level viewport, the engine's world contexts | `HandlerUtils/McpHandlerUtilsWorlds.h` (`GetEditorWorld`, `GetPlayWorld`, `GetAllLevelActors`, `GetSelectedActors`, `GetLevelEditingViewportClient`, `GetActiveViewport`, `GetEngineWorldContexts`); the only way to them (contract test): a path-restricted caller gets one only when its world's map lies inside its prefixes, and an actor only when its own level's map does. Whether Play runs: `IsPlaySessionRunning`; whether an edit made in the editor may run now, and its world when it works in the level: `EditorEdit`; clearing the selection: `DeselectReachableActors` (`GEditor->SelectNone`'s flags), and `SelectKeptActorsAgain` after an engine call that clears it itself |
| The assets or folders of the registry a reply lists, counts or totals, as the active caller may see them | `HandlerUtils/McpHandlerUtilsHeldAssets.h` (`GetHeldAssets`, `GetHeldSubPaths`; `HeldPackage`, `HeldFolder` for one; `HeldText` for text found in content, by every path it names): a path-restricted caller gets its own content, the engine's, and the folders above its prefixes |
| A static mesh's source geometry (its mesh description) | `HandlerUtils/McpHandlerUtilsMeshSource.h` `MeshSource`, or `NoteMeshSource` beside an engine call that loads it (a copy into a dynamic mesh). What the engine's `GetMeshDescription` loads stays for good; these are let go of between calls, the last million triangles excepted |
| Assets or a level loaded only to be read | `HandlerUtils/McpHandlerUtilsUnload.h` `FMcpLoadedToRead`; a saved level is `Domains/Level/World/McpLevelFile.h` |
| The editor and engine headers the Environment and Inspect domains build on, as one include set | `BridgeHelpers/McpEditorIncludeSet.h` |
| Load / compile BP, SCS lookup, BP paths | `BridgeHelpers/Blueprints/{McpBPAssetLoad,McpBPCompileHelpers,McpScsLookup,McpBPPaths}.h` |
| A Blueprint's component template by name (its SCS, inherited or native), a node's effective template | `BridgeHelpers/Blueprints/McpPropCdoComponents.h` (`McpPropertyCdoComponents::FindCdoComponent`) |
| Make a new Blueprint asset (the factory step) | `BridgeHelpers/Blueprints/McpNewBlueprint.h` `McpNewBlueprint` (the caller makes the package and refuses an existing asset first; registering, compiling and saving stay with it) |
| The engine's StandardMacros library (ForLoop, DoOnce, Gate...): load it, find a macro, tell one apart | `BridgeHelpers/Blueprints/McpStandardMacros.h` |
| Read/apply a property (scalar/object/array) | `BridgeHelpers/Properties/{McpNestedPropPath,McpComponentLookup,McpPropApply*}.h` (export: `Reflection/McpPropertyReflection.h`) |
| Refuse a number outside a property's ClampMin/ClampMax | `Reflection/McpPropertyReflection.h` `CheckRange` |
| Resolve a UClass by name | `BridgeHelpers/Reflection/McpClassResolve.h` |
| A class, struct, property or function whose name differs between engines (or a plugin reached only by reflection) | add a role to `Resources/EngineRoles/<Domain>.json`, read it with `Reflect/McpEngineRoles.h` (`TypeOf` / `PropertyOf` / `FunctionOf`), then run `.compat/check-roles.mjs --write` (the maintainers' script, not in this repository: it writes the role's row of `resolved.generated.json`, which the engine-roles automation test checks) |
| An enumerator's short name for a reply | `BridgeHelpers/Reflection/McpEnumName.h` `McpEnumName(Value)` |
| An enumerator from a caller's word (its full or short name or its display label, case, spaces, `_` and `-` aside) | `BridgeHelpers/Reflection/McpEnumName.h` `McpParseEnum<TEnum>`, `McpParseEnumToken` for a `UEnum` |
| Build / verify response, capture output, JSON fields | `BridgeHelpers/Responses/{McpResponses,McpResponseVerify,McpOutputCapture,McpJsonFields}.h` |
| Refuse a missing field or a bad asset path in one line | `BridgeHelpers/Responses/McpResponses.h` `McpReadRequiredField` ("<field> required"), `McpReadAssetPathOrReply` / `McpSanitizeAssetPathOrReply` (refusal wording, ASSET_NOT_FOUND): `if (!McpReadRequiredField(...)) return true;` |
| Refuse in one line from a function that hands its refusal to its caller (sets OutError and OutCode, returns false) | `BridgeHelpers/Responses/McpResponses.h` `McpRefuse` |
| Set a console variable and know it took | `Render/McpConsoleVariableWrite.h` `McpSetConsoleVariable` (console priority by default, read-only refused, read back; `IConsoleVariable::Set` alone loses to a console set silently) |
| The level viewport and the editor windows: the active viewport client, a frame read at a size, the camera put where a capture asks, the window list, a timed run's window hold, a screenshot's receipt | `Viewport/McpEditorScreenshotSupport.h` |
| Show or hide a stat overlay without toggling it twice | `Render/McpViewportStats.h` `McpIsStatShown` (the viewport a Stat command lands on: the running game, else the last level viewport; Stat commands toggle) |
| Give a spawned volume real bounds | `../Domains/Volume/McpVolumeGeometry.h` `VolumeHelpers::CreateBoxBrushForVolume` (a volume from `SpawnActor` has no brush; scaling it leaves zero bounds) |
| Everything at once | `BridgeHelpers/McpHelpers.h` (umbrella) |

`Reflection/McpPropertyReflection.h` is THE UE-property <-> JSON boundary.
Every domain that touches properties funnels through it.

## THE SECURITY PRIMITIVES

- `McpSecureTokenCompare.h` -> `McpConstantTimeTokenEquals(A, B)`: XOR-accumulates
  the full UTF-8 span, folds length, no early exit. Called by BOTH the WebSocket
  bridge and native `/mcp`. Never replace with `==` / `Equals` (contract test fails).
- `BridgeHelpers/Security/McpProjectPaths.h`: confines paths
  to project roots (`/Game/...`, mount points), rejects `..` and a drive letter, and collapses doubled slashes (the file path sanitizer refuses any `:`).
  `McpResolveProjectFilePath` is the one resolver for a file the plugin writes (containment, device names, no
  link on the way); `McpFileNameCase` is how this platform compares names (case-sensitive on Linux).
- `BridgeHelpers/Security/McpProjectFileWrite.h`: the writer for a file saved in the project. `McpWriteProjectFile` /
  `McpWriteProjectText` write a file the caller placed; `McpReadProjectFile` reads one whole with its stamp;
  `McpReplaceProjectFile` writes only while the file there is the stamp given (or none is), `McpRemoveProjectFile`
  removes only the file named. A link put on the way fails them, and so does a file this user may not write; ask
  `McpMayChangeProjectFile` for each of several files that must change together before the first one does.
  `McpMakeOwnProjectFolder` makes a folder only this user may enter; `McpIsOwnProjectFolder` tells whether one is this
  user's and only this user may write in it (others may still read it): ask it before a file found in the project makes
  the editor act (a record read at startup). On Linux and Mac each is one
  protocol (`ProjectFile/McpFileProtocol.h`, the folder locked, new bytes staged in a folder of their own, the file
  there moved in beside them and checked, the new one put where none is); what an editor that stopped left is put
  right on the next write in that folder and at startup (`Saved/EngineWire/FileOps`, an entry made right before the
  write's own folder and kept while its folder is not found; only named where the file system has no folder locks). In
  place, so a stop can leave part of the new bytes: a file with a second name or another user's, and every file on
  Windows (through one share-exclusive handle). Use them, not `FFileHelper::Save*ToFile`, for a caller-chosen path.
- `McpCapabilityPrincipal.h`: the principal of the request whose handler runs now (`ActiveRequestPrincipal`,
  set by `FActiveRequestScope` around each dispatch). A handler that reaches a package the request did not name
  asks `ActiveRequestPermitsPath` / `ActiveRequestPermitsObject` (an actor counts as its level's map: `PackageCountedFor`,
  which a record naming an object after it is gone keeps) or
  `ActiveRequestHoldsScope`; the save, delete and reflection sinks already do. What a name or relative path resolves
  to asks `ActiveRequestPermitsReference` (inside the prefixes, or the engine's own: `/Script`, `/Engine`, engine
  plugins): path rooting (`McpClassifyProjectPath`, and `McpRootedContentPath`, which answers "" for a relative
  value outside, whatever is there; `McpRootedContentPathUnheld` is for code that judges itself or reads no request
  value), `McpLoadAsset`, `McpLoadCanonicalAsset`, `ResolveAssetPath`,
  `LoadBlueprintAsset` and the class, struct and enum lookups of `McpClassResolve.h` pass over the rest as absent.
  Outside a request, `PathWithinAny` asks the same of a given set of prefixes, and `PrefixSetKey` names that set
  whatever its order (what is counted per caller reach, live-state revisions and the change journal's cursor, is kept by it).
  A connection's principal is stale once `AuthorityRevision` moves (a settings edit, a token file replaced); a request
  compares with it, which reads the token file each call. A path that asks per log line uses `StatAuthorityRevision`,
  which stats the file and reads it only when the stat changed since the last read or lay within two seconds of it, or
  that read is two seconds old,
  so a replaced file is seen at the next line, and sees a settings edit at once. Both come from `Authority/`
  `McpAuthorityTable` (the token candidates and their revision; a test builds one on a token file of its own).
- `BridgeHelpers/Security/McpContentReference.h`: one string read as content (export text unwrapped, the paths a
  type spec, list or command holds, where each is written, list pieces), shared by the pre-queue scan,
  `Core/Security/McpResolvedPaths` and the reply confinement (`Core/Security/McpReplyJudge`).
- `BridgeHelpers/Properties/McpPropRefGuard.h`: both property writers (`ApplyJsonValueToProperty`, the reflection
  one) put a property back and refuse when a write adds a reference outside a path-restricted caller's paths and the
  engine's own (a struct's export text or JSON, a container element, a soft path), following a redirector's chain;
  references are counted per slot, so a second slot taking one the value already held is judged.
- `HandlerUtils/McpHandlerUtilsWorlds.h`: the editor's worlds as the active caller may see them (`HeldWorld` judges a
  world by its map through `ActiveRequestPermitsObject` and counts a level it withholds, never a preview or a
  probe's world; `GetEditorWorldUnheld` and `GetAllLevelActorsUnheld` are for bookkeeping and safety checks only,
  their users listed in a contract test); a handler that only asks whether a game runs uses `IsPlaySessionRunning`,
  never the worlds;
  an actor is judged by its own level, not its world (a sublevel's actors live in the persistent world);
  `EditorWindowsWithheld` keeps the editor's own windows from a path-restricted caller. `Core/Security/McpWriteBarrier`
  notes a request that was not given one and its reply says why (`ExplainWithheld`).
- `HandlerUtils/McpHandlerUtilsHeldAssets.h`: the asset registry as the active caller may see it (`GetHeldAssets`,
  `GetHeldSubPaths`): a number in a reply names no content the reply judge can read, so a listing, total or audit over
  the project enumerates through these and counts nothing of another team's. A referencer or dependency a reply follows
  or counts is held by `HeldPackage`, and text a search finds in content (a reference, a soft path in a string) by
  `HeldText`, before it is counted.
- `BridgeHelpers/Security/McpRedirectChain.h`: where a reference to a package leads through redirectors (`Read`, which
  reads a file the registry has not yet, `Follow` up to `MaxHops`), shared by `Core/Security/McpResolvedPaths` and the
  reference guard; a package it cannot read is `Unread`, refused like a chain that leaves the prefixes.
- `BridgeHelpers/Security/McpSecretMask.h`: `McpMaskSecrets` (free text) and `McpMaskSecretsDeep` (a JSON tree,
  a secret-named key's whole value) mask credentials before a reply, receipt or log line leaves; the key-name
  classifiers live in `McpSecretKeys.cpp`. Mask through these, never a local keyword list.
- `BridgeHelpers/Security/McpCommandValidate.h`: blocklist
  of `&&`, `||`, `;`, `|`, backtick, newline, CR for an argument handed to a tool (trace channels, a build), with `<` and
  `>` as well for a UBT argument. A console command is judged by the generated policy instead
  (`Domains/ConsoleCommand/McpConsolePolicy.generated.h`).
- `BridgeHelpers/Security/McpSafeReflectionTarget.h`: `IsAddressable` refuses an object in a `/Script` package
  (a native class or CDO, the plugin's own settings among them) and one outside a path-restricted caller's
  prefixes; the generic property handlers ask it before they read or write and refuse with `DenyCode()`.
- Hazardous editor ops (save/load/delete) live in `../Safety/`; include
  `Safety/McpSafeOperations.h`, which also declares the unqualified spellings
  (`McpSafeAssetSave`, `ScanPathSynchronous`, ...). See `../Safety/AGENTS.md`.

## CONVENTIONS

- SCS rule: Blueprint component templates must be owned by SCS nodes:
  `SCS->CreateNode()`, then `SCS->AddNode()` for a root or the parent node's
  `AddChildNode()` for a child (`McpAddScsNode` in
  `BridgeHelpers/Blueprints/McpScsLookup.h` does both). Do not attach templates ad hoc.
- Adding a handler is a Core/Domains concern; the registration flow lives in
  `../Core/AGENTS.md` and `../Domains/AGENTS.md`.
- Every local `Mcp*` include must resolve (contract test). Include the umbrella
  `McpHelpers.h` unless you need a single shard.

## ANTI-PATTERNS

- Top one: writing a domain-local copy of a reflection/path/JSON/response helper
  that already lives here. Reuse it.
- Reimplementing `McpConstantTimeTokenEquals` with `==` / `FString::Equals`.
- Hand-rolling `/Game` path validation instead of `McpProjectPaths.h`.
- Running a console command past the generated policy (`ConsoleCommandSecurity::IsBlockedCommand`), or handing a tool an argument `McpCommandValidate.h` has not seen.
- Building responses by hand when `McpHandlerUtilsResponses.h` exists.

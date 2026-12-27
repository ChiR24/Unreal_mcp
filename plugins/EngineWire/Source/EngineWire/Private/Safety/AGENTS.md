# Safety Wrappers (`Private/Safety/`)

Hazardous UE editor APIs live here behind wrappers. Every domain handler that saves, loads, or deletes must call these wrappers, never the raw API. Umbrella header `McpSafeOperations.h` includes the editor-gated subset. The wrappers sit in namespace `McpSafeOperations`; a few helpers are global (the render guard's `McpMovieRender...` pair, `McpWarnMissingReferences`, the deleted-mapping pair and `McpStepRestoresEnum`); log via `LogMcpSafeOperations` (`McpSafeOperationsLog.h`).

## WRAPPER TABLE

| Wrapper | Replaces | Prevents | Header |
|---------|----------|----------|--------|
| `McpSafeAssetSave` | `UPackage::SavePackage`, `FileHelpers::SaveDirtyPackages` | Picks the correct `RF_Public`/`RF_Standalone` asset object, falls back to the package save when the object save leaves no file, refuses transient/unsaved packages and all engine content (`/Engine/` and engine plugin content, shared by every project). Prevents corrupt saves and editor crashes. Before a package holding a texture is saved, runs a full texture streaming update, so the thumbnail's wait for the texture's streaming cannot apply queued removals partway through the streamer's update (UE 5.8.3 index-out-of-bounds stop after create_level). A handler that edits an asset in place still refuses engine content itself (`ENGINE_CONTENT`) before changing it in memory. | `McpSafeOperationsAssetSave.h` |
| `McpWarnMissingReferences` | an asset that saves or compiles cleanly while it references what will not resolve | Run by `McpSafeAssetSave` (after the save) and `McpCompileBlueprint` (after the compile): soft references on every object of the package (class default objects, which hold a Blueprint's variable defaults, included), at any depth through structs, lists, maps and sets, and a Blueprint's object/class pin defaults. A path nothing answers to is a warning in the calling reply (compile and save); a hard or soft reference into a package with no file on disk is one too, at save only. Reflection only, no Asset Registry query. | `McpMissingReferences.h` |
| `McpSafeLevelSave` | `FEditorFileUtils::SaveMap` | Rejects `/Temp/` and `/Engine/Transient` (`McpIsUnsavedLevelPath`: unsaved and transient levels cannot be saved; a saved level's name may contain `Untitled`). Prevents silent data loss. The refusal reason it reports is read from the save's own log through `FMcpLogCapture`, so a caller held to paths gets only what its own save logged. | `McpSafeOperationsLevelSave.h` |
| `McpSafeLoadMap` + `ResolveExpectedMapPackageName` | raw `UEngine::LoadMap` | Closes asset editors, asks for a garbage collection before the load (`ForceGarbageCollection`, which runs at the next opportunity, not before `LoadMap` returns; only after unloading a copy of the target that is already loaded does it collect on the spot), then loads through `FEditorFileUtils::LoadMap`. Prevents GC-vs-load races / editor lockup. | `McpSafeOperationsMapLoad.h` |
| `McpBlockingDirtyPackages` + `McpCountBlockingDirtyPackages`, `McpIsHeadlessEditor` | a level change while unsaved packages wait | The dirty packages a level load or open would prompt over (world packages first; engine content, which no save here writes, is not one), counted or listed, and whether the editor runs with no one to answer a prompt (unattended, a commandlet, `-nullrhi`): a load refuses over them instead of hanging on a dialog. | `McpSafeOperationsAssetSave.h` |
| `McpFindLevelFile` + `McpLevelFileNotFound` | a load of a level path with no file behind it | Finds `<Path>/<Name>/<Name>.umap`, else `<Path>.umap`, before a load; `LoadMap` on a level with no file crashed the editor ("Pure virtual not implemented"). The miss is one `FILE_NOT_FOUND` text and details; `manage_level` load is its caller today (`add_sublevel` keeps its own check and codes). | `McpSafeOperationsLevelFile.h` |
| `McpLoadMaterialWithFallback` | a null material where one is required | For code that must end with SOME material: falls back to `/Engine/EngineMaterials/*`. Not for a material the caller named: that one is loaded directly and a missing one refused, since a fallback would hide the error. | `McpSafeOperationsMaterial.h` |
| `DeleteWorldPackagesByPath` | direct `.umap` file delete | Unloads loaded packages first. Prevents dangling references. | `McpSafeOperationsWorldDelete.h` |
| `McpDeleteAssetAndFile` | bare `UEditorAssetLibrary::DeleteAsset` | The engine delete can succeed and leave the `.uasset` (a Blueprint loaded from disk came back on the next start). Removes a surviving file only once its package has unloaded; true only when the file is gone. For a caller held to paths, false before anything is deleted while a package outside them still uses the asset. | `McpSafeOperationsAssetDelete.h` |
| `McpSafeDeleteFolder` (+`FolderDeleteAssets.h`/`FolderDeleteVerify.h`) | `UEditorAssetLibrary::DeleteDirectory` | Partitions world vs non-world assets, switches away from open worlds, verifies afterwards. For a caller held to paths, false before anything is deleted while a package outside them uses an asset under the folder. | `McpSafeOperationsFolderDelete.h` |
| `IsAssetEditorOpen` + `OpenAssetEditorRefusal` | a direct write to an asset whose editor is open | That editor holds its own copy and writes it back over the asset when it closes: the write is reported, shown, then discarded. Refuse the write instead. | `McpSafeOperationsOpenEditorGuard.h` |
| `McpMovieRenderRunning` + `McpMovieRenderRunningMessage` | saving everything or restarting the editor during a Movie Render Queue job | A render keeps its sequence in a temporary state until the job ends; a save writes that state to disk and a restart cuts the render off. | `McpSafeOperationsRenderGuard.h` |
| `McpRemoveMappingsOfDeleted` | leaving a deleted Input Action's mappings in contexts that stay | Run by `McpQuiesceBeforeBatchDelete`: loaded Input Mapping Contexts outside the batch lose their mappings of actions in it (marked dirty). Otherwise the force delete only nulls each mapping's action, and a shared context keeps action-less mappings for good. | `McpDeletedInputMappings.h` |
| `UnloadLoadedPackagesForAssets` | delete-while-loaded | Finishes compilation for the batch's loaded objects, clears preview components and the selection, then unloads the packages (closing asset editors is `McpQuiesceBeforeBatchDelete`'s part). Prevents delete-while-compiling crashes. | `McpSafeOperationsDeleteCompilation.h` |
| `McpUndoneBlueprints::Watch` | nothing to call: the subsystem starts it | After each undo and redo every loaded Blueprint is put on the list of those it uses (`CachedDependents`). The engine undoes that list with the Blueprint, so the next compile left the code of one loaded since pointing at freed variables, and a reload or a Play closed the editor. | `Undo/McpUndoneBlueprints.h` |
| `FMcpEnumUndo` | `Enum->Modify()` inside a transaction (and the engine's enum edits, which call it) | Records an enum edit as one `FCommandChange` (values and reflected properties before and after, applied with `SetEnums`), the enum not transactional while the edit runs. From UE 5.7 applying a step that holds an enum's saved state asserts in `UEnum::FNameData::Initialize` and takes the editor down; `McpEnumChangeSteps()` lets the undo guard pass the steps it recorded; that guard, `McpStepRestoresEnum` (same header), is asked by every undo across steps: control_editor undo and redo, a restore point's rollback and the write barrier's. | `McpSafeOperationsEnumUndo.h` |

## WHEN TO ADD A NEW WRAPPER

Wrap a raw API when any of these hold:
- It can **crash** the editor (raw save/GC/map transition, delete while compiling).
- It can **corrupt** data (wrong object flags, unsaved package written).
- It can **lose** data silently (transient level saved, partial folder delete).
- It needs **pre/post verification** (unload before delete, verify-after-delete, fallback material).

If the raw call is safe and stateless, leave it alone. Do not wrap for style.

## CONVENTIONS

- All wrappers run on the game thread via the Core queue. Never call them from socket threads.
- Each wrapper owns its verification step (unload check, presence check, post-delete verify). Preserve it.
- Use `LogMcpSafeOperations` for all diagnostics; never strip a wrapper's verification to "simplify".
- 250 pure-line ceiling and ≤25 files per folder apply here too.

## AUTOMATED ENFORCEMENT

`UPackage::SavePackage` is **machine-enforced forbidden** in plugin source. Vitest reads the C++ text: `tests/unit/plugin/security_contracts.test.ts` scans every plugin source and fails if any file contains `UPackage::SavePackage`; the wrappers save through other engine paths. A raw call fails CI. This is not advisory.

## ANTI-PATTERNS

- Calling `UPackage::SavePackage`, `FEditorFileUtils::SaveMap` or `UEditorAssetLibrary::DeleteDirectory` directly from a domain handler.
- Reaching for `McpLoadMaterialWithFallback` when the caller named the material: load it and refuse a missing one.
- Hand-rolling save/load/delete outside `Private/Safety/`.
- Removing verification/cleanup from a wrapper to shorten it.
- Calling these wrappers from a socket/worker thread instead of the game-thread queue.
- Importing a raw UE save/delete symbol when a wrapper exists for the same job.

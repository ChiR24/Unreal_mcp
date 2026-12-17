/**
 * Source contracts for the open level: a caller held to some paths sees the level open in the editor, the game Play In
 * Editor runs, the selection and the level viewports only when that world's map lies inside its paths, and never the
 * editor's own windows.
 *
 * EngineWire.PathGate.OpenLevel proves the judgment; these fail if a handler reads a world around the one place that
 * judges it (McpHandlerUtilsWorlds), or if the reply stops saying why it was not given one.
 */

import { readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { productSources, sliceBetween } from './plugin-contract-fixtures.js';

const plugins = resolve(process.cwd(), 'plugins');
const privateRoot = join(plugins, 'EngineWire/Source/EngineWire/Private');
// A Windows checkout holds these sources with CRLF line endings; every reader below goes through strip.
const strip = (source: string): string => source.replace(/\r\n/gu, '\n').replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');
const code = (file: string): string => strip(readFileSync(join(privateRoot, file), 'utf8'));
// Where the last match of a global pattern starts, or -1.
const lastIndexOfPattern = (text: string, pattern: RegExp): number => [...text.matchAll(pattern)].at(-1)?.index ?? -1;

// Each way to the editor's worlds, its selection, its viewports or its windows as the engine holds them.
const DIRECT = {
  playWorld: /GEditor->PlayWorld/u,
  editorContext: /GetEditorWorldContext\(/u,
  pieContext: /GetPIEWorldContext\(/u,
  worldContexts: /GetWorldContexts\(/u,
  gWorld: /\bGWorld\b/u,
  levelActors: /->GetAllLevelActors\(/u,
  selectedActors: /GEditor->GetSelectedActors\(/u,
  selectedActorIterator: /GetSelectedActorIterator\(/u,
  currentClient: /GCurrentLevelEditingViewportClient/u,
  lastKeyClient: /GLastKeyLevelEditingViewportClient/u,
  levelViewportClients: /->GetLevelViewportClients\(/u,
  activeViewport: /->GetActiveViewport\(/u,
  pieViewport: /->GetPIEViewport\(/u,
  firstActiveViewport: /GetFirstActiveViewport\(/u,
  firstActiveLevelViewport: /GetFirstActiveLevelViewport\(/u,
  topLevelWindows: /GetTopLevelWindows\(/u,
  // The engine's game viewport client is the running game's (the editor has one only during Play).
  gameViewport: /->GameViewport\b/u,
  modalWindow: /GetActiveModalWindow\(/u,
  activeTopLevelWindow: /GetActiveTopLevelWindow\(/u,
  keyboardFocus: /GetKeyboardFocusedWidget\(/u,
} as const;
type Direct = keyof typeof DIRECT;

// Where one is read directly, per way, and why that shows a caller nothing of a world it may not see. A file allowed one
// way is still held to every other, and an entry no source needs any more fails too.
const JUDGES = 'the one place that judges';
const ALLOWED: Record<string, Partial<Record<Direct, string>>> = {
  'EngineWire/Source/EngineWire/Private/Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp': {
    playWorld: JUDGES,
    worldContexts: JUDGES,
    levelActors: JUDGES,
    selectedActors: JUDGES,
    currentClient: JUDGES,
    lastKeyClient: JUDGES,
    levelViewportClients: JUDGES,
    activeViewport: JUDGES,
    pieViewport: JUDGES,
  },
  'EngineWire/Source/EngineWire/Private/Foundation/McpLiveStateRevisionTracker.cpp': {
    selectedActors: "each caller reach's share of the selection, judged by that reach's prefixes outside any request",
  },
  'EngineWire/Source/EngineWire/Private/Foundation/Viewport/McpEditorViewportSupport.cpp': {
    currentClient: 'finds the active client for GetActiveEditorViewportClientForMcp, which holds it',
    activeViewport: 'finds the active client for GetActiveEditorViewportClientForMcp, which holds it',
    firstActiveViewport: 'finds the active client for GetActiveEditorViewportClientForMcp, which holds it',
  },
  'EngineWire/Source/EngineWire/Private/Foundation/Viewport/McpEditorScreenshotWindows.cpp': {
    topLevelWindows: 'the window list, withheld whole by EditorWindowsWithheld',
    modalWindow: 'which listed window is modal, the list withheld whole by EditorWindowsWithheld',
    activeTopLevelWindow: 'which listed window is active, the list withheld whole by EditorWindowsWithheld',
  },
  'EngineWire/Source/EngineWire/Private/Foundation/Render/McpViewportStats.h': {
    currentClient: 'whether a stat overlay is on, so a Stat command is not toggled off',
    lastKeyClient: 'whether a stat overlay is on, so a Stat command is not toggled off',
    gameViewport: 'whether a stat overlay is on, so a Stat command is not toggled off',
  },
  'EngineWire/Source/EngineWire/Private/Domains/ControlActor/Relations/McpLockActors.cpp': { currentClient: 'redraws the gizmo' },
  'EngineWire/Source/EngineWire/Private/Domains/ControlEditor/McpEditorViewportToggles.cpp': {
    currentClient: 'whether a viewport takes a stat',
    lastKeyClient: 'whether a viewport takes a stat',
    gameViewport: 'whether a viewport takes a stat',
    firstActiveLevelViewport: 'the immersive layout',
  },
  'EngineWire/Source/EngineWire/Private/Domains/ControlEditor/McpEditorViewMode.cpp': {
    firstActiveViewport: 'switches realtime drawing',
    gameViewport: "the running game's view mode, which set_view_mode sets while Play runs",
  },
  'EngineWire/Source/EngineWire/Private/Domains/ControlEditor/Selection/McpEditorSelection.cpp': {
    selectedActors: 'changes the selection; what the reply lists comes from GetSelectedActors',
  },
  'EngineWire/Source/EngineWire/Private/Domains/ControlEditor/Selection/McpSelectionDestroyed.cpp': {
    selectedActors: 'takes a destroyed actor out of the selection, whoever destroyed it; no reply reads it',
  },
  'EngineWire/Source/EngineWire/Private/Domains/BlueprintCreation/McpBPConvertActors.cpp': {
    selectedActorIterator: 'finds the instance this call placed',
  },
  'EngineWire/Source/EngineWire/Private/Domains/Play/McpSettle.cpp': { firstActiveViewport: 'the viewport a simulation runs in' },
  'EngineWire/Source/EngineWire/Private/Domains/Play/McpPlaySession.cpp': {
    firstActiveViewport: 'the viewport a play session draws into',
  },
  'EngineWire/Source/EngineWire/Private/Core/Swarm/McpSwarmCopy.cpp': {
    selectedActors: 'copies an actor through the clipboard with the selection put back, and reads back what a paste made',
  },
  'EngineWire/Source/EngineWire/Private/Core/Security/Names/McpForeignNames.cpp': {
    worldContexts: "the actor names in the worlds the judged caller is given, judged by that caller's paths, only to withhold them",
  },
  'EngineWire/Source/EngineWire/Private/Core/Requests/McpModalRefusal.cpp': {
    modalWindow: 'the dialog that blocks the editor, for the refusal of a call made while it is up',
  },
  'EngineWire/Source/EngineWire/Private/Core/Requests/McpProcessRequest.cpp': {
    modalWindow: 'whether a dialog blocks the editor, so the call is refused instead of run',
  },
  'EngineWireRuntime/Source/EngineWireRuntime/Private/McpRuntimeReads.cpp': {
    worldContexts: 'a running game: no editor, no caller',
  },
  'EngineWire/Source/EngineWirePhysics/Private/McpPhysicsRecipeBefore.cpp': {
    worldContexts: 'whether any world is in its tick, whoever\'s, before a Blueprint is read back from disk; no world reaches a reply',
  },
};

// The plugins' sources are listed once and each is read once: every case below scans all of them.
let listed: string[] | undefined;
const sources = (): string[] => (listed ??= productSources());
const read = new Map<string, string>();
const sourceOf = (file: string): string => {
  let text = read.get(file);
  if (text === undefined) {
    text = strip(readFileSync(join(plugins, file), 'utf8'));
    read.set(file, text);
  }
  return text;
};

// Bookkeeping and safety checks that must see the level whoever's it is. None puts the world in a reply: what two of
// them add are paths McpReplyScope confines (the unsaved list's level and its inOpenLevel flag on a row it keeps only
// inside the caller's paths, a branch merge's outside[]).
const UNHELD_USERS = [
  'Core/Journal/McpChangeJournalEvents.cpp', // forgets the actors of the level just opened
  'Core/Journal/McpChangeJournalRestartReplay.cpp', // whether a level withheld is open, never its name
  'Core/Journal/McpChangeJournalUnsaved.cpp', // which open level an unsaved actor file belongs to
  'Core/Security/McpWriteBarrier.cpp', // the open levels a write is judged against
  'Core/Swarm/McpSwarmBranch.cpp', // refuses a branch whose copies would land in a level outside the caller's paths
  'Core/Swarm/McpSwarmRollback.cpp', // the same for a rollback that puts deleted actors back
  'Core/Swarm/McpSwarmStore.cpp', // the level a branch shelf is kept under
  'Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h', // refreshes placed instances after a compile
  'Foundation/McpLiveStateRevisionTracker.cpp', // which level is current, for each caller's own level revision
  'Safety/McpSafeOperationsAssetDelete.h', // never deletes the open level's package
  'Safety/McpSafeOperationsFolderDeleteAssets.h', // leaves the open level before deleting its folder
  'Safety/McpSafeOperationsMapLoad.h', // which map is open before and after a load
  'Safety/McpSafeOperationsUnsavedLevels.h', // refuses a load over levels with unsaved changes
];

// Counts that must see every actor whoever's level holds it, naming only those the caller may see.
const UNHELD_ACTOR_USERS = [
  'Domains/Lighting/McpLightingSky.cpp', // every sky light's light adds up
];

const usersOf = (call: RegExp): string[] =>
  sources()
    .filter((file) => !/Foundation\/HandlerUtils\/McpHandlerUtilsWorlds\.(cpp|h)$/u.test(file))
    .filter((file) => call.test(sourceOf(file)))
    .map((file) => file.replace('EngineWire/Source/EngineWire/Private/', ''))
    .sort();

describe('a path-restricted caller sees the open level only when it lies inside its paths', () => {
  it('reaches the editor worlds, selection, viewports and windows only through McpHandlerUtilsWorlds', () => {
    const direct: string[] = [];
    const used = new Set<string>();
    for (const file of sources()) {
      const source = sourceOf(file);
      for (const [way, pattern] of Object.entries(DIRECT) as [Direct, RegExp][]) {
        if (!pattern.test(source)) continue;
        if (ALLOWED[file]?.[way]) used.add(`${file}: ${way}`);
        else direct.push(`${file}: ${way}`);
      }
    }
    expect(direct).toEqual([]);
    const stale = Object.entries(ALLOWED).flatMap(([file, ways]) =>
      Object.keys(ways).map((way) => `${file}: ${way}`).filter((entry) => !used.has(entry)),
    );
    expect(stale).toEqual([]);
  });

  it("gives the editor's own bookkeeping and safety checks the open level whoever asks, and nothing else", () => {
    const worlds = code('Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp');
    expect(sliceBetween(worlds, 'UWorld* GetEditorWorldUnheld()', '\n}\n')).not.toMatch(/HeldWorld\(/u);
    expect(sliceBetween(worlds, 'TArray<AActor*> GetAllLevelActorsUnheld()', '\n}\n')).not.toMatch(/HeldWorld\(|GetEditorWorld\(/u);
    expect(usersOf(/\bGetEditorWorldUnheld\(\)/u)).toEqual(UNHELD_USERS);
    expect(usersOf(/\bGetAllLevelActorsUnheld\(\)/u)).toEqual(UNHELD_ACTOR_USERS);
    // The sky light check counts every one, names only those the caller may see, and needs the level given first.
    const sky = sliceBetween(code('Domains/Lighting/McpLightingSky.cpp'), 'bool HandleEnsureSingleSkyLight(', '\n}\n');
    expect(sky.indexOf('McpHandlerUtils::GetEditorWorld()')).toBeGreaterThan(-1);
    expect(sky.indexOf('McpHandlerUtils::GetEditorWorld()')).toBeLessThan(sky.indexOf('GetAllLevelActorsUnheld()'));
    expect(sky).toMatch(/const TArray<AActor\*> Seen = SkyLights\.FilterByPredicate\([^;]*ActiveRequestPermitsObject\(Actor\)/u);
    expect(sky).not.toMatch(/for \(AActor\* SkyLight : SkyLights\)/u);
    // The level's one sky light outside the caller's paths: the branch answers and returns before anything names it or
    // writes to it, refusing a recapture or a name asked for.
    const outside = sky.indexOf('if (Kept && Seen.IsEmpty())');
    expect(outside).toBeGreaterThan(-1);
    const branch = sliceBetween(sky.slice(outside), 'if (Kept && Seen.IsEmpty())', '\n    }\n');
    expect(branch).toMatch(/PATH_NOT_PERMITTED[\s\S]*return true;[\s\S]*return true;/u);
    expect(branch).not.toMatch(/McpActorRef|SetActorLabel|RecaptureSky|AddVerification/u);
    expect(outside).toBeLessThan(sky.indexOf('SetActorLabel('));
    expect(outside).toBeLessThan(sky.indexOf('RecaptureSky('));
  });

  it('judges each world by its map, through the shared permit, and counts the levels it withholds', () => {
    const worlds = code('Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp');
    const held = sliceBetween(worlds, 'UWorld* HeldWorld(UWorld* World)', '\n}\n');
    expect(held).toMatch(/ActiveRequestPermitsObject\(World\)/u);
    // Only a level (the editor's, a game copied from one) is counted: a preview world is withheld without a word, and so
    // is one kept in the transient package (the navigation probe's).
    expect(held).toMatch(
      /const bool bLevel = World->WorldType == EWorldType::Editor \|\| World->WorldType == EWorldType::PIE \|\| World->WorldType == EWorldType::Game;\s*if \(bLevel && World->GetOutermost\(\) != GetTransientPackage\(\)\)\s*\{\s*\+\+GWorldsWithheld;\s*\}/u,
    );
    expect(held.match(/\+\+GWorldsWithheld/gu)).toHaveLength(1);
    for (const getter of ['UWorld* GetEditorWorld()', 'UWorld* GetPlayWorld()']) {
      expect(sliceBetween(worlds, getter, '\n}\n')).toMatch(/return HeldWorld\(/u);
    }
    for (const getter of [
      'TArray<const FWorldContext*> GetEngineWorldContexts()',
      'TArray<AActor*> GetSelectedActors()',
      'FLevelEditorViewportClient* GetLevelEditingViewportClient(',
      'TArray<FLevelEditorViewportClient*> GetLevelViewportClients()',
      'FViewport* GetActiveViewport()',
    ]) {
      expect(sliceBetween(worlds, getter, '\n}\n')).toMatch(/HeldWorld\(/u);
    }
    // An actor by its own level: its world is the persistent map's, whichever team's sublevel holds it.
    const all = sliceBetween(worlds, 'TArray<AActor*> GetAllLevelActors()', '\n}\n');
    expect(all).toMatch(/GetEditorWorld\(\)/u);
    expect(all).toMatch(/ActiveRequestPermitsObject\(Actor\)/u);
    expect(sliceBetween(worlds, 'TArray<AActor*> GetSelectedActors()', '\n}\n')).toMatch(
      /!HeldWorld\(Actor->GetWorld\(\)\) \|\| !McpCapabilityPrincipal::ActiveRequestPermitsObject\(Actor\)/u,
    );
    expect(sliceBetween(worlds, 'FViewport* GetPlayViewport()', '\n}\n')).toMatch(/GetPlayWorld\(\)/u);
    const support = code('Foundation/Viewport/McpEditorViewportSupport.cpp');
    expect(sliceBetween(support, 'FEditorViewportClient *GetActiveEditorViewportClientForMcp() {', '\n}\n')).toMatch(
      /McpHandlerUtils::HeldWorld\(Client->GetWorld\(\)\)/u,
    );
  });

  it("keeps the editor's own windows from such a caller", () => {
    expect(sliceBetween(code('Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp'), 'bool EditorWindowsWithheld()', '\n}\n')).toMatch(
      /ActiveRequestIsPathRestricted\(\)[\s\S]*\+\+GWorldsWithheld/u,
    );
    const windows = code('Foundation/Viewport/McpEditorScreenshotWindows.cpp');
    expect(sliceBetween(windows, 'void EnumerateEditorSlateWindowsForMcp(', '\n}\n')).toMatch(
      /OutWindows\.Reset\(\);\s*if \(McpHandlerUtils::EditorWindowsWithheld\(\)/u,
    );
    const read = sliceBetween(code('Domains/ControlEditor/EditorUi/McpEditorUiRead.cpp'), 'bool HandleRead(', '\n}\n');
    expect(read.indexOf('EditorWindowsWithheld()')).toBeGreaterThan(-1);
    expect(read.indexOf('EditorWindowsWithheld()')).toBeLessThan(read.indexOf('EnumerateEditorSlateWindowsForMcp('));
    const shot = code('Domains/ControlEditor/McpEditorScreenshot.cpp');
    const window = sliceBetween(shot, 'if (Mode == TEXT("full_editor_window")) {', 'FGlobalTabmanager::Get()->GetRootWindow()');
    expect(window).toMatch(/EditorWindowsWithheld\(\)[\s\S]*PathNotPermitted[\s\S]*return true;/u);
  });

  it('changes the selection only in a level the caller is given, keeping what it may not reach', () => {
    const select = code('Domains/ControlEditor/Selection/McpEditorSelection.cpp');
    expect(select.indexOf('if (!World)')).toBeGreaterThan(-1);
    expect(select.indexOf('if (!World)')).toBeLessThan(select.indexOf('GEditor->GetSelectedActors()'));
    expect(select).toMatch(/!bReplace \|\| !McpCapabilityPrincipal::ActiveRequestPermitsObject\(Actor\)/u);
    // Each clear keeps the engine call it replaced, flags and all: set_selected_actors SelectNone(false, false, false),
    // focus_actor SelectNone(true, true, false), the swarm paste SelectNone(false, true).
    expect(select).toMatch(/if \(bReplace\)\s*\{\s*McpHandlerUtils::DeselectReachableActors\(false, false, false\);/u);
    expect(select).toMatch(/McpHandlerUtils::DeselectReachableActors\([^;]*\);[\s\S]*GEditor->NoteSelectionChange\(\);/u);
    // One clear for every caller that empties the selection: an unrestricted caller gets the engine's own, flags as
    // given; for a held one another team's actors are selected again, BSP surfaces are deselected only in levels it may
    // reach (deselecting one modifies its level's model), and the editor is told when the call asks for it.
    const worlds = code('Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp');
    const clear = sliceBetween(worlds, 'TArray<AActor*> DeselectReachableActors(bool bNoteSelectionChange, bool bDeselectBSPSurfs, bool bWarnAboutManyActors)', '\n}\n');
    expect(clear).toMatch(/if \(!McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\)\s*\{\s*GEditor->SelectNone\(bNoteSelectionChange, bDeselectBSPSurfs, bWarnAboutManyActors\);\s*return Kept;/u);
    expect(clear).toMatch(/Kept\.RemoveAll\([^;]*McpCapabilityPrincipal::ActiveRequestPermitsObject\(Actor\)/u);
    expect(clear).toMatch(/GEditor->SelectNone\(false, false, bWarnAboutManyActors\);\s*for \(AActor\* Actor : Kept\)\s*\{\s*GEditor->SelectActor\(Actor, true, false, true\);/u);
    expect(clear).toMatch(/if \(bDeselectBSPSurfs\)\s*\{\s*DeselectReachableSurfaces\(\);/u);
    expect(clear).toMatch(/if \(bNoteSelectionChange\)\s*\{\s*GEditor->NoteSelectionChange\(\);/u);
    const surfaces = sliceBetween(worlds, 'static void DeselectReachableSurfaces()', '\n}\n');
    expect(surfaces).toMatch(/!McpCapabilityPrincipal::ActiveRequestPermitsObject\(World\)/u);
    expect(surfaces).toMatch(/!McpCapabilityPrincipal::ActiveRequestPermitsObject\(Level\)\)\s*\{\s*continue;/u);
    expect(surfaces).toMatch(/Model\.ModifySurf\(Index, false\);\s*Model\.Surfs\[Index\]\.PolyFlags &= ~PF_Selected;/u);
    const again = sliceBetween(worlds, 'void SelectKeptActorsAgain(const TArray<AActor*>& Kept)', '\n}\n');
    expect(again).toMatch(/GEditor->SelectActor\(Actor, true, false, true\);/u);
    expect(again).toMatch(/if \(Kept\.Num\(\) > 0\)\s*\{\s*GEditor->NoteSelectionChange\(\);/u);
    const focus = sliceBetween(code('Domains/ControlEditor/Camera/McpEditorCameraFocus.cpp'), 'HandleControlEditorFocusActor(', '\n}');
    expect(focus).toMatch(/McpHandlerUtils::DeselectReachableActors\(true, true, false\);\s*GEditor->SelectActor\(Target, true, true, true\);/u);
    const swarm = code('Core/Swarm/McpSwarmCopy.cpp');
    const paste = sliceBetween(swarm, 'TArray<AActor*> Paste(const FString& Text)', '\n}\n');
    expect(paste).toMatch(/const TArray<AActor\*> Kept = McpHandlerUtils::DeselectReachableActors\(false, true\);\s*GEditor->edactPasteSelected\(/u);
    // The paste deselects the kept actors with the rest and tells the editor of its own selection only.
    expect(paste.indexOf('McpHandlerUtils::SelectKeptActorsAgain(Kept);')).toBeGreaterThan(paste.indexOf('GEditor->edactPasteSelected('));
    const clears: string[] = [];
    for (const file of sources()) {
      if (/->SelectNone\(/u.test(sourceOf(file))) clears.push(file.replace('EngineWire/Source/EngineWire/Private/', ''));
    }
    // CopyText clears around its copy and puts the whole selection back; nothing else clears it but the helper, the
    // deletes' quiesce included.
    expect(clears.sort()).toEqual(['Core/Swarm/McpSwarmCopy.cpp', 'Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp']);
    expect(paste).not.toMatch(/SelectNone\(/u);
    // A copy taken on a held caller's delete deselects no BSP surface, in any level: deselecting one modifies its level.
    const copy = sliceBetween(swarm, 'FString CopyText(AActor& Actor)', '\n}\n');
    expect(copy.match(/GEditor->SelectNone\(/gu)?.length).toBeGreaterThan(0);
    expect(copy).not.toMatch(/SelectNone\([^,)]*,\s*true/u);
    expect(copy).not.toMatch(/ModifySurf\(|DeselectAllSurfaces/u);
    for (const file of ['Safety/McpSafeOperationsDeleteCompilation.h', 'Safety/McpSafeOperationsDeleteQuiesce.h', 'Safety/McpSafeOperationsAnimationDelete.h']) {
      expect(code(file)).toMatch(/McpHandlerUtils::DeselectReachableActors\(false, true, false\);/u);
    }
  });

  it("tells another team's open editors, previews and game apart from the caller's own", () => {
    // get_editor_focus judges each open asset and Blueprint before it makes a row, a headline or the count of them, as
    // every held read judges what it reaches: the caller's paths and the engine's own content.
    const focus = sliceBetween(code('Domains/Inspect/McpInspectEditorFocus.cpp'), 'bool HandleInspectEditorFocusAction(', '\n}\n');
    expect(focus).toMatch(/const auto Visible = \[\]\(const UObject \*\w+\) \{ return McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo\(\w+\); \};/u);
    expect(focus).not.toMatch(/ActiveRequestPermitsPath\(/u);
    expect(focus).toMatch(/Asset && Visible\(Asset\) \? Editors->FindEditorForAsset\(Asset, false\) : nullptr/u);
    expect(focus).toMatch(/if \(!Blueprint \|\| !Visible\(Blueprint\)\)\s*\{\s*continue;/u);
    // A game_viewport screenshot takes the running game's client from the world the caller is given, never the engine's.
    const shot = sliceBetween(code('Domains/Ui/McpUiScreenshot.cpp'), 'bool HandleScreenshotAction(', '\n}\n');
    expect(shot).toMatch(/UWorld \*PlayWorld = McpHandlerUtils::GetPlayWorld\(\);\s*UGameViewportClient \*ViewportClient = PlayWorld \? PlayWorld->GetGameViewport\(\) : nullptr;/u);
    // An SCS edit asks whether a game runs, not for the worlds (a Blueprint editor's own preview was counted withheld).
    const scs = sliceBetween(code('Domains/SCS/McpSCSHandlers.cpp'), 'UBlueprint *LoadScsBlueprint(', '\n}\n');
    expect(scs).toMatch(/if \(McpHandlerUtils::IsPlaySessionRunning\(\) \|\| GEditor->IsPlaySessionInProgress\(\)\)/u);
    expect(scs).not.toMatch(/GetEngineWorldContexts/u);
  });

  it('refuses an edit made in the editor during Play, and asks for the level only when the edit works in it', () => {
    const worlds = code('Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp');
    const edit = sliceBetween(worlds, 'FEditorEdit EditorEdit(bool bInLevel, const TCHAR* PlayMessage)', '\n}\n');
    expect(edit).toMatch(/if \(IsPlaySessionRunning\(\)\)\s*\{\s*Edit\.Code = TEXT\("PIE_ACTIVE"\);/u);
    expect(edit).toMatch(/else if \(bInLevel\)\s*\{\s*Edit\.World = GetEditorWorld\(\);\s*Edit\.Code = Edit\.World \? nullptr : TEXT\("NO_WORLD"\);/u);
    // A world missing or withheld folded into PIE_ACTIVE told a caller to stop a Play session that was not running, and
    // refused an asset made in its own folder because another team's level was open.
    const folded: string[] = [];
    for (const file of sources()) {
      const source = sourceOf(file);
      if (/if \(!World \|\| [^{]*IsPlaySessionRunning\(\)[^{]*\)\s*\{[^}]*?,\s*TEXT\("PIE_ACTIVE"\)\);/u.test(source)) folded.push(file);
    }
    expect(folded).toEqual([]);
    const users: Record<string, boolean> = {
      'EngineWireCloth/Source/EngineWireCloth/Private/Cloth/McpClothMake.cpp': false,
      'EngineWireCloth/Source/EngineWireCloth/Private/Cloth/McpClothDataflow.cpp': false,
      'EngineWireFlesh/Source/EngineWireFlesh/Private/Flesh/McpFleshMake.cpp': false,
      'EngineWireGroom/Source/EngineWireGroom/Private/Groom/McpGroomBind.cpp': true,
      'EngineWire/Source/EngineWirePhysics/Private/Destruction/McpDestructionMake.cpp': true,
      'EngineWire/Source/EngineWireWorld/Private/Usd/McpUsdActions.cpp': true,
      'EngineWire/Source/EngineWireCinematics/Private/Replay/McpReplayFix.cpp': true,
      'EngineWireChaosCache/Source/EngineWireChaosCache/Private/SimCache/McpSimCacheRecord.cpp': true,
    };
    for (const [file, bAlwaysInLevel] of Object.entries(users)) {
      const source = sourceOf(file);
      // Made assets alone (no actorName) never ask for the level.
      expect(source, file).toMatch(bAlwaysInLevel ? /McpHandlerUtils::EditorEdit\(true, /u : /McpHandlerUtils::EditorEdit\(!\w*(?:ActorName|GetJsonStringField\(Payload, TEXT\("actorName"\)\))\.IsEmpty\(\),/u);
      expect(source, file).not.toMatch(/McpHandlerUtils::GetEditorWorld\(\)/u);
    }
  });

  it('says why in the reply, before the reply is confined', () => {
    const barrier = code('Core/Security/McpWriteBarrier.cpp');
    expect(sliceBetween(barrier, 'FScope::FScope(', '\n}\n')).toMatch(/WithheldBefore = McpHandlerUtils::WorldsWithheld\(\)/u);
    expect(sliceBetween(barrier, 'FScope::~FScope()', '\n}\n')).toMatch(
      /WorldsWithheld\(\) != WithheldBefore[\s\S]*McpPrequeueGate::MarkRequestWithheld\(GWatched\)[\s\S]*GWatched\.Reset\(\)/u,
    );
    // Kept on the request's own record (reset when the id is reused, erased with the reply), never in a map by id.
    expect(barrier).not.toMatch(/GWithheld/u);
    const principals = code('Core/Security/McpRequestPrincipals.cpp');
    expect(sliceBetween(principals, 'struct FRequestRecord', '\n};\n')).toMatch(/bool bWithheld = false;/u);
    expect(sliceBetween(principals, 'bool Remember(', '\n}\n')).toMatch(/FRequestRecord Record;[\s\S]*RecordByRequest\(\)\.Add\(RequestId, MoveTemp\(Record\)\)/u);
    const explain = sliceBetween(barrier, 'void ExplainWithheld(', '\n}\n');
    // Only a failure for want of a world, viewport or Play session becomes a path refusal; any other keeps its code.
    expect(explain).toMatch(/if \(IsNoWorldCode\(Code\)\)\s*\{\s*Code = McpAuthorizationCodes::PathNotPermitted;/u);
    // A latent reply is told too: its watch ends before the reply is sent.
    const latent = code('Core/Requests/McpRunOutsideTicker.cpp');
    const watch = latent.slice(latent.indexOf('McpWriteBarrier::FScope WriteBarrier(RequestId)'), latent.indexOf('McpUndoLedger::Flush();'));
    expect(watch).toMatch(/Work\(\);\s*\}\s*$/u);
    const funnel = code('Core/Subsystem/EngineWireSubsystemResponses.cpp');
    const send = sliceBetween(funnel, 'void UEngineWireSubsystem::SendAutomationResponse(', '\n}\n');
    // Whether the request was given its world is read from its record before the record goes with the reply.
    const withheld = /(\w+)\s*=\s*McpPrequeueGate::IsRequestWithheld\s*\(\s*RequestId\s*\)/u.exec(send);
    expect(withheld).not.toBeNull();
    const read = withheld?.index ?? -1;
    expect(read).toBeLessThan(lastIndexOfPattern(send, /McpPrequeueGate::ForgetRequestPrincipal\s*\(\s*RequestId\s*\)/gu));
    // The reply says why when that read says so, after it is sanitized and any rollback has answered, and the message
    // and result it explains are the ones the reply's own confinement then judges.
    const at = send.search(new RegExp(String.raw`if\s*\(\s*${withheld?.[1] ?? '$^'}\s*\)\s*\{?\s*McpWriteBarrier::ExplainWithheld\s*\(`, 'u'));
    expect(at).toBeGreaterThan(read);
    expect(at).toBeGreaterThan(lastIndexOfPattern(send, /SanitizeEngineErrorForResponse\s*\(/gu));
    expect(at).toBeGreaterThan(send.search(/McpWriteBarrier::Rollback\s*\(/u));
    const explained = /McpWriteBarrier::ExplainWithheld\s*\(\s*\w+\s*,\s*(\w+)\s*,\s*\w+\s*,\s*(\w+)\s*\)/u.exec(send);
    expect(explained).not.toBeNull();
    const confined = new RegExp(String.raw`McpReplyScope::Confine\s*\(\s*\*\s*\w+\s*,\s*RequestId\s*,\s*${explained?.[1] ?? '$^'}\s*,\s*${explained?.[2] ?? '$^'}\s*\)`, 'gu');
    expect(at).toBeLessThan(lastIndexOfPattern(send, confined));
  });
});

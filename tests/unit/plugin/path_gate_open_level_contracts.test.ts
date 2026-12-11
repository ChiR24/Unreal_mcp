/**
 * Source contracts for the open level: a caller held to some paths sees the level open in the editor, the game Play In
 * Editor runs, the selection and the level viewports only when that world's map lies inside its paths, and never the
 * editor's own windows.
 *
 * EngineWire.PathGate.OpenLevel proves the judgment; these fail if a handler reads a world around the one place that
 * judges it (McpHandlerUtilsWorlds), or if the reply stops saying why it was not given one.
 */

import { readFileSync, readdirSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const plugins = resolve(process.cwd(), 'plugins');
const privateRoot = join(plugins, 'EngineWire/Source/EngineWire/Private');
const strip = (source: string): string => source.replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');
const code = (file: string): string => strip(readFileSync(join(privateRoot, file), 'utf8'));

// Each way to the editor's worlds, its selection, its viewports or its windows as the engine holds them.
const DIRECT = [
  /GEditor->PlayWorld/u,
  /GetEditorWorldContext\(/u,
  /GetPIEWorldContext\(/u,
  /GetWorldContexts\(/u,
  /\bGWorld\b/u,
  /->GetAllLevelActors\(/u,
  /GEditor->GetSelectedActors\(/u,
  /GetSelectedActorIterator\(/u,
  /GCurrentLevelEditingViewportClient/u,
  /GLastKeyLevelEditingViewportClient/u,
  /->GetLevelViewportClients\(/u,
  /->GetActiveViewport\(/u,
  /->GetPIEViewport\(/u,
  /GetFirstActiveViewport\(/u,
  /GetFirstActiveLevelViewport\(/u,
  /GetTopLevelWindows\(/u,
];

// Where one is read directly, and why that shows a caller nothing of a world it may not see.
const ALLOWED: Record<string, string> = {
  'EngineWire/Source/EngineWire/Private/Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp': 'the one place that judges',
  'EngineWire/Source/EngineWire/Private/Foundation/Viewport/McpEditorViewportSupport.cpp':
    'finds the active client for GetActiveEditorViewportClientForMcp, which holds it',
  'EngineWire/Source/EngineWire/Private/Foundation/Viewport/McpEditorScreenshotWindows.cpp':
    'the window list, withheld whole by EditorWindowsWithheld',
  'EngineWire/Source/EngineWire/Private/Foundation/Render/McpViewportStats.h': 'whether a stat overlay is on',
  'EngineWire/Source/EngineWire/Private/Domains/ControlActor/Relations/McpLockActors.cpp': 'redraws the gizmo',
  'EngineWire/Source/EngineWire/Private/Domains/ControlEditor/McpEditorViewportToggles.cpp':
    'whether a viewport takes a stat, and the immersive layout',
  'EngineWire/Source/EngineWire/Private/Domains/ControlEditor/McpEditorViewMode.cpp': 'switches realtime drawing',
  'EngineWire/Source/EngineWire/Private/Domains/ControlEditor/Selection/McpEditorSelection.cpp':
    'changes the selection; what the reply lists comes from GetSelectedActors',
  'EngineWire/Source/EngineWire/Private/Domains/BlueprintCreation/McpBPConvertActors.cpp':
    'finds the instance this call placed',
  'EngineWire/Source/EngineWire/Private/Domains/Play/McpSettle.cpp': 'the viewport a simulation runs in',
  'EngineWire/Source/EngineWire/Private/Domains/Play/McpPlaySession.cpp': 'the viewport a play session draws into',
  'EngineWire/Source/EngineWire/Private/Core/Subsystem/EngineWireSubsystemResponses.cpp':
    "the receipt's world, confined by McpReplyScope",
  'EngineWire/Source/EngineWire/Private/Core/Swarm/McpSwarmTrack.cpp':
    'copies the actor a call named through the clipboard, the selection put back',
  'EngineWire/Source/EngineWire/Private/Core/Swarm/McpSwarmBranch.cpp': 'the actor this call pasted',
  'EngineWireRuntime/Source/EngineWireRuntime/Private/McpRuntimeReads.cpp': 'a running game: no editor, no caller',
};

const sources = (): string[] =>
  readdirSync(plugins, { recursive: true, encoding: 'utf8' })
    .map((file) => file.replaceAll('\\', '/'))
    .filter((file) => /\.(cpp|h)$/u.test(file))
    .filter((file) => !/\/(Intermediate|Binaries|ThirdParty|Generated)\//u.test(file))
    .filter((file) => !/\/Tests\/|Tests\.cpp$/u.test(file));

// Bookkeeping and safety checks that must see the level whoever's it is; none of them puts it in a reply.
const UNHELD_USERS = [
  'Core/Journal/McpChangeJournalEvents.cpp', // forgets the actors of the level just opened
  'Core/Journal/McpChangeJournalUnsaved.cpp', // which open level an unsaved actor file belongs to
  'Core/Security/McpWriteBarrier.cpp', // the open levels a write is judged against
  'Core/Swarm/McpSwarmBranch.cpp', // refuses a branch whose copies would land in a level outside the caller's paths
  'Core/Swarm/McpSwarmRollback.cpp', // the same for a rollback that puts deleted actors back
  'Core/Swarm/McpSwarmStore.cpp', // the level a branch shelf is kept under
  'Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h', // refreshes placed instances after a compile
  'Safety/McpSafeOperationsAssetDelete.h', // never deletes the open level's package
  'Safety/McpSafeOperationsFolderDeleteAssets.h', // leaves the open level before deleting its folder
  'Safety/McpSafeOperationsMapLoad.h', // which map is open before and after a load
  'Safety/McpSafeOperationsUnsavedLevels.h', // refuses a load over levels with unsaved changes
];

describe('a path-restricted caller sees the open level only when it lies inside its paths', () => {
  it('reaches the editor worlds, selection, viewports and windows only through McpHandlerUtilsWorlds', () => {
    const direct: string[] = [];
    for (const file of sources()) {
      if (ALLOWED[file]) continue;
      const source = strip(readFileSync(join(plugins, file), 'utf8'));
      const hit = DIRECT.find((pattern) => pattern.test(source));
      if (hit) direct.push(`${file}: ${hit.source}`);
    }
    expect(direct).toEqual([]);
  });

  it("gives the editor's own bookkeeping and safety checks the open level whoever asks, and nothing else", () => {
    const unheld = 'Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp';
    expect(sliceBetween(code(unheld), 'UWorld* GetEditorWorldUnheld()', '\n}\n')).not.toMatch(/HeldWorld\(/u);
    const users: string[] = [];
    for (const file of sources()) {
      const source = strip(readFileSync(join(plugins, file), 'utf8'));
      if (/\bGetEditorWorldUnheld\(\)/u.test(source) && !file.endsWith(unheld) && !file.endsWith('McpHandlerUtilsWorlds.h')) {
        users.push(file.replace('EngineWire/Source/EngineWire/Private/', ''));
      }
    }
    expect(users.sort()).toEqual(UNHELD_USERS);
  });

  it('judges each world by its map, through the shared permit, and counts what it withholds', () => {
    const worlds = code('Foundation/HandlerUtils/McpHandlerUtilsWorlds.cpp');
    const held = sliceBetween(worlds, 'UWorld* HeldWorld(UWorld* World)', '\n}\n');
    expect(held).toMatch(/ActiveRequestPermitsObject\(World\)/u);
    expect(held).toMatch(/\+\+GWorldsWithheld/u);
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
    expect(sliceBetween(worlds, 'TArray<AActor*> GetAllLevelActors()', '\n}\n')).toMatch(/GetEditorWorld\(\)/u);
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
    expect(select).toMatch(/bReplace && !McpCapabilityPrincipal::ActiveRequestPermitsObject\(Actor\)/u);
    expect(select).toMatch(/if \(bReplace && !bKeepsOthers\)\s*\{\s*GEditor->SelectNone/u);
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
    const read = send.indexOf('const bool bWithheld = McpPrequeueGate::IsRequestWithheld(RequestId);');
    expect(read).toBeGreaterThan(-1);
    expect(read).toBeLessThan(send.lastIndexOf('McpPrequeueGate::ForgetRequestPrincipal(RequestId);'));
    const at = send.indexOf('if (bWithheld) { McpWriteBarrier::ExplainWithheld(bSuccess, EffectiveMessage, EffectiveErrorCode, EffectiveResult); }');
    expect(at).toBeGreaterThan(send.indexOf('SanitizeEngineErrorForResponse(EffectiveMessage)'));
    expect(at).toBeGreaterThan(send.indexOf('McpWriteBarrier::Rollback('));
    expect(at).toBeLessThan(send.indexOf('McpReplyScope::Confine('));
  });
});

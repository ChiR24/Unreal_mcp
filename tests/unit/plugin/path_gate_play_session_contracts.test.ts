/**
 * Source contracts for the Play session: a caller held to some paths never starts, ends, switches, re-times, redraws or
 * feeds a Play session whose world is withheld from it, its key and pointer input reaches no editor window, and latent
 * work goes on only in the world it was judged in.
 *
 * EngineWire.PathGate.PlaySession proves the refusals; these fail if an action that reaches a session through the engine
 * stops being listed in the one guard (Domains/Play/McpPlayGuard.cpp), if a dispatch entry stops calling it, or if a
 * new file makes such an engine call without an action of that list (or a reason) behind it.
 */

import { existsSync, readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { productSources, sliceBetween } from './plugin-contract-fixtures.js';

const plugins = resolve(process.cwd(), 'plugins');
const EW = 'EngineWire/Source/EngineWire/Private/';
const strip = (source: string): string =>
  source.replace(/\r\n?/gu, '\n').replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');
const code = (file: string): string => strip(readFileSync(join(plugins, file), 'utf8'));

// The engine calls that act on a Play session (or start one) whoever's it is.
const CALLS: Record<string, RegExp> = {
  endPlay: /RequestEndPlayMap\(/u,
  simulate: /RequestToggleBetweenPIEandSIE\(/u,
  startPlay: /\bRequest(?:Play|NetworkedPlay|Session)\w*\(|StartQueuedPlaySessionRequest\(/u,
  fixedStep: /FApp::Set(?:FixedDeltaTime|UseFixedTimeStep)\(|\b(?:HoldFixedStep(?:ForMcp)?|SetMcpClockStep)\(/u,
  pause: /\bSetGamePaused\(|\bSetGlobalTimeDilation\(|\bbDebug(?:Pause|FrameStep)Execution\s*=(?!=)|\b(?:Pause|Step)ByCall\(|->SetTimeDilation\(/u,
  gameViewport: /GameViewport->\w+\s*=(?!=)|GameViewport->(?:SetViewMode|EngineShowFlags)\b/u,
  slateInput: /(?:\.|->)Process(?!Event\b)\w+Event\(/u,
  loadMap: /\bMcpSafeLoadMap\(/u,
};

// Where each is called: the guard's actions that reach the file, or why it needs none.
const ALLOWED: Record<string, { calls: string[]; actions?: string[]; why?: string }> = {
  [`${EW}Domains/ControlEditor/McpEditorPlay.cpp`]: {
    calls: ['startPlay', 'pause'],
    actions: ['control_editor play', 'control_editor pause', 'control_editor resume',
      'control_editor step_frame', 'control_editor single_frame_step'],
  },
  [`${EW}Domains/ControlEditor/Session/McpEditorStop.cpp`]: { calls: ['endPlay'], actions: ['control_editor stop'] },
  [`${EW}Domains/ControlEditor/Session/McpEditorGameSpeed.cpp`]: {
    calls: ['pause'], actions: ['control_editor set_game_speed'],
  },
  [`${EW}Domains/ControlEditor/Session/McpEditorEject.cpp`]: {
    calls: ['simulate'], actions: ['control_editor eject', 'control_editor possess'],
  },
  [`${EW}Domains/ControlEditor/McpEditorPreferences.cpp`]: {
    calls: ['fixedStep'], actions: ['control_editor set_fixed_delta_time'],
  },
  [`${EW}Domains/ControlEditor/McpEditorViewMode.cpp`]: {
    calls: ['gameViewport'], actions: ['control_editor set_view_mode'],
  },
  [`${EW}Domains/ControlEditor/McpEditorInputRouting.cpp`]: {
    calls: ['slateInput'], actions: ['control_editor simulate_input'],
  },
  [`${EW}Domains/ControlEditor/Input/McpEditorPointer.cpp`]: {
    calls: ['slateInput'], actions: ['control_editor simulate_input'],
  },
  [`${EW}Domains/ControlEditor/McpEditorWidgetInput.cpp`]: {
    calls: ['slateInput'], actions: ['control_editor simulate_input'],
  },
  [`${EW}Domains/ControlActor/Motion/McpMotionPlay.cpp`]: {
    calls: ['endPlay', 'startPlay'], actions: ['control_actor sample_motion'],
  },
  [`${EW}Domains/ControlActor/McpActorMotionSample.cpp`]: {
    calls: ['fixedStep'], actions: ['control_actor sample_motion'],
  },
  [`${EW}Domains/Play/Through/McpPlayThrough.cpp`]: {
    calls: ['fixedStep'], actions: ['control_editor play_through'],
  },
  [`${EW}Domains/Play/McpSettle.cpp`]: {
    calls: ['endPlay', 'startPlay'], actions: ['control_actor settle_physics'],
  },
  [`${EW}Domains/Scripts/McpScriptAwait.cpp`]: {
    calls: ['endPlay'], why: 'a script that stops early ends the Play one of its own steps started (StartedByRequest), nobody else\'s',
  },
  [`${EW}Domains/Play/Tests/McpPlayTestsRun.cpp`]: {
    calls: ['endPlay', 'startPlay', 'fixedStep'], actions: ['control_editor run_play_tests'],
  },
  'EngineWireChaosCache/Source/EngineWireChaosCache/Private/SimCache/McpSimCacheRecord.cpp': {
    calls: ['endPlay', 'startPlay', 'fixedStep'], actions: ['animation_physics record_sim_cache'],
  },
  'EngineWire/Source/EngineWireRendering/Private/Domains/Effect/Juice/McpJuiceLive.cpp': {
    calls: ['fixedStep'], actions: ['manage_effect measure_juice'],
  },
  [`${EW}Domains/Level/Lifecycle/McpLevelLoad.cpp`]: {
    calls: ['loadMap'], actions: ['manage_level load', 'manage_level load_level', 'control_editor open_level'],
  },
  [`${EW}Domains/Level/Lifecycle/McpLevelCreate.cpp`]: { calls: ['loadMap'], actions: ['manage_level create_level'] },
  [`${EW}Domains/Level/Lifecycle/McpLevelSaveAs.cpp`]: { calls: ['loadMap'], why: 'refuses PIE_ACTIVE while Play runs' },
  [`${EW}Domains/LevelStructure/McpLevelStructureLevelCreation.cpp`]: {
    calls: ['loadMap'], actions: ['manage_level_structure create_level'],
  },
  [`${EW}Domains/AssetWorkflow/Optimization/McpAssetUnload.cpp`]: { calls: ['loadMap'], why: 'refuses PIE_ACTIVE while Play runs' },
  [`${EW}Domains/AssetWorkflow/Rename/McpAssetFolderMove.cpp`]: { calls: ['loadMap'], why: 'refuses PIE_ACTIVE while Play runs' },
  [`${EW}Domains/Lighting/McpLightingLevelBootstrap.cpp`]: { calls: ['loadMap'], why: 'refuses PIE_ACTIVE while Play runs' },
  [`${EW}Domains/LevelStructure/McpLevelStructureHlodBuild.cpp`]: { calls: ['loadMap'], why: 'refuses PIE_ACTIVE while Play runs' },
  [`${EW}Domains/Play/McpPlaySession.cpp`]: { calls: ['startPlay'], why: 'the Play request, called from the files above' },
  [`${EW}Domains/Play/McpPlaySession.h`]: { calls: ['startPlay', 'pause', 'fixedStep'], why: 'declares the Play request, the pause, the single step and the fixed step' },
  [`${EW}Domains/Play/McpPlayFilm.cpp`]: {
    calls: ['fixedStep'], why: 'the step play (filmFrameRate) and set_fixed_delta_time hold, called from the files above and let go as Play ends',
  },
  [`${EW}Domains/Play/McpPlayOwner.cpp`]: { calls: ['startPlay'], why: 'RequestSession, the one hand-over to the engine, called from the files above' },
  [`${EW}Domains/Play/McpPausedInput.cpp`]: { calls: ['pause'], why: 'the pause and the single step, called from McpEditorPlay.cpp above' },
  [`${EW}Safety/McpSafeOperationsMapLoad.h`]: { calls: ['endPlay', 'loadMap'], why: 'McpSafeLoadMap, called from the files above' },
  [`${EW}Foundation/Viewport/McpEditorScreenshotWindows.cpp`]: {
    calls: ['fixedStep'], why: 'HoldFixedStepForMcp, called from the files above',
  },
  [`${EW}Foundation/Viewport/McpEditorScreenshotSupport.h`]: { calls: ['fixedStep'], why: 'declares HoldFixedStepForMcp' },
  [`${EW}Domains/Sequence/MovieRender/McpSeqMRQCompletion.cpp`]: {
    calls: ['endPlay'], why: "cancels its own render's Play (Movie Render Queue's Play executor renders in it)",
  },
  'EngineWire/Source/EngineWireCinematics/Private/PhotoMode/McpPhotoModeProbe.cpp': {
    calls: ['pause'], why: 'pauses only the Play world judged for its caller at the start, pinned',
  },
};

const GUARD = `${EW}Domains/Play/McpPlayGuard.cpp`;
// The guard's table: "tool action" -> how it reaches a session.
const reaches = (): Map<string, string> => {
  const table = new Map<string, string>();
  const entry = /\{TEXT\("(\w+)"\), TEXT\("(\w+)"\), EReach::(Drives|Starts), (?:nullptr|TEXT\("(\w+)"\))(?:, TEXT\("(\w+)"\))?\}/gu;
  for (const [, tool, action, reach, startsWhen, sparedWhen] of code(GUARD).matchAll(entry)) {
    const key = `${tool} ${action}`;
    expect(table.has(key), `${key} is listed once`).toBe(false);
    const how = startsWhen ? `${reach} (starts with ${startsWhen})` : reach;
    table.set(key, sparedWhen ? `${how} (spared with ${sparedWhen})` : how);
  }
  return table;
};

describe('a caller held to some paths reaches a Play session only when its world is given to it', () => {
  it('refuses in both dispatch entries, after the resolved paths and before anything is admitted or run', () => {
    const dispatch = code(`${EW}Core/Requests/McpProcessRequest.cpp`);
    const inProcessAt = dispatch.indexOf('bool UEngineWireSubsystem::RunHandlerInProcess(');
    const direct = dispatch.slice(0, inProcessAt);
    const step = dispatch.slice(inProcessAt);
    for (const [name, body, runs] of [
      ['a dispatch', direct, Math.min(direct.indexOf('McpContracts::Admit('), direct.indexOf('AutomationHandlers.Find(Action)'))],
      ['a script step', step, step.indexOf('(*Handler)(RequestId, Action, Payload, Socket)')],
    ] as const) {
      expect(runs, name).toBeGreaterThan(-1);
      const guard = /if \(const FString (\w+) = McpPlayGuard::Refusal\(Action, Payload\); !\1\.IsEmpty\(\)\) \{([^{}]*)\}/u.exec(body);
      expect(guard, name).not.toBeNull();
      if (!guard) continue;
      expect(guard[2], name).toMatch(new RegExp(`SendAutomationError\\([^;]*\\b${guard[1]}\\b[^;]*McpResolvedPaths::RefusalCode\\(\\)`, 'u'));
      expect(guard[2], name).toMatch(/\breturn\b/u);
      expect(guard.index, name).toBeGreaterThan(body.indexOf('McpResolvedPaths::Refusal(Payload)'));
      expect(guard.index, name).toBeLessThan(runs);
    }
  });

  it('judges a running session by its own world and a start by the level it copies, for a held caller only', () => {
    const refusal = sliceBetween(code(GUARD), 'FString Refusal(const FString& Tool', '\n}\n');
    expect(refusal).toMatch(/!McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\)\s*\{\s*return FString\(\);/u);
    expect(refusal).toContain('McpConsolidatedActions::GetPayloadSubAction(Payload)');
    expect(refusal).toMatch(
      /McpHandlerUtils::IsPlaySessionRunning\(\) \? !McpHandlerUtils::GetPlayWorld\(\)\s*: bStarts && !McpHandlerUtils::GetEditorWorld\(\)/u,
    );
    expect(refusal).toMatch(/bWithheld \? FString\(McpHandlerUtils::WithheldEditorMessage\) : FString\(\)/u);
    // An action's spare field, read as its handler reads it, lets it through before the session is judged.
    expect(refusal).toMatch(/if \(!Found \|\| \(Found->SparedWhen && GetJsonBoolField\(Payload, Found->SparedWhen\)\)\)\s*\{\s*return FString\(\);/u);
  });

  it('spares only a level streamed into the editor world, which loads nothing over the session', () => {
    const table = reaches();
    for (const action of ['load', 'load_level']) {
      expect(table.get(`manage_level ${action}`), action).toBe('Drives (spared with streaming)');
    }
    // open_level drops streaming before it loads, so it is never spared; nothing else is.
    expect(table.get('control_editor open_level')).toBe('Drives');
    expect([...table.values()].filter((how) => how.includes('spared'))).toHaveLength(2);
    // The handler streams on the same field, through add_sublevel, before it can reach McpSafeLoadMap.
    const load = sliceBetween(code(`${EW}Domains/Level/Lifecycle/McpLevelLoad.cpp`), 'bool HandleLoadLevelAction(', '\n}\n');
    const streams = /Payload->TryGetBoolField\(TEXT\("streaming"\), (\w+)\);\s*if \(\1\) \{\s*return HandleAddSublevelAction\(/u.exec(load);
    expect(streams).not.toBeNull();
    expect(streams?.index ?? Infinity).toBeLessThan(load.indexOf('McpSafeLoadMap('));
    const open = sliceBetween(code(`${EW}Domains/ControlEditor/McpEditorHandlers.cpp`), 'if (LowerSub == TEXT("open_level"))', 'return McpLevelHandlers::HandleLoadLevelAction(');
    expect(open).toContain('Load->RemoveField(TEXT("streaming"));');
    // add_sublevel works in the editor's world as the caller is given it, and is not in the guard's table.
    expect(sliceBetween(code(`${EW}Domains/Level/World/McpLevelAddSublevel.cpp`), 'bool HandleAddSublevelAction(', '\n}\n')).toContain('McpHandlerUtils::GetEditorWorld()');
    expect(table.has('manage_level add_sublevel')).toBe(false);
  });

  it('lists every action that ends, switches, re-times, draws, feeds or starts a session', () => {
    const table = reaches();
    for (const key of ['control_editor play', 'animation_physics record_sim_cache']) {
      expect(table.get(key), key).toBe('Starts');
    }
    expect(table.get('control_actor sample_motion')).toBe('Drives (starts with startPlay)');
    for (const action of ['stop', 'eject', 'possess', 'pause', 'resume', 'step_frame', 'set_game_speed', 'set_fixed_delta_time',
      'set_camera_fov', 'set_view_mode', 'set_show_flags', 'simulate_input']) {
      expect(table.get(`control_editor ${action}`), action).toBe('Drives');
    }
  });

  it('makes the engine calls that act on a session only where a listed action, or a stated reason, stands behind them', () => {
    const table = reaches();
    const unlisted: string[] = [];
    const seen = new Map<string, Set<string>>();
    for (const file of productSources()) {
      const source = strip(readFileSync(join(plugins, file), 'utf8'));
      const hits = Object.entries(CALLS).filter(([, pattern]) => pattern.test(source)).map(([name]) => name);
      if (hits.length === 0) continue;
      seen.set(file, new Set(hits));
      const allowed = ALLOWED[file];
      for (const hit of hits) {
        if (!allowed?.calls.includes(hit)) unlisted.push(`${file}: ${CALLS[hit].source}`);
      }
    }
    expect(unlisted).toEqual([]);
    for (const [file, entry] of Object.entries(ALLOWED)) {
      expect(existsSync(join(plugins, file)), file).toBe(true);
      expect([...(seen.get(file) ?? [])].sort(), `${file} still makes the calls it is allowed`).toEqual([...entry.calls].sort());
      expect(Boolean(entry.why) !== Boolean(entry.actions), `${file} has actions or a reason`).toBe(true);
      for (const action of entry.actions ?? []) {
        expect(table.has(action), `${file}: ${action} is in the guard's table`).toBe(true);
      }
    }
  });

  it('says only why when a withheld session answers that there is none', () => {
    const explain = sliceBetween(code(`${EW}Core/Security/McpWriteBarrier.cpp`), 'void ExplainWithheld(', '\n}\n');
    expect(explain).toMatch(/const bool bSessionWithheld = IsNoSessionCode\(Code\) && McpHandlerUtils::IsPlaySessionRunning\(\);/u);
    expect(explain).toMatch(/Said\.IsEmpty\(\) \|\| bSessionWithheld \? FString\(McpHandlerUtils::WithheldEditorMessage\)/u);
  });

  it("keeps a held caller's keys and pointer out of the editor's windows", () => {
    const key = sliceBetween(code(`${EW}Domains/ControlEditor/McpEditorInputRouting.cpp`), 'bool SimulateKeyInputForMcp(', '\n}\n');
    const refused = key.indexOf('if (bToEditor && McpHandlerUtils::EditorWindowsWithheld())');
    expect(refused).toBeGreaterThan(-1);
    expect(refused).toBeLessThan(key.indexOf('ProcessKeyDownEvent('));
    expect(refused).toBeLessThan(key.indexOf('PressedTo.Add('));
    const pointer = code(`${EW}Domains/ControlEditor/Input/McpEditorPointer.cpp`);
    const lands = sliceBetween(pointer, 'bool LandsInPlayViewport(', '\n}\n');
    expect(lands).toContain('McpHandlerUtils::GetPlayWorld()');
    expect(lands).toContain('GetCursorCaptor()');
    const click = sliceBetween(pointer, 'bool SimulateMouseClickForMcp(', '\n}\n');
    const clickRefused = click.indexOf('if (!LandsInPlayViewport(Path) && McpHandlerUtils::EditorWindowsWithheld())');
    expect(clickRefused).toBeGreaterThan(-1);
    expect(clickRefused).toBeLessThan(click.indexOf('SetPosition('));
    expect(clickRefused).toBeLessThan(click.indexOf('.Process'));
    const move = sliceBetween(pointer, 'bool SimulateMouseMoveForMcp(', '\n}\n');
    const moveRefused = move.indexOf('if (McpHandlerUtils::EditorWindowsWithheld())');
    expect(moveRefused).toBeGreaterThan(move.indexOf('McpSimulateGameMouseMove('));
    expect(moveRefused).toBeLessThan(move.indexOf('.Process'));
    const focused = sliceBetween(code(`${EW}Domains/ControlEditor/McpEditorWidgetInput.cpp`), 'bool RouteKeyToFocusedPieWidgetForMcp(', '\n}\n');
    const focusCheck = focused.indexOf('HasUserFocusedDescendants(ViewportWidget');
    expect(focusCheck).toBeGreaterThan(-1);
    expect(focusCheck).toBeLessThan(focused.indexOf('.Process'));
    expect(focused).toContain('McpHandlerUtils::GetPlayWorld()');
  });

  it('answers a refused input as a path refusal, and lets a pressed key go unless a release was sent', () => {
    const handler = sliceBetween(code(`${EW}Domains/ControlEditor/McpEditorInput.cpp`), 'HandleControlEditorSimulateInput(', '\n}\n');
    const sent = handler.indexOf('bGiven = SimulateEditorInputForMcp(');
    expect(sent).toBeGreaterThan(-1);
    expect(handler.indexOf('CancelKeyReleaseForMcp(Key)')).toBeGreaterThan(sent);
    expect(handler).toMatch(/if \(bSuccess && !bPress\) \{\s*CancelKeyReleaseForMcp\(Key\);/u);
    expect(handler).toMatch(/if \(!bGiven\) \{\s*SendAutomationError\(Socket, RequestId, Message, McpAuthorizationCodes::PathNotPermitted\);/u);
  });

  it('keeps latent work in the world it was judged in', () => {
    const pin = code(`${EW}Foundation/Viewport/McpViewPin.h`);
    const still = sliceBetween(pin, 'bool Still() const', '}');
    expect(still).toContain('Open()');
    expect(still).toContain('World.IsValid()');
    expect(still).toMatch(/Client->GetWorld\(\) == World\.Get\(\)/u);
    const shot = code(`${EW}Domains/ControlEditor/Viewport/McpPathTracedShot.cpp`);
    expect(shot).toContain('Shot->View = FMcpViewPin(Client);');
    expect(sliceBetween(shot, 'bool Tick(const TSharedRef<FShot>& Shot)', '\n}\n')).toMatch(/!Shot->View\.Still\(\)[^;]*\)\s*\{\s*Fail\(\*Shot, TEXT\("VIEWPORT_CHANGED"\)/u);
    expect(code(`${EW}Domains/Performance/Budget/McpFrameBudget.cpp`)).toContain('Run->View = FMcpViewPin(Client);');
    expect(code(`${EW}Domains/Performance/Budget/McpFrameBudgetRun.cpp`)).toMatch(/!Run\.View\.Still\(\)[^;]*\)\s*\{\s*Fail\(Run, TEXT\("VIEWPORT_CHANGED"\)/u);
    const replay = code('EngineWire/Source/EngineWireCinematics/Private/Replay/McpReplayProbe.cpp');
    expect(sliceBetween(replay, 'void FProbe::Start(UWorld& World)', '\n}\n')).toContain('Game = World.GetGameInstance();');
    expect(sliceBetween(replay, 'bool FProbe::Tick(float)', '\n}\n')).toMatch(/Seen && Seen->GetGameInstance\(\) == Game\.Get\(\) \? Seen : nullptr/u);
    const photo = code('EngineWire/Source/EngineWireCinematics/Private/PhotoMode/McpPhotoModeProbe.cpp');
    expect(photo).toMatch(/UWorld\* World = Seen && Seen == Pinned\.Get\(\) \? Seen : nullptr;/u);
    expect(photo).toMatch(/if \(UWorld\* Live = Pinned\.Get\(\); Live && bWePaused\)/u);
    expect(photo).toContain('Probe->Pinned = World;');
  });
});

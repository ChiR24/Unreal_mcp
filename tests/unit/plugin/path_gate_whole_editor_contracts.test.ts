/**
 * Source contracts for capabilities that act on the whole editor or project: a caller held to content paths is refused
 * one (PATH_NOT_PERMITTED) before it is queued, by the stance its record declares (policy.heldCallers, from
 * records/held-callers.ts), and an extension record that declares none is refused when it changes something and names no
 * content path.
 *
 * EngineWire.PathGate.WholeEditor and EngineWire.PathGate.Shared.* prove the refusals; these fail if a piece stops
 * being wired: the check's place in the gate, the page cursor holding each page to it, the stance read fail closed, the
 * folded action looked up by the name the server resolved (never a client field), the record table reading content-path
 * keys as the gate does, the lease replies shown to a held caller through McpLeases::ShownTo, cancel_render judged by
 * who began the render, and run_recipe stamping the shared recipe file only for a caller not held to paths. A look is
 * kept only for the keepLook values the gate refuses a held caller, by one rule in every compiler that keeps one. The
 * last block holds the confined variants that name no content path to the caller's own (EngineWire.PathGate.LevelName,
 * .WorldEffect and .DispatchedParams prove them).
 */

import { readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { CONTENT_PATH_KEYS, NOT_CONTENT_PATH_KEYS } from '../../../src/tools/catalog/capabilities/records/held-callers.js';
import { sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const strip = (source: string): string => source.replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');
const code = (file: string): string => strip(readFileSync(join(privateRoot, file), 'utf8').replace(/\r\n?/gu, '\n'));

// The TEXT("...") strings of a static list in a source file, in order.
const quotedIn = (source: string, list: string): string[] => {
  const body = new RegExp(String.raw`${list}\s*\[\s*\]\s*=\s*\{([^}]*)\}`, 'u').exec(source)?.[1] ?? '';
  return [...body.matchAll(/TEXT\("([^"]+)"\)/gu)].map((match) => match[1] ?? '');
};

describe('a caller held to paths is refused what acts on the whole editor or project', () => {
  const gate = code('Core/Security/McpPrequeueGate.cpp');
  const policy = code('Core/Security/Records/McpPrequeueRecordPolicy.cpp');
  const demand = code('Core/Security/McpPrequeueDemand.cpp');
  const authorization = code('Foundation/McpCapabilityAuthorization.cpp');

  it('refuses it right after scope and before consent, so it is never asked to consent to what it may not run', () => {
    const authorize = sliceBetween(gate, 'FMcpAuthorizationDecision AuthorizeWithDemand(', '\n}\n');
    const scopeAt = authorize.search(/McpCapabilityAuthorization::CheckScope\s*\(/u);
    const heldAt = authorize.search(/McpCapabilityAuthorization::CheckHeldCallers\s*\(/u);
    const consentAt = authorize.search(/McpCapabilityAuthorization::CheckConsent\s*\(/u);
    expect(scopeAt).toBeGreaterThan(-1);
    expect(heldAt).toBeGreaterThan(scopeAt);
    expect(consentAt).toBeGreaterThan(heldAt);
    const check = sliceBetween(authorization, 'FMcpAuthorizationDecision CheckHeldCallers(', '\n}\n');
    expect(check).toMatch(/IsPathRestricted\s*\(\s*\)/u);
    expect(check).toMatch(/\.\s*HeldRefusedBy\b/u);
    expect(check).toContain('McpAuthorizationCodes::PathNotPermitted');
  });

  it('holds every page of a long result to it', () => {
    const execute = code('MCP/Transport/Methods/McpNativeTransportGatewayExecute.cpp');
    const scope = execute.search(/McpCapabilityAuthorization::CheckScope\s*\(\s*Principal\s*,\s*(\w+)\s*\)/u);
    const demandName = /McpCapabilityAuthorization::CheckScope\s*\(\s*Principal\s*,\s*(\w+)\s*\)/u.exec(execute)?.[1] ?? '$^';
    expect(scope).toBeGreaterThan(-1);
    expect(execute.slice(scope)).toMatch(new RegExp(String.raw`CheckHeldCallers\s*\(\s*Principal\s*,\s*${demandName}\s*\)`, 'u'));
  });

  it('reads the stance fail closed: no policy, an unknown stance, or none where one is needed refuses', () => {
    const refusal = sliceBetween(policy, 'FString HeldCallerRefusal(', '\n}\n');
    expect(refusal).toMatch(/if\s*\(\s*!\s*\w+\s*\.\s*Policy\s*\.\s*IsValid\s*\(\s*\)\s*\)\s*\{?\s*return\s+\w+\s*\.\s*Id\s*;/u);
    // Judged by the action that runs: a folded family's variant reads only the parameters it declares.
    expect(refusal).toMatch(/return\s+NeedsStance\s*\(\s*\w+\s*,\s*DispatchedParams\s*\(\s*\w+\s*,\s*Actions\s*\)\s*\)\s*\?\s*\w+\s*\.\s*Id\s*:\s*FString\s*\(\s*\)\s*;/u);
    expect(refusal).toMatch(/if\s*\(\s*\w+\s*!=\s*TEXT\s*\(\s*"confined"\s*\)\s*\)\s*\{?\s*return\s+\w+\s*\.\s*Id\s*;/u);
    // A folded family named with its selector is looked up by the member the selector picks, as execute dispatches it.
    expect(refusal).toMatch(/McpResolveDispatchAction\s*\(/u);
  });

  it('looks a folded action up by the name the server resolved, set by every gateway-plan route and by no client', () => {
    // The names a refusal is looked up by: the action NormalizeAction resolves and the request's ResolvedAction, never
    // the payload's own "action".
    const named = sliceBetween(demand, 'TArray<FString> NamedActions(', '\n}\n');
    expect(named).toMatch(/ResolveDispatchedAction\s*\(/u);
    expect(named).toMatch(/\.\s*ResolvedAction\b/u);
    expect(named).not.toMatch(/TEXT\s*\(\s*"action"\s*\)/u);
    // Both ways to a record set HeldRefusedBy from the record's policy with those names.
    expect([...demand.matchAll(/HeldRefusedBy\s*=\s*McpPrequeueRecordPolicy::HeldCallerRefusal\s*\(/gu)].length).toBe(2);
    for (const [file, routes] of [
      ['MCP/Transport/Methods/McpNativeTransportGatewayExecute.cpp', 2],
      ['Domains/Scripts/McpScriptCall.cpp', 1],
      ['Domains/SystemControl/Reprove/McpReproveRun.cpp', 1],
    ] as const) {
      expect([...code(file).matchAll(/\w+\s*\.\s*ResolvedAction\s*=\s*\w+\s*\.\s*LegacyAction\s*;/gu)].length, file).toBe(routes);
    }
    expect(code('Transport/Connection/McpConnectionManagerAuthority.cpp'), 'the bridge has no server-resolved action').not.toContain('ResolvedAction');
  });

  it("audits a held caller's own SaveGame classes and refuses it every caller's save files before they are read", () => {
    const audit = sliceBetween(code('Domains/SystemControl/SaveGames/McpSaveGameAuditHandler.cpp'), 'bool Handle(', '\n}\n');
    const refusedAt = audit.search(/McpLogReaders::RefuseWholeEditorRecord\s*\(/u);
    expect(refusedAt).toBeGreaterThan(-1);
    expect(refusedAt).toBeLessThan(audit.search(/ProjectSavedDir\s*\(\s*\)/u));
    expect(audit).toMatch(/ActiveRequestIsPathRestricted\s*\(\s*\)\s*\?\s*TArray<FString>\s*\{\s*TEXT\s*\(\s*"classes"\s*\)\s*\}/u);
  });

  it('refuses a held caller the Stat verbs that write, read or switch stats files for every caller, by console and as a stat to show', () => {
    const refusal = sliceBetween(code('Domains/ConsoleCommand/McpConsoleRefusal.h'), 'inline FString McpPathLimitedConsoleRefusal(', '\n}\n');
    const verbAt = refusal.search(/McpIsStatVerb\s*\(/u);
    expect(verbAt).toBeGreaterThan(-1);
    // Before the display commands, stat among them, are let through.
    expect(verbAt).toBeLessThan(refusal.search(/TEXT\s*\(\s*"viewmode"\s*\)/u));
    expect(sliceBetween(code('Domains/Performance/McpPerfProfiling.cpp'), 'bool IsValidStatCategory(', '\n}\n')).toMatch(/McpIsStatVerb\s*\(/u);
    // group is the whole word: a stat group whose name starts with it still shows.
    const verbs = sliceBetween(code('Foundation/Render/McpViewportStats.h'), 'inline bool McpIsStatVerb(', '\n}\n');
    expect(verbs).toMatch(/return\s+Name\s*\.\s*Equals\s*\(\s*TEXT\s*\(\s*"group"\s*\)\s*,\s*ESearchCase::IgnoreCase\s*\)\s*;/u);
  });

  it("tells a held caller nothing of other callers' leases outside its paths, and leases it only by path", () => {
    // The gate's refusal is worded for the caller it refuses, not from the holder's identity alone.
    expect(gate).toMatch(/McpLeases::Refusal\s*\(\s*Principal\s*,/u);
    const handler = sliceBetween(code('Core/Swarm/McpLeaseHandler.cpp'), 'bool HandleLease(', '\n}\n');
    expect(handler).not.toMatch(/McpLeases::ToJson\s*\(\s*(?:All|Conflicts|Leases)\b/u);
    for (const field of ['leases', 'conflicts']) {
      expect(handler).toMatch(new RegExp(String.raw`SetArrayField\s*\(\s*TEXT\s*\(\s*"${field}"\s*\)\s*,\s*(\w+)\s*\)`, 'u'));
    }
    // Every list it is shown, and the count it is told, come from ShownTo.
    expect(handler.match(/McpLeases::ShownTo\s*\(/gu)?.length).toBe(2);
    expect(handler).not.toMatch(/\b(?:All|Conflicts)\s*\.\s*Num\s*\(/u);
    const labelAt = handler.search(/IsPathRestricted\s*\(\s*\)\s*&&\s*Targets\s*\.\s*ContainsByPredicate/u);
    expect(labelAt).toBeGreaterThan(-1);
    expect(labelAt).toBeLessThan(handler.search(/McpLeases::Acquire\s*\(/u));
  });

  it("stops only a held caller's own render, and leaves the recipe file alone on its run", () => {
    const render = 'Domains/Sequence/MovieRender/';
    const cancel = sliceBetween(code(`${render}McpSeqMRQJobCreation.cpp`), 'bool HandleCancelRender(', '\n}\n');
    const judgedAt = cancel.search(/MayStopRender\s*\(\s*Caller\s*,\s*Executor\s*\)/u);
    expect(judgedAt).toBeGreaterThan(-1);
    expect(judgedAt).toBeLessThan(cancel.search(/CancelAllJobs\s*\(/u));
    const completion = code(`${render}McpSeqMRQCompletion.cpp`);
    expect(sliceBetween(completion, 'bool TryAcquireRenderStartOwnership(', '\n}\n')).toMatch(/McpCapabilityPrincipal::CallOwner\s*\(/u);
    // Who began it outlives the call's wait: a render its cancellation did not stop in time is still its caller's.
    expect(sliceBetween(completion, 'void ReleaseRenderStartOwnership(', '\n}\n')).not.toMatch(/\bStarted(?:Executor|By)\b/u);
    const may = sliceBetween(completion, 'bool MayStopRender(', '\n}\n');
    expect(may).toMatch(/StartedExecutor\s*\.\s*Get\s*\(\s*\)\s*==\s*Executor/u);
    expect(may).toMatch(/IsPathRestricted\s*\(\s*\)/u);
    expect(may).toMatch(/McpCapabilityPrincipal::CallOwner\s*\(\s*\*\s*Caller\s*\)/u);
    const run = sliceBetween(code('Domains/Scripts/McpRecipes.cpp'), 'bool HandleRun(', '\n}\n');
    expect(run).toMatch(/HandleRunScript\s*\([^;]*StampWhenRun\s*\(/u);
    expect(run).not.toMatch(/\bStore\s*\(/u);
    const stamp = sliceBetween(code('Domains/Scripts/McpRecipeTrials.cpp'), 'TFunction<void(bool)> StampWhenRun(', '\n}\n');
    const heldAt = stamp.search(/ActiveRequestIsPathRestricted\s*\(\s*\)/u);
    expect(heldAt).toBeGreaterThan(-1);
    expect(heldAt).toBeLessThan(stamp.search(/\bStore\s*\(/u));
  });

  it('changes which jobs the render queue holds or has enabled only while no render runs', () => {
    const render = 'Domains/Sequence/MovieRender/';
    const idle = sliceBetween(code(`${render}McpSeqMRQJobCreation.cpp`), 'UMoviePipelineQueueSubsystem *ResolveIdleQueueSubsystem(', '\n}\n');
    expect(idle).toMatch(/GetActiveExecutor\s*\(\s*\)\s*\|\|\s*QueueSubsystem\s*->\s*IsRendering\s*\(\s*\)/u);
    expect(idle).toMatch(/TEXT\s*\(\s*"MRQ_ALREADY_RENDERING"\s*\)/u);
    for (const [file, handler, change] of [
      ['McpSeqMRQJobCreation.cpp', 'HandleCreateRenderJob', /CreateJobFromSequence\s*\(/u],
      ['McpSeqMRQJobCreation.cpp', 'HandleRemoveRenderJob', /DeleteJob\s*\(/u],
      ['McpSeqMRQExecution.cpp', 'HandleQueueRender', /SetIsEnabled\s*\(/u],
    ] as const) {
      const body = sliceBetween(code(`${render}${file}`), `bool ${handler}(`, '\n}\n');
      const askedAt = body.search(/ResolveIdleQueueSubsystem\s*\(/u);
      expect(askedAt, handler).toBeGreaterThan(-1);
      expect(askedAt, handler).toBeLessThan(body.search(change));
    }
    // The flags a render overrode go back when its executor is over, not when the call that started it ends.
    const teardown = sliceBetween(code(`${render}McpSeqMRQCompletion.cpp`), 'void DiscardPreparedRenderStart(', '\n}\n');
    expect(teardown).toMatch(/if\s*\(\s*Executor\s*&&\s*!\s*State\s*->\s*bExecutorFinished\s*\)\s*Executor\s*->\s*OnExecutorFinished\s*\(\s*\)\s*\.\s*AddLambda\s*\([^;]*RestoreJobEnabledStates/u);
  });

  it('keeps a look only when keepLook is true or a name, in every compiler that takes it', () => {
    const rendering = '../../EngineWireRendering/Private/Domains/';
    const look = code(`${rendering}Lighting/Mood/McpLightingMoodLook.cpp`);
    expect(sliceBetween(look, 'bool AsksToKeepLook(', '\n}\n')).toMatch(
      /Asked->Type\s*==\s*EJson::String\s*\|\|\s*\(\s*Asked->Type\s*==\s*EJson::Boolean\s*&&\s*Asked->AsBool\s*\(\s*\)\s*\)/u);
    expect(sliceBetween(look, 'TSharedPtr<FJsonObject> KeepLook(', '\n}\n')).toMatch(/^[^;]*\{\s*if\s*\(\s*!AsksToKeepLook\s*\(\s*Payload\s*\)\s*\)\s*\{\s*return nullptr;/u);
    for (const file of ['Lighting/Mood/McpLightingMoodHandlers.cpp', 'Lighting/Volumetric/McpVolumetricLightingHandlers.cpp', 'Toon/McpToonLookHandlers.cpp', 'Glass/McpGlassHandlers.cpp']) {
      const handlers = code(`${rendering}${file}`);
      expect(handlers, file).toMatch(/if\s*\(\s*(?:McpLightingMood::)?AsksToKeepLook\s*\(\s*Payload\s*\)\s*\)/u);
      expect(handlers, file).not.toMatch(/(?:HasField|TryGetField)\s*\(\s*TEXT\s*\(\s*"keepLook"/u);
    }
  });

  it('the record table reads content-path keys exactly as the gate does', () => {
    const scan = code('Foundation/McpCapabilityPathScan.cpp');
    expect([...CONTENT_PATH_KEYS]).toEqual(quotedIn(scan, 'PathKeys'));
    expect([...NOT_CONTENT_PATH_KEYS]).toEqual(quotedIn(scan, 'NotContent'));
    expect(scan, 'the gate excludes by suffix, as isContentPathKey does').toMatch(/\.\s*EndsWith\s*\(/u);
  });
});

describe("a confined variant that names no content path reaches nothing past the caller's own", () => {
  it('judges a level it roots by hand before the disk is asked, and passes over a streamed level outside', () => {
    const world = code('Domains/LevelStructure/McpLevelStructureEditorWorld.cpp');
    const may = sliceBetween(world, 'bool MayLookForLevelAt(', '\n}\n');
    for (const asked of [/ActiveRequestPermitsPath\s*\(\s*Package\s*\)/u, /Contains\s*\(\s*TEXT\s*\(\s*"\.\."\s*\)\s*\)/u, /McpRedirectChain::Follow\s*\(/u]) {
      expect(may).toMatch(asked);
    }
    const find = sliceBetween(world, 'ULevelStreaming* FindOrAddStreamingLevelOrReply(', '\n}\n');
    const judgedAt = find.search(/MayLookForLevelAt\s*\(\s*Candidate\s*\)/u);
    expect(judgedAt).toBeGreaterThan(-1);
    expect(judgedAt).toBeLessThan(find.search(/DoesPackageExist\s*\(/u));
    const streamed = code('Domains/Level/World/McpLevelWorld.cpp');
    expect(sliceBetween(streamed, 'TArray<ULevelStreaming*> FindStreamingLevels(', '\n}\n')).toMatch(
      /if\s*\(\s*!\s*MayReachStreamed\s*\(\s*\*Streaming\s*\)\s*\)\s*\{\s*continue;/u);
    // The sublevels a removal's refusal names are judged by the same check.
    expect(code('Domains/Level/World/McpLevelRemoveSublevel.cpp')).toMatch(
      /if\s*\(\s*Streaming\s*&&\s*IsUserSublevel\s*\(\s*Streaming\s*\)\s*&&\s*MayReachStreamed\s*\(\s*\*Streaming\s*\)\s*\)\s*\{\s*Paths\.Add/u);
    // Its entry's name, the level it has loaded and where a redirector at that name leads.
    const reach = sliceBetween(streamed, 'bool MayReachStreamed(', '\n}\n');
    for (const asked of [/ActiveRequestPermitsPath\s*\(\s*Package\s*\)/u, /ActiveRequestPermitsObject\s*\(\s*Streaming\.GetLoadedLevel\s*\(/u, /McpRedirectChain::Follow\s*\(/u]) {
      expect(reach).toMatch(asked);
    }
  });

  it("refuses the PCG world grid before anything is set, and leaves one component's open", () => {
    const grid = sliceBetween(code('../../EngineWirePCG/Private/McpPCGComponentActions.cpp'), 'bool HandleSetPCGPartitionGridSize(', '\n}\n');
    const componentAt = grid.search(/return\s+HandleSetComponentGridSize\s*\(/u);
    const refusedAt = grid.search(/ActiveRequestIsPathRestricted\s*\(\s*\)/u);
    expect(componentAt).toBeGreaterThan(-1);
    expect(refusedAt).toBeGreaterThan(componentAt);
    expect(refusedAt).toBeLessThan(grid.search(/HandleSetWorldGridSize\s*\(/u));
  });

  it("refuses a flicker whose materials lie outside the caller's paths before it looks for them", () => {
    const flicker = sliceBetween(code('Domains/ControlActor/Materials/McpLightFlicker.cpp'), 'bool Handle(', '\n}\n');
    const refusedAt = flicker.search(/bOn\s*&&\s*!\s*McpCapabilityPrincipal::ActiveRequestPermitsPath\s*\(/u);
    expect(refusedAt).toBeGreaterThan(-1);
    expect(refusedAt).toBeLessThan(flicker.search(/FindOrMakeInstance\s*\(/u));
  });

  it("judges an old name a family took in as the variant it pins, or the selector's default", () => {
    const policy = code('Core/Security/Records/McpPrequeueRecordPolicy.cpp');
    const variants = sliceBetween(policy, 'void AddVariantsOf(', '\n}\n');
    expect(variants).toMatch(/McpFindLegacyPair\s*\(/u);
    expect(variants).toMatch(/FoldedPins\s*->\s*TryGetStringField\s*\(\s*Record\s*\.\s*DispatchBySelector\b/u);
    expect(variants).toMatch(/TEXT\s*\(\s*"default"\s*\)/u);
    expect(sliceBetween(policy, 'FDispatchedParams DispatchedParams(', '\n}\n')).toMatch(/AddVariantsOf\s*\(/u);
    expect(sliceBetween(policy, 'FString HeldCallerRefusal(', '\n}\n')).toMatch(/AddVariantsOf\s*\(/u);
  });
});

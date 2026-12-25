/**
 * Source contracts for when and under what key the write barrier settles a path-restricted caller's request.
 *
 * EngineWire.PathGate.WriteBarrierSettle and EngineWire.PathGate.WriteBarrierEnum prove the behaviour; these fail if a
 * piece stops being wired: a request's record is filed and found by one key (its whole id and which request under it is
 * open), a client never picks an id that reads as a step of another request, the bracket settles the barrier as it ends
 * while the request's own steps are still on top, a script and a watch stop at a breach, the barrier's undo never applies
 * a step that holds an enum's saved state, its refusal counts nothing outside the caller's paths, and nothing of it is
 * read off the game thread. EngineWire.PathGate.FollowedDefaults proves a write to a default that copies outside the
 * caller's paths follow is refused before anything changes, EngineWire.PathGate.ScsReach that a component edit is
 * refused only for an outside copy that would take what it writes, and EngineWire.PathGate.VariableReach that a new
 * variable's default reaches the copies only through the compile; these pin where each such write checks.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    .replace(/\r\n/gu, '\n')
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '');
const barrier = (): string => code('Core/Security/McpWriteBarrier.cpp');

describe('a request is the barrier\'s key whole, and only the server makes step ids', () => {
  it('the bridge refuses a client requestId holding #, before anything is kept or run for it', () => {
    const intake = code('Transport/Connection/McpConnectionManagerMessages.cpp');
    const refuse = intake.indexOf('if (RequestId.Contains(TEXT("#"))) {');
    expect(refuse).toBeGreaterThan(intake.indexOf('TEXT("HANDSHAKE_REQUIRED")'));
    expect(intake.indexOf('TEXT("INVALID_REQUEST_ID")', refuse)).toBeGreaterThan(refuse);
    expect(refuse).toBeLessThan(intake.indexOf('McpPrequeueGate::FindRequestPrincipal(RequestId, InFlight)'));
    expect(refuse).toBeLessThan(intake.indexOf('AuthorizeAutomationRequest(Socket, RootObj)'));
  });

  it('files and finds a record by one key: the whole id and which request under it is open', () => {
    const source = barrier();
    expect(source).not.toMatch(/#step|TEXT\("#"\)/u);
    expect(sliceBetween(source, 'FScope::FScope(', '\n}\n')).toMatch(/GWatched = RequestId;/u);
    const key = sliceBetween(source, 'FRecord* RecordOf(const FString& RequestId, const bool bFile)', '\n}\n');
    expect(key).toMatch(/McpPrequeueGate::RequestSerial\(RequestId\)/u);
    expect(key).toMatch(/Each\.Serial == Serial && Each\.RequestId\.Equals\(RequestId, ESearchCase::CaseSensitive\)/u);
    expect(sliceBetween(source, 'void OnPackageDirtied(', '\n}\n')).toMatch(/RecordOf\(GWatched, true\)->Outside\.AddUnique\(Path\)/u);
    for (const reader of ['void SettleBracket(', 'bool Breached(', 'bool Rollback(']) {
      expect(sliceBetween(source, reader, '\n}\n')).toMatch(/RecordOf\(RequestId, false\)/u);
    }
  });

  it('runs late work inline only for a step the server recorded for the open request', () => {
    const latent = code('Core/Requests/McpRunOutsideTicker.cpp');
    expect(latent).toMatch(/RequestId\.Equals\(Open, ESearchCase::CaseSensitive\) \|\| McpPrequeueGate::IsStepRequest\(RequestId, Open\)/u);
    expect(latent).not.toMatch(/#step/u);
    expect(code('Domains/Scripts/McpScriptCall.cpp')).toContain('McpPrequeueGate::RememberStepPrincipal(StepId, RequestId, Principal)');
    const principals = code('Core/Security/McpRequestPrincipals.cpp');
    expect(sliceBetween(principals, 'bool IsStepRequest(', '\n}\n')).toMatch(/Parent->Serial == Step->ParentSerial/u);
  });
});

describe('the barrier settles as the bracket ends, and what runs on stops', () => {
  it('settles right after the held reply went, in a dispatch and in latent work', () => {
    for (const file of ['Core/Requests/McpProcessRequest.cpp', 'Core/Requests/McpRunOutsideTicker.cpp']) {
      expect(code(file)).toMatch(/McpUndoLedger::Flush\(\);\s*McpWriteBarrier::SettleBracket\(RequestId\);/u);
    }
  });

  it('undoes only steps the request left in the bracket open now, never past them', () => {
    const undo = sliceBetween(barrier(), 'void UndoBracket(', '\n}\n');
    expect(undo).toMatch(/McpUndoLedger::IsBracketStep\(Top->GetContext\(\)\.TransactionId, RequestId\)/u);
    expect(undo).not.toMatch(/IsStepOf/u);
  });

  it('refuses a step\'s reply before a batch or script captures it', () => {
    const send = sliceBetween(code('Core/Subsystem/EngineWireSubsystemResponses.cpp'), 'void UEngineWireSubsystem::SendAutomationResponse(', '\n}\n');
    const rollback = send.indexOf('McpWriteBarrier::Rollback(RequestId');
    expect(rollback).toBeGreaterThan(send.indexOf('McpUndoLedger::Hold(RequestId'));
    expect(rollback).toBeLessThan(send.indexOf('Capture.DropAbandoned(RequestId)'));
    expect(rollback).toBeLessThan(send.indexOf('Capture.IsCapturing(RequestId)'));
  });

  it('stops a script at the step that breached, and answers a watched write at once', () => {
    const script = code('Domains/Scripts/McpScriptCall.cpp');
    // The first return after the step's reply is judged asks for both; what stands between only words a failure.
    expect(script).toMatch(
      /const bool bDone = Settle\(Reply, Subsystem\.GetCapturedErrorCount\(\) - ErrorsBefore, [^;]*\);(?:(?!\breturn\b)[\s\S])*return bDone && Contained\(\);/u,
    );
    expect(script).toMatch(/if \(!Settle\(Reply, Reply\.LoggedErrors\.Num\(\), [^)]*\) \|\| !Contained\(\)\)/u);
    expect(sliceBetween(script, 'bool FRunner::Contained()', '\n}\n')).toMatch(
      /McpWriteBarrier::Breached\(RequestId\)[\s\S]*McpAuthorizationCodes::PathNotPermitted[\s\S]*return Fail\(/u,
    );
    const watch = sliceBetween(code('Domains/Property/McpPropObjectWatch.cpp'), 'void SendAfterWatch(', '\n}\n');
    expect(watch.indexOf('McpWriteBarrier::Breached(RequestId)')).toBeGreaterThan(-1);
    expect(watch.indexOf('McpWriteBarrier::Breached(RequestId)')).toBeLessThan(watch.indexOf('MakeShared<FWatchRun>()'));
    // The breach answers and leaves before a watch is made: no ticker is left to answer again.
    expect(watch).toMatch(
      /if \(McpWriteBarrier::Breached\(RequestId\)\)\s*\{\s*Bridge\.SendAutomationResponse\([^;]*\);\s*return;\s*\}\s*TSharedRef<FWatchRun> \w+ = MakeShared<FWatchRun>\(\);/u,
    );
  });
});

describe('the barrier\'s undo and refusal', () => {
  it('stops before a step that holds an enum\'s saved state, and says so', () => {
    const source = barrier();
    const undo = sliceBetween(source, 'void UndoBracket(', '\n}\n');
    // And before one that writes an inherited component's override a compile has dropped (McpStepWritesDroppedOverride).
    const guard = undo.indexOf('if (McpStepRestoresEnum(Top) || McpStepWritesDroppedOverride(Top))');
    expect(guard).toBeGreaterThan(-1);
    expect(guard).toBeLessThan(undo.indexOf('GEditor->UndoTransaction(false)'));
    expect(sliceBetween(source, 'bool Rollback(', '\n}\n')).toMatch(/Record\.bBlocked[\s\S]*cannot undo safely/u);
  });

  it('counts nothing outside the caller\'s paths: its own undo steps, and whether all went', () => {
    const rollback = sliceBetween(barrier(), 'bool Rollback(', '\n}\n');
    expect(rollback).not.toMatch(/outsideChanges|openLevelOutside|notUndone|OpenLevels\(\)|Outside\.Num\(\)/u);
    expect(rollback.match(/Result->Set\w+Field\(/gu)).toEqual(['Result->SetNumberField(', 'Result->SetBoolField(']);
    expect(rollback).toMatch(/TEXT\("undoneSteps"\), Record\.Undone[\s\S]*TEXT\("fullyUndone"\), bAll/u);
  });

  it('reads nothing off the game thread', () => {
    const source = barrier();
    for (const reader of ['void SettleBracket(', 'bool Breached(', 'bool Rollback(']) {
      expect(sliceBetween(source, reader, '\n}\n')).toMatch(/IsInGameThread\(\)/u);
    }
    const hold = sliceBetween(code('Core/Requests/McpUndoLedger.cpp'), 'bool Hold(', '\n}\n');
    expect(hold).toMatch(/UTransBuffer\* Trans = IsInGameThread\(\) \? GBound\.Get\(\) : nullptr;/u);
  });
});

describe('a write to a default its copies follow is refused before anything changes when a copy lies outside', () => {
  it('judges the copies the write goes on to, leaving scratch and Play copies out', () => {
    const check = sliceBetween(code('Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.cpp'), 'bool ReachesOutsideCaller(', '\n}\n');
    expect(check).toMatch(/Package != GetTransientPackage\(\) && !Package->HasAnyFlags\(RF_Transient\)/u);
    expect(check).toMatch(/!Package->HasAnyPackageFlags\(PKG_PlayInEditor\) && !McpCapabilityPrincipal::ActiveRequestPermitsObject\(Copy\)/u);
  });

  it('set_property checks the followers it collected before its transaction opens', () => {
    const set = code('Domains/Property/McpPropObjectSet.cpp');
    const check = set.indexOf('McpPropertyCdoComponents::ReachesOutsideCaller(Followers)');
    expect(check).toBeGreaterThan(set.indexOf('McpPropertyCdoPropagation::CollectFollowers(RootObject, ResolvedPath)'));
    expect(check).toBeLessThan(set.indexOf('Transaction.Emplace('));
    expect(set.indexOf('McpAuthorizationCodes::PathNotPermitted', check)).toBeGreaterThan(check);
  });

  it('edit_variable set_default collects its followers, then checks them, before the default is touched', () => {
    const literal = code('Domains/Blueprint/Graph/McpBPSetDefaultLiteral.cpp');
    const check = literal.indexOf('McpPropertyCdoComponents::ReachesOutsideCaller(Followers)');
    expect(check).toBeGreaterThan(literal.indexOf('Followers.Emplace(Instance);'));
    expect(check).toBeLessThan(literal.indexOf('Blueprint->Modify();'));
    expect(check).toBeLessThan(literal.indexOf('ApplyJsonValueToProperty(TargetContainer, Property, ValueField, ConversionError)'));
  });

  it('a variable\'s new default changes only the copies not already holding it, and refuses before its text is kept', () => {
    const variable = code('Domains/Blueprint/Variables/McpBPVariableObjectDefault.cpp');
    expect(sliceBetween(variable, 'TArray<UObject *> Changing(', '\n}\n')).toMatch(/!Property->Identical_InContainer\(Follower, CDO\)/u);
    expect(sliceBetween(variable, 'bool Refuses(', '\n  }\n')).toMatch(/ReachesOutsideCaller\(Changed\)[\s\S]*PutBack\(\);/u);
    expect(code('Foundation/BridgeHelpers/Properties/McpPropKeptValue.h')).toContain('Property.CopyCompleteValue(Place, Value);');
    const write = sliceBetween(variable, 'bool McpWriteVariableDefault(', '\n}\n');
    const refuses = write.search(/if \(Kept\.Refuses\(Changed, OutError, OutCode\)\) \{\s*return false;\s*\}/u);
    expect(refuses).toBeGreaterThan(-1);
    expect(refuses).toBeLessThan(write.indexOf('Blueprint->NewVariables[Index].DefaultValue = Text;'));
    expect(variable.match(/\.DefaultValue =/gu)).toHaveLength(1);
    expect(write).not.toMatch(/FollowDefault\(CDO, Property, Followers\)/u);
    // An object or array default the last compile already gave the class default and every copy is not compiled again.
    expect(write).toMatch(/if \(Changed\.IsEmpty\(\) && Kept\.Unchanged\(\) && \(Pending\.IsEmpty\(\) \|\| Pending\.Equals\(Text, ESearchCase::CaseSensitive\)\)\) \{\s*return true;\s*\}\s*if \(bOutWaits\) \{\s*\*bOutWaits = true;/u);
    expect(sliceBetween(variable, 'bool McpApplyVariableDefault(', '\n}\n')).toMatch(/if \(bWaits\) \{[\s\S]*McpSafeCompileBlueprint\(Blueprint\);/u);
    const add = code('Domains/Blueprint/Variables/McpBPAddVariable.cpp');
    // Asked once the class is compiled: at once, or after the last of several additions in a batch, by the same check.
    expect(sliceBetween(variable, 'FString McpNewVariableFault(', '\n}\n')).toMatch(/McpApplyVariableDefault\(Blueprint, FName\(\*VarName\), Default, Error, &OutCode\)/u);
    expect(add).toContain('McpNewVariableFault(Blueprint, VarName, DefaultVal, FaultCode)');
    expect(code('Domains/BlueprintGraph/McpBPGraphBatchHold.cpp')).toContain('McpBlueprintHandlers::McpNewVariableFault(Context.Blueprint,');
    // A new variable's object or array default goes in with it, before the compile that gives it to every copy.
    const objectText = add.indexOf('McpNewVariableDefaultText(Blueprint, NewVar.VarName, DefaultVal)');
    expect(objectText).toBeGreaterThan(add.indexOf('Blueprint->NewVariables.Add(NewVar);'));
    expect(objectText).toBeLessThan(add.indexOf('McpSafeCompileBlueprint(Blueprint);'));
  });

  it('a variable\'s kept default is gone before the compile that rebuilds its class and frees its property', () => {
    const variable = code('Domains/Blueprint/Variables/McpBPVariableObjectDefault.cpp');
    // The write keeps the old default and never compiles; the compile runs once the write has returned.
    const write = sliceBetween(variable, 'bool McpWriteVariableDefault(', '\n}\n');
    expect(write).toContain('FKept Kept(*Property, CDO);');
    expect(write).not.toMatch(/MarkBlueprintAsStructurallyModified|CompileBlueprint/u);
    const apply = sliceBetween(variable, 'bool McpApplyVariableDefault(', '\n}\n');
    expect(apply).not.toContain('FKept');
    const written = apply.indexOf('if (!McpWriteVariableDefault(Blueprint, VarName, Value, OutError, OutCode, &bWaits)) {');
    const structural = apply.indexOf('MarkBlueprintAsStructurallyModified(Blueprint)');
    expect(written).toBeGreaterThan(0);
    expect(structural).toBeGreaterThan(written);
    expect(apply.indexOf('McpSafeCompileBlueprint(Blueprint)')).toBeGreaterThan(structural);
  });

  it('edit_scs set_property and set_transform check the placed components before the template is written', () => {
    const prop = code('Domains/SCS/McpSCSSetProp.cpp');
    const collision = prop.indexOf('Defaults.CaptureCollision();');
    const first = prop.indexOf('McpPropertyCdoComponents::ReachesOutsideCaller(Defaults.Followers())', collision);
    expect(first).toBeGreaterThan(collision);
    expect(first).toBeLessThan(prop.indexOf('McpApplyCollisionSetterKey(TemplateComponent'));
    const capture = prop.indexOf('Defaults.Capture(ResolvedPath);');
    const second = prop.indexOf('McpPropertyCdoComponents::ReachesOutsideCaller(Defaults.Followers())', capture);
    expect(second).toBeGreaterThan(capture);
    expect(second).toBeLessThan(prop.indexOf('ApplyJsonValueToProperty(ContainerPtr, TargetProp'));
    const transform = code('Domains/SCS/McpSCSSetTransform.cpp');
    const check = transform.indexOf('McpPropertyCdoComponents::ReachesOutsideCaller(Defaults.Followers())');
    expect(check).toBeGreaterThan(transform.indexOf('if (bScales) { Defaults.Capture(TEXT("RelativeScale3D")); }'));
    // The template is recorded in the call's undo step (McpSCSHandlers.h) right before it is written.
    expect(check).toBeLessThan(transform.indexOf('Step.Record(SceneComp);'));
    expect(transform.indexOf('Step.Record(SceneComp);')).toBeLessThan(transform.indexOf('SceneComp->SetRelativeLocation('));
    // Only the fields the call changes are followed and written, each by its own setter.
    for (const [flag, path, setter] of [['bMoves', 'RelativeLocation', 'SetRelativeLocation('], ['bTurns', 'RelativeRotation', 'SetRelativeRotation('], ['bScales', 'RelativeScale3D', 'SetRelativeScale3D(']]) {
      expect(transform).toContain(`if (${flag}) { Defaults.Capture(TEXT("${path}")); }`);
      expect(transform).toContain(`if (${flag}) { SceneComp->${setter}`);
    }
    expect(transform).not.toContain('SceneComp->SetRelativeTransform(');
  });

  it('refuses a component batch or add before anything changes when a copy outside would take what it writes', () => {
    const batch = code('Domains/Blueprint/Components/McpBPModifyScs.cpp');
    const check = batch.search(/if \(ModifyScsReachesOutside\(\w+, \w+, State\.DeferredOps\)\) \{\s*Bridge\.SendAutomationError\([\s\S]*?PathNotPermitted\);\s*return true;/u);
    expect(check).toBeGreaterThan(-1);
    expect(check).toBeLessThan(batch.indexOf('LocalBP->Modify();'));
    // An edit counts the outside copies that follow what it changes; a value on a component the batch adds, every copy.
    const reach = code('Domains/Blueprint/Components/McpBPModifyScsReach.cpp');
    expect(reach).toMatch(/McpScsTransform::FoldDirect\(\w+\);/u);
    expect(reach).toMatch(/if \(ScsAddSetsPlacedValues\(\w+\)\) \{\s*return true;/u);
    expect(reach).toMatch(/if \(McpPropertyCdoComponents::ReachesOutsideCaller\(\w+\.Followers\(\)\)\) \{\s*return true;/u);
    expect(reach).toMatch(/!McpPropertyCdoComponents::PlacedOutsideCaller\(\w+\)\) \{\s*return false;/u);
    // The batch counts a component's edits by the component, whatever name each uses, and one it adds by any name.
    expect(reach).toMatch(/if \(!Template && Added\.Num\(\) == 0\) \{\s*continue;/u);
    expect(reach).toMatch(/Edited\.Add\(Template, &bEdited\);\s*\}\s*if \(!Template \|\| bEdited\) \{\s*return true;/u);
    // Every old value is read, and judged, before an edit's first write: one reading for the check and the edit.
    const edit = sliceBetween(code('Domains/Blueprint/Components/McpBPModifyScsComponentOps.cpp'), 'void ApplyModifyScsModifyComponent(', 'void ApplyModifyScsAddComponent(');
    const order = ['CaptureScsOpEdits(Defaults, Template, Op);', 'ReachesOutsideCaller(Defaults.Followers())', 'Defaults.Capture(Path);',
      'McpScsTransform::Apply(', 'McpScsPropertyBag::Apply(', 'ApplyScsTemplateAssets('].map((step) => edit.indexOf(step));
    expect(order.every((at, index) => at > (order[index - 1] ?? -1)), String(order)).toBe(true);
    expect(edit.match(/Defaults\.Capture/gu)).toHaveLength(1);
    expect(reach).toContain('CaptureScsOpEdits(Defaults, Template, Op);');
    for (const writer of ['McpBPScsTransform.h', 'McpBPScsPropBag.h']) {
      expect(code(`Domains/Blueprint/Components/${writer}`), writer).not.toContain('Capture');
    }
    // Both ways of adding read one rule, and a mesh or material goes on the new template before the compile.
    const add = code('Domains/Blueprint/Components/McpBPScsAddComponent.cpp');
    const before = add.search(/const bool (\w+) = [^;]*ScsAddSetsPlacedValues\(Payload\);\s*if \(\1 &&\s*McpPropertyCdoComponents::PlacedOutsideCaller\(/u);
    expect(before).toBeGreaterThan(-1);
    expect(before).toBeLessThan(add.indexOf('FSCSHandlers::AddSCSComponent('));
    // An empty properties object sets nothing, so it is no value edit.
    expect(sliceBetween(code('Domains/Blueprint/Components/McpBPScsOpFields.h'), 'inline bool ScsAddSetsPlacedValues(', '\n}\n'))
      .toMatch(/Properties->Type == EJson::Object && Properties->AsObject\(\)->Values\.Num\(\) > 0\)/u);
    const subsystemAdd = sliceBetween(code('Domains/Blueprint/Components/McpBPModifyScsComponentOps.cpp'), 'Subsystem->RenameSubobjectMemberVariable(', 'bAddedViaSubsystem = true;');
    expect(subsystemAdd.indexOf('ApplyScsTemplateAssets(')).toBeGreaterThan(-1);
    expect(subsystemAdd.indexOf('ApplyScsTemplateAssets(')).toBeLessThan(subsystemAdd.indexOf('McpSafeCompileBlueprint('));
    const placed = sliceBetween(code('Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.cpp'), 'bool PlacedOutsideCaller(', '\n}\n');
    expect(placed).toContain('GetArchetypeInstances(');
    expect(placed).toContain('World->WorldType != EWorldType::Editor');
    expect(placed).toMatch(/return ReachesOutsideCaller\(\w+\);/u);
    // A recipe's re-default refused for an outside copy answers with the refusal's own code.
    const members = sliceBetween(code('Domains/BlueprintGraph/Behaviour/McpBPBehaviourMembers.cpp'), 'bool CommitVariables(', '\n}\n');
    expect(members).toMatch(/McpWriteVariableDefault\(Blueprint, Name, Default, OutError, &\w+\)/u);
    expect(members).toMatch(/OutCode = \w+ \? \w+ : TEXT\("DEFAULT_NOT_APPLIED"\);/u);
  });

  it('the overlap setting a component edit gives a floating Blueprint\'s copies is never written to one outside', () => {
    const buoyancy = sliceBetween(code('Domains/SCS/McpSCSHandlers.cpp'), 'void EnableLoadOverlapsForBuoyancy(', '\n}\n');
    expect(buoyancy.match(/McpEnableWaterOverlaps\(Actor\)/gu)).toHaveLength(1);
    expect(buoyancy).toMatch(/if \(!McpPropertyCdoComponents::ReachesOutsideCaller\(\{Actor\}\)\) \{\s*McpEnableWaterOverlaps\(Actor\);/u);
    // The class default is left while a copy outside still follows it.
    expect(buoyancy).toMatch(/if \(!\w+\) \{\s*McpEnableWaterOverlaps\(CDO\);\s*\}/u);
  });
});

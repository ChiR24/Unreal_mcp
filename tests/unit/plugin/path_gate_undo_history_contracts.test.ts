/**
 * Source contracts for the editor's one undo history as callers held to paths share it: each step keeps the caller whose
 * request left it, such a caller undoes, redoes and rolls back only its own steps and is told nothing of another's, and
 * every caller has a restore point of its own.
 *
 * EngineWire.PathGate.UndoHistory proves the rule; these fail if a piece stops being wired: the caller recorded with each
 * step, undo and redo asking whose step it is before naming it, the restore points kept per caller, and a held caller's
 * restore point listing and rolling back only its own steps and content.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    .replace(/\r\n?/gu, '\n')
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '');

describe('a path-restricted caller undoes, redoes and rolls back only its own steps', () => {
  const ledger = code('Core/Requests/McpUndoLedger.cpp');
  const access = code('Domains/ControlEditor/Checkpoint/McpEditorStepAccess.cpp');
  const undo = code('Domains/ControlEditor/McpEditorTransactions.cpp');
  const point = code('Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.cpp');
  const points = code('Domains/ControlEditor/Checkpoint/McpEditorCheckpointPoints.cpp');

  it('keeps with each step the caller whose request left it', () => {
    expect(sliceBetween(ledger, 'FString CallerOf(const FString& RequestId)', '\n}\n')).toContain('McpPrequeueGate::FindRequestPrincipal(RequestId, Found)');
    expect(sliceBetween(ledger, 'void Begin(const FString& RequestId)', '\n}\n')).toContain('GCaller = CallerOf(RequestId);');
    const end = sliceBetween(ledger, 'void End()', '\n}\n');
    expect(end).toContain('GOwners.FindOrAdd(Step.Id, {GRequestId, GCaller});');
    // Whose a step is stays known while the buffer holds it: only entries whose step the buffer dropped are pruned.
    expect(end).toContain('for (int32 Index = 0; Index < Trans->GetQueueLength(); ++Index) Held.Add(IdAt(*Trans, Index));');
    expect(end).toContain('if (!Held.Contains(It->Key)) It.RemoveCurrent();');
    expect(ledger).not.toContain('GOwned');
    const mine = sliceBetween(ledger, 'bool IsCallersStep(const FGuid& TransactionId, const FString& Caller)', '\n}\n');
    expect(mine).toContain('Owner ? Owner->Value : IsMcpStep(TransactionId) ? GCaller : FString()');
    expect(mine).toContain('!Caller.IsEmpty() &&');
  });

  it('asks whose a step is before looking into it, for a caller held to paths only', () => {
    const body = sliceBetween(access, 'EStepAccess StepAccess(const FTransaction* Step)', '\n}\n');
    expect(body).toMatch(/if \(!Step \|\| !Caller \|\| !Caller->IsPathRestricted\(\)\)\s*\{\s*return EStepAccess::Allowed;/u);
    expect(body.indexOf('McpUndoLedger::IsCallersStep(')).toBeGreaterThan(-1);
    expect(body.indexOf('McpUndoLedger::IsCallersStep(')).toBeLessThan(body.indexOf('GetTransactionObjects(Objects)'));
    expect(body).toContain('!McpCapabilityPrincipal::ActiveRequestPermitsObject(Object)');
  });

  it('refuses undo and redo of another caller\'s step without naming it', () => {
    const run = sliceBetween(undo, 'void RunUndoRedo(', '\n}\n');
    const refuse = sliceBetween(undo, 'bool RefuseStep(', '\n}\n');
    const refusal = sliceBetween(refuse, 'if (Access == McpEditorCheckpoint::EStepAccess::NotCallers) {', 'return true;');
    expect(refusal).toContain('PATH_NOT_PERMITTED');
    expect(refusal).not.toContain('Title');
    expect(refusal).toContain('nullptr);');
    expect(refuse).toContain('McpEditorCheckpoint::StepAccess(Step)');
    // Every step of the call is judged before the first is applied.
    const judged = run.search(/for \(const FTransaction \*Step : Steps\) \{\s*if \(RefuseStep\(Bridge, RequestId, Socket, Step, bUndo\)\) \{\s*return;/u);
    expect(judged).toBeGreaterThan(-1);
    expect(judged).toBeLessThan(run.indexOf('GEditor->UndoTransaction()'));
    // The engine's reason for nothing to undo names what cleared the history (the level another caller loaded).
    expect(run).toContain('const bool bPlain = Reason.IsEmpty() || McpCapabilityPrincipal::ActiveRequestIsPathRestricted();');
    expect(run).toContain('bPlain ? Fallback : Reason.ToString()');
    expect(undo).not.toContain('outside[]');
    expect(undo).not.toContain('GetActorLabel');
  });

  it('keeps a restore point per caller', () => {
    expect(points).toContain('TMap<FString, FCheckpoint> GPoints;');
    expect(point).not.toContain('OpenedBy');
    const handle = sliceBetween(point, 'bool Handle(UEngineWireSubsystem* Self, const FString& RequestId', '\n}\n');
    expect(handle).toContain('FCheckpoint* Point = FindPoint(Caller);');
    expect(handle).toContain('ClosePoint(Caller);');
    expect(sliceBetween(point, 'void OpenCheckpoint(', '\n}\n')).toContain('if (const FCheckpoint* Open = FindPoint(Caller))');
    // Whether the caller is held is asked on every call, never kept with its point (a settings change can hold it).
    expect(sliceBetween(points, 'FCheckpoint& OpenPoint(const FString& Caller)', '\n}\n')).not.toContain('IsPathRestricted');
    expect(handle).toContain('const bool bHeld = HeldNow();');
    expect(point).not.toMatch(/Point(->|\.)bHeld/u);
    // Each asset a call through this server made is kept with whose call made it.
    expect(points).toContain('Point.AddedByMcp.Add(Path, By);');
  });

  it('runs one script at a time, and offers a script only what its own run made', () => {
    const handle = sliceBetween(point, 'bool Handle(UEngineWireSubsystem* Self, const FString& RequestId', '\n}\n');
    expect(handle).toContain('(Op == TEXT("begin") && !Run.IsEmpty() && OtherScriptRunning(Run))');
    expect(sliceBetween(points, 'bool OtherScriptRunning(const FString& Run)', '\n}\n')).toContain('!Each.Value.Run.IsEmpty() && Each.Value.Run != Run');
    expect(handle).toContain('Shown(Point->Run.IsEmpty() ? Made : Point->AddedByRun)');
    expect(handle).toMatch(/if \(!bHeld \|\| Each\.Value == Caller\)\s*\{\s*Made\.Add\(Each\.Key\);/u);
    // Creation and resaving must use the gate's registered child, not just an id with the same prefix.
    const owns = sliceBetween(points, 'bool FCheckpoint::Owns(', '\n}\n');
    expect(owns).toContain('Request.Equals(Run, ESearchCase::CaseSensitive)');
    expect(owns).toContain('McpPrequeueGate::IsStepRequest(Request, Run)');
    expect(owns).not.toContain('StartsWith');
    expect(points).toMatch(/if \(Point\.Owns\(Request\)\)\s*\{[^}]*Point\.AddedByRun/u);
    expect(points).toMatch(/if \(Owns\(Request\)\)\s*\{[^}]*Files\.Saved\.Add/u);
  });

  it('finds a history reset under a point begun on an empty stack', () => {
    const watch = sliceBetween(points, 'void Watch()', '\n}\n');
    expect(watch).toContain('Each.Value.bCleared |= Trans && Trans->GetQueueLength() == 0 && Each.Value.LastLive > 0;');
    expect(points).toContain('GBufferHandle = Trans->OnUndoBufferChanged().AddStatic(&Watch);');
    expect(sliceBetween(points, 'void Unbind()', '\n}\n')).toContain('Trans->OnUndoBufferChanged().Remove(GBufferHandle);');
    const since = sliceBetween(point, 'bool StepsSince(', '\n}\n');
    expect(since).toContain('return !Point.Marker.IsValid() && !Point.bCleared;');
  });

  it('shows a held caller only its own steps and content, and rolls back only its own steps', () => {
    const handle = sliceBetween(point, 'bool Handle(UEngineWireSubsystem* Self, const FString& RequestId', '\n}\n');
    expect(handle).toContain('const bool bNotMine = bHeld && StepAccess(Step) == EStepAccess::NotCallers;');
    expect(handle).toMatch(/if \(!bNotMine\)\s*\{\s*TSharedPtr<FJsonObject> Row/u);
    expect(handle).toContain('Result->SetBoolField(TEXT("stepsByOthers"), bOthers);');
    for (const list of ['Added', 'Removed', 'Saved']) {
      expect(handle).toContain(`ToJsonStringArray(Shown(Point->${list}))`);
    }
    expect(sliceBetween(points, 'TArray<FString> Shown(const TArray<FString>& Paths)', '\n}\n'))
      .toContain('McpCapabilityPrincipal::ActiveRequestPermitsPath(Path)');
    const rollback = sliceBetween(point, 'void Rollback(', '\n}\n');
    const hidden = sliceBetween(rollback, 'if (Foreign && bHeld && StepAccess(Foreign) == EStepAccess::NotCallers)', 'return;');
    expect(hidden).toContain('USER_STEP_SINCE_RESTORE_POINT');
    expect(hidden).not.toContain('Title');
    // Every step is judged again, as the caller is now, before anything is undone: another's step and one that changes
    // what lies outside its paths are both refused.
    const judged = rollback.indexOf('const EStepAccess Access = StepAccess(Step);');
    expect(judged).toBeGreaterThan(-1);
    expect(rollback).toContain('if (Access != EStepAccess::Allowed)');
    expect(judged).toBeLessThan(rollback.indexOf('GEditor->UndoTransaction()'));
  });
});

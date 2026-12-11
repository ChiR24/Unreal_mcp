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
    expect(sliceBetween(ledger, 'void End()', '\n}\n')).toContain('GOwners.Add(Step.Id, {GRequestId, GCaller});');
    const mine = sliceBetween(ledger, 'bool IsCallersStep(const FGuid& TransactionId, const FString& Caller)', '\n}\n');
    expect(mine).toContain('Owner ? Owner->Value : IsMcpStep(TransactionId) ? GCaller : FString()');
    expect(mine).toContain('!Caller.IsEmpty() &&');
  });

  it('asks whose a step is before looking into it, for a caller held to paths only', () => {
    const body = sliceBetween(access, 'EStepAccess StepAccess(const FTransaction* Step, int32* OutOutside)', '\n}\n');
    expect(body).toMatch(/if \(!Step \|\| !Caller \|\| !Caller->IsPathRestricted\(\)\)\s*\{\s*return EStepAccess::Allowed;/u);
    expect(body.indexOf('McpUndoLedger::IsCallersStep(')).toBeGreaterThan(-1);
    expect(body.indexOf('McpUndoLedger::IsCallersStep(')).toBeLessThan(body.indexOf('GetTransactionObjects(Objects)'));
    expect(body).toContain('!McpCapabilityPrincipal::ActiveRequestPermitsObject(Object)');
  });

  it('refuses undo and redo of another caller\'s step without naming it', () => {
    const run = sliceBetween(undo, 'void RunUndoRedo(', '\n}\n');
    const refusal = sliceBetween(run, 'if (Access == McpEditorCheckpoint::EStepAccess::NotCallers) {', 'return;');
    expect(refusal).toContain('PATH_NOT_PERMITTED');
    expect(refusal).not.toContain('Title');
    expect(refusal).toContain('nullptr);');
    expect(run.indexOf('McpEditorCheckpoint::StepAccess(Step, &Outside)')).toBeLessThan(run.indexOf('GEditor->UndoTransaction()'));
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
    const open = sliceBetween(points, 'FCheckpoint& OpenPoint(const FString& Caller)', '\n}\n');
    expect(open).toContain('Point.bHeld = Active && Active->IsPathRestricted();');
    // What a held caller's point notes as made by this server is what its own calls made.
    expect(points).toContain('if (bByMcp && (!Point.bHeld || By == Point.Caller))');
  });

  it('shows a held caller only its own steps and content, and rolls back only its own steps', () => {
    const handle = sliceBetween(point, 'bool Handle(UEngineWireSubsystem* Self, const FString& RequestId', '\n}\n');
    expect(handle).toContain('const bool bNotMine = Point->bHeld && StepAccess(Step) == EStepAccess::NotCallers;');
    expect(handle).toMatch(/if \(!bNotMine\)\s*\{\s*TSharedPtr<FJsonObject> Row/u);
    expect(handle).toContain('Result->SetBoolField(TEXT("stepsByOthers"), bOthers);');
    for (const list of ['Added', 'Removed', 'Saved']) {
      expect(handle).toContain(`ToJsonStringArray(Shown(*Point, Point->${list}))`);
    }
    expect(handle).toContain('Shown(*Point, Point->AddedByMcp)');
    expect(sliceBetween(points, 'TArray<FString> Shown(const FCheckpoint& Point, const TArray<FString>& Paths)', '\n}\n'))
      .toContain('McpCapabilityPrincipal::ActiveRequestPermitsPath(Path)');
    const rollback = sliceBetween(point, 'void Rollback(', '\n}\n');
    const hidden = sliceBetween(rollback, 'if (Foreign && Point.bHeld && StepAccess(Foreign) == EStepAccess::NotCallers)', 'return;');
    expect(hidden).toContain('USER_STEP_SINCE_RESTORE_POINT');
    expect(hidden).not.toContain('Title');
    expect(rollback.indexOf('StepAccess(Step, &Outside) == EStepAccess::Outside')).toBeLessThan(rollback.indexOf('GEditor->UndoTransaction()'));
  });
});

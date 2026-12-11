/**
 * Source contracts for when and under what key the write barrier settles a path-restricted caller's request.
 *
 * EngineWire.PathGate.WriteBarrierSettle and EngineWire.PathGate.WriteBarrierEnum prove the behaviour; these fail if a
 * piece stops being wired: a request's record is filed and found by one key (its whole id and which request under it is
 * open), a client never picks an id that reads as a step of another request, the bracket settles the barrier as it ends
 * while the request's own steps are still on top, a script and a watch stop at a breach, the barrier's undo never applies
 * a step that holds an enum's saved state, its refusal counts nothing outside the caller's paths, and nothing of it is
 * read off the game thread.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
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
    expect(script).toMatch(/Settle\(Reply, Subsystem\.GetCapturedErrorCount\(\) - ErrorsBefore, [^;]*\) &&\s*Contained\(\);/u);
    expect(script).toMatch(/if \(!Settle\(Reply, Reply\.LoggedErrors\.Num\(\), [^)]*\) \|\| !Contained\(\)\)/u);
    expect(sliceBetween(script, 'bool FRunner::Contained()', '\n}\n')).toMatch(
      /McpWriteBarrier::Breached\(RequestId\)[\s\S]*McpAuthorizationCodes::PathNotPermitted[\s\S]*return Fail\(/u,
    );
    const watch = sliceBetween(code('Domains/Property/McpPropObjectWatch.cpp'), 'void SendAfterWatch(', '\n}\n');
    expect(watch.indexOf('McpWriteBarrier::Breached(RequestId)')).toBeGreaterThan(-1);
    expect(watch.indexOf('McpWriteBarrier::Breached(RequestId)')).toBeLessThan(watch.indexOf('MakeShared<FWatchRun>()'));
  });
});

describe('the barrier\'s undo and refusal', () => {
  it('stops before a step that holds an enum\'s saved state, and says so', () => {
    const source = barrier();
    const undo = sliceBetween(source, 'void UndoBracket(', '\n}\n');
    const guard = undo.indexOf('if (McpStepRestoresEnum(Top))');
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

// A reply's undo block says whether control_editor undo reverts the call. A call that changed assets outside any
// transaction (a new asset; then also a component added to a Blueprint) carried no block, so it read as undoable like
// any other, and the undo sent after it took back the call BEFORE it. Such a reply now says undoable false,
// NO_UNDO_STEP; one whose undo step held all it did and kept none set what was there already, NOTHING_CHANGED.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const core = (path: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Core/${path}`, 'utf8').replace(/\r\n/gu, '\n');

describe('a call that changed assets and left no undo step', () => {
  const responses = core('Subsystem/EngineWireSubsystemResponses.cpp');

  it('says so, once the ledger knows what the call left and the journal that it changed assets', () => {
    expect(responses).toContain('const bool bUndoKnown = McpUndoLedger::Describe(RequestId, EffectiveResult);');
    expect(responses).toContain(
      'if (bUndoKnown && EffectiveResult->HasField(TEXT("changedPackages")) && !EffectiveResult->HasField(TEXT("undo")))');
    expect(responses).toContain('const bool bOutside = McpChangeJournal::ChangedOutsideUndo(McpChangeJournal::JournalState().WarnUntil).Num() > 0;');
    expect(responses).toContain('Undo->SetStringField(TEXT("reasonCode"), bOutside ? TEXT("NO_UNDO_STEP") : TEXT("NOTHING_CHANGED"));');
    // After the journal named the changed packages, which the check reads.
    expect(responses.indexOf('McpChangeJournal::AddChangedPackages(RequestId, EffectiveResult);'))
      .toBeLessThan(responses.indexOf('TEXT("NO_UNDO_STEP")'));
  });

  it('is not guessed while what the call left is unknown', () => {
    const ledger = core('Requests/McpUndoLedger.cpp');
    const describeBody = ledger.slice(ledger.indexOf('bool Describe(const FString& RequestId'));
    expect(describeBody).toMatch(/Trans->IsActive\(\)\)\s*\{\s*return false;/u);
  });

  // An undo or a redo changes assets and leaves no step of its own, and its reply was told it "changed assets outside
  // any undo step: control_editor undo would revert the call before it", which is false of a redo and noise on an
  // undo. A request that leaves the history at another step than it began at is not one that left nothing.
  it('is not said of an undo, a redo or a rollback', () => {
    const ledger = core('Requests/McpUndoLedger.cpp');
    const describeBody = ledger.slice(ledger.indexOf('bool Describe(const FString& RequestId'));
    expect(describeBody).toMatch(/else if \(Kept\.Num\(\) == 0 && !bCleared\)\s*\{[\s\S]*?const int32 Live = Trans->GetQueueLength\(\) - Trans->GetUndoCount\(\);\s*return \(Live > 0 \? IdAt\(\*Trans, Live - 1\) : FGuid\(\)\) == GTopAtBegin;/u);
    const tests = core('Requests/McpUndoLedgerTests.cpp');
    expect(tests).toContain('TestFalse(TEXT("a request that moved the history is not one that left nothing"), McpUndoLedger::Describe(TEXT("ledger-moved"), Moved));');
  });
});

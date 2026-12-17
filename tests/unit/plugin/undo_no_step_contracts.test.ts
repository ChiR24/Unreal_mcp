// A reply's undo block says whether control_editor undo reverts the call. A call that changed assets outside any
// transaction (a new asset; then also a component added to a Blueprint) carried no block, so it read as undoable like
// any other, and the undo sent after it took back the call BEFORE it. Such a reply now says undoable false,
// NO_UNDO_STEP.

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
    expect(responses).toContain('Undo->SetStringField(TEXT("reasonCode"), TEXT("NO_UNDO_STEP"));');
    // After the journal named the changed packages, which the check reads.
    expect(responses.indexOf('McpChangeJournal::AddChangedPackages(RequestId, EffectiveResult);'))
      .toBeLessThan(responses.indexOf('TEXT("NO_UNDO_STEP")'));
  });

  it('is not guessed while what the call left is unknown', () => {
    const ledger = core('Requests/McpUndoLedger.cpp');
    const describeBody = ledger.slice(ledger.indexOf('bool Describe(const FString& RequestId'));
    expect(describeBody).toMatch(/Trans->IsActive\(\)\)\s*\{\s*return false;/u);
    expect(describeBody).toContain('return true; // nothing recorded and nothing claimed');
  });
});

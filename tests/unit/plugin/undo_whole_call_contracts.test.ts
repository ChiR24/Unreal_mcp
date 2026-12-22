// A call that compiles part way leaves an undo step per compile: a graph batch that adds a variable two, a health recipe
// ten. One undo took back the last of them, so the Blueprint was left half edited while the reply's undo block had said
// that undo reverts the call. Undo takes back every step the call left, and redo brings them all back.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = 'plugins/EngineWire/Source/EngineWire/Private';
const read = (file: string): string => readFileSync(`${source}/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('undo and redo of a call that left several steps', () => {
  const undo = read('Domains/ControlEditor/McpEditorTransactions.cpp');
  const run = undo.slice(undo.indexOf('void RunUndoRedo('), undo.indexOf('} // namespace'));

  it('takes the steps next to it that the same call left, and stops at another\'s', () => {
    expect(run).toMatch(/const int32 Next = Trans->GetQueueLength\(\) - Trans->GetUndoCount\(\) - \(bUndo \? 1 : 0\);/u);
    expect(run).toMatch(/!Call\.IsEmpty\(\) && Index >= 0 && Index < Trans->GetQueueLength\(\); Index \+= bUndo \? -1 : 1\)/u);
    expect(run).toMatch(/if \(!More \|\| McpUndoLedger::CallOf\(More->GetContext\(\)\.TransactionId\) != Call\) \{\s*break;/u);
  });

  it('goes by the finished call that left a step: a script whole, and one at a time for the user\'s own', () => {
    const ledger = read('Core/Requests/McpUndoLedger.cpp');
    const call = ledger.slice(ledger.indexOf('FString CallOf('), ledger.indexOf('bool IsBracketStep('));
    // GOwners holds the steps of finished requests only, so an undo inside a script takes back one step of it, not all.
    expect(call).toMatch(/const FString Call = GOwners\.FindRef\(TransactionId\)\.Key;/u);
    expect(call).toMatch(/Call\.FindChar\(TEXT\('#'\), Mark\) \? Call\.Left\(Mark\) : Call;/u);
    expect(call).not.toContain('GRequestId');
  });

  it('leaves no count in a write\'s undo block: a caller that sent undo once per step would take back other calls', () => {
    const ledger = read('Core/Requests/McpUndoLedger.cpp');
    const block = ledger.slice(ledger.indexOf('void WriteBlock('), ledger.indexOf('void Begin('));
    expect(block).toContain('Undo->SetStringField(TEXT("transactionScope"), Kept[0]);');
    expect(block).not.toContain('TEXT("steps")');
  });

  it('says when an earlier step of the call lies under another call\'s and stays', () => {
    expect(run).toMatch(/for \(int32 Index = Next - Steps\.Num\(\); bUndo && !Call\.IsEmpty\(\) && Index >= 0; --Index\)/u);
    expect(run).toContain('lie under another call\'s in the history and were not undone');
  });

  it('says how many of them it applied when the editor stops part way', () => {
    expect(run).toMatch(/while \(Done < Steps\.Num\(\) && \(bUndo \? GEditor->UndoTransaction\(\) : GEditor->RedoTransaction\(\)\)\) \{\s*\+\+Done;/u);
    expect(run).toContain('whole: %d of its %d steps are %s');
    expect(run).toContain('(all %d steps of that call)');
  });
});

// The engine cannot cancel part of a transaction: a refused edit that cancelled its own inside a batch's dropped the whole
// batch's, so the edits before it stayed with nothing to undo them.
describe('a refused edit inside another\'s undo step', () => {
  it('closes its own transaction instead of cancelling the one around it', () => {
    const scoped = read('Foundation/McpScopedEditorTransaction.cpp');
    expect(scoped).toMatch(/void FMcpScopedEditorTransaction::CancelScope\(\)\s*\{[\s\S]*?if \(bOutermost\) Transaction->Cancel\(\);\s*Transaction\.Reset\(\);/u);
    expect(scoped.match(/Transaction->Cancel\(\)/gu)).toHaveLength(1);
    expect(read('Foundation/McpOwnTransaction.h')).toMatch(/if \(Scope && bOutermost\)\s*\{\s*Scope->Cancel\(\);/u);
  });

  it('holds for the edits a batch runs: none cancels a raw engine transaction unguarded', () => {
    for (const file of ['Domains/BlueprintGraph/McpBPGraphPinMutations.cpp', 'Domains/Blueprint/Functions/McpBPAddFunction.cpp', 'Domains/SCS/McpSCSRemoveComponent.cpp']) {
      const text = read(file);
      expect(text, file).toContain('FMcpOwnTransaction Transaction(');
      expect(text, file).toContain('Transaction.Drop();');
      expect(text, file).not.toMatch(/Transaction(?:->|\.)Cancel\(\)/u);
    }
    expect(read('Domains/BlueprintGraph/McpBPGraphNodeCreation.cpp')).toMatch(/if \(bOutermost && bUnchanged\)\s*\{\s*Transaction\.Cancel\(\);/u);
  });
});

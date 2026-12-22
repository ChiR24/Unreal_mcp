// Adding a component to a Blueprint, or removing one, edited its construction script outside any transaction: the call
// left no undo step, so undo took back the call before it, a removal could not be taken back at all, and a failed
// script's rollback left both in place. Each is now one undo step, as the editor's own Add Component and delete are
// (and as make_root already was), closed before the compile and save.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const scs = (file: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Domains/SCS/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('a Blueprint component edit is one undo step', () => {
  it('adding one records the Blueprint, its construction script and the parent node first', () => {
    const add = scs('McpSCSAddComponent.cpp');
    const open = add.indexOf('MakeUnique<FScopedTransaction>(FText::FromString(TEXT("Add Component")))');
    const create = add.indexOf('SCS->CreateNode(CompClass, FName(*ComponentName))');
    const close = add.indexOf('Transaction.Reset();');
    const finalize = add.indexOf('FinalizeBlueprintSCSChange(Blueprint, bCompiled, bSaved);');
    expect(open).toBeGreaterThan(-1);
    expect(add.slice(open, create)).toContain('Blueprint->Modify();');
    expect(add.slice(open, create)).toContain('SCS->Modify();');
    expect(add.slice(open, create)).toContain('ParentNode->Modify();');
    // The mesh and material go on the template inside the step, and it closes before the compile and save.
    expect(close).toBeGreaterThan(add.indexOf('PC->SetMaterial(0, MaterialAsset);'));
    expect(close).toBeLessThan(finalize);
  });

  it('removing one, or several in one call, is one step too', () => {
    const remove = scs('McpSCSRemoveComponent.cpp');
    expect(remove).toMatch(/FScopedTransaction Transaction\(FText::FromString\(TEXT\("Remove Component"\)\)\);\s*Blueprint->Modify\(\);\s*SCS->Modify\(\);\s*SCS->RemoveNodeAndPromoteChildren\(NodeToRemove\);\s*\}/u);
    const several = remove.slice(remove.indexOf('FSCSHandlers::RemoveSCSComponents('));
    expect(several).toContain('FMcpOwnTransaction Transaction(FText::FromString(TEXT("Remove Components")));');
    expect(several.indexOf('Transaction.Keep();')).toBeLessThan(several.indexOf('FinalizeBlueprintSCSChange(Blueprint, bCompiled, bSaved);'));
  });
});

// Undo restores the construction script, not the compiled class: until the Blueprint is compiled its class and the
// actors placed from it are as before. The engine compiles nothing on undo, so the reply names the Blueprints to compile.
describe('undo and redo of a step that changed a Blueprint', () => {
  const transactions = readFileSync('plugins/EngineWire/Source/EngineWire/Private/Domains/ControlEditor/McpEditorTransactions.cpp', 'utf8').replace(/\r\n/gu, '\n');

  it('warn which Blueprints are left needing a compile', () => {
    const applied = transactions.indexOf('(bUndo ? GEditor->UndoTransaction() : GEditor->RedoTransaction())');
    const after = transactions.slice(applied);
    // The step's Blueprints are read before it is applied (applying it can clear the history it lives in), and kept
    // weakly: nothing is read from the step afterwards.
    expect(transactions.slice(0, applied)).toMatch(/for \(const FTransaction \*Step : Steps\) \{\s*TArray<UObject \*> Touched;\s*if \(Step\) \{\s*Step->GetTransactionObjects\(Touched\);/u);
    expect(transactions.slice(0, applied)).toContain('TArray<TWeakObjectPtr<UBlueprint>> StepBlueprints;');
    expect(after).not.toContain('Step->');
    expect(after).toContain('if (Blueprint && Blueprint->Status == BS_Dirty)');
    expect(after).toContain('Not compiled since: %s.');
    // Named, never compiled here: a compile could clear the history redo needs.
    expect(after).not.toContain('McpSafeCompileBlueprint');
  });

  // A Blueprint's own copy of an inherited component is dropped by a compile once it no longer differs from the
  // parent's, and moved out of the Blueprint. A step that recorded it would move it back and write it, while nothing
  // lists it as an override: redo after an undo and a compile answered "Redid" and the component kept the parent's
  // value. Refused before anything is applied, by every undo across steps.
  it('refuse a step that writes an inherited component\'s override a compile has dropped', () => {
    const applied = transactions.indexOf('(bUndo ? GEditor->UndoTransaction() : GEditor->RedoTransaction())');
    const refusal = transactions.indexOf('if (McpStepWritesDroppedOverride(Step, &Dropped)) {');
    expect(refusal).toBeGreaterThan(-1);
    expect(refusal).toBeLessThan(applied);
    expect(transactions.slice(refusal, applied)).toContain('TEXT("OVERRIDE_DROPPED")');
    const guard = readFileSync('plugins/EngineWire/Source/EngineWire/Private/Safety/McpSafeOperationsEnumUndo.h', 'utf8').replace(/\r\n/gu, '\n');
    expect(guard).toContain('Object->HasAnyFlags(RF_InheritableComponentTemplate) && Object->GetOutermost() == GetTransientPackage()');
    const checkpoint = readFileSync('plugins/EngineWire/Source/EngineWire/Private/Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.cpp', 'utf8').replace(/\r\n/gu, '\n');
    expect(checkpoint.indexOf('return McpStepWritesDroppedOverride(Step);')).toBeLessThan(checkpoint.indexOf('if (!GEditor->UndoTransaction())'));
    expect(checkpoint).toContain('TEXT("OVERRIDE_DROPPED")');
    const barrier = readFileSync('plugins/EngineWire/Source/EngineWire/Private/Core/Security/McpWriteBarrier.cpp', 'utf8').replace(/\r\n/gu, '\n');
    expect(barrier).toContain('if (McpStepRestoresEnum(Top) || McpStepWritesDroppedOverride(Top))');
  });
});

// From UE 5.7 applying an undo step that holds an enum's saved state crashes the editor (restoring the enum asserts in
// UEnum::FNameData::Initialize); the enum editor records one for each of its edits. control_editor undo and redo refuse
// such a step, and a restore point's rollback refuses before it undoes anything, with UNDO_WOULD_CRASH; the write
// barrier's undo stops before it (path_gate_barrier_settle_contracts.test.ts). A step an edit through this server made
// records the enum as a change undo can apply (Safety/McpSafeOperationsEnumUndo.h) and passes;
// tests/mcp-tools/core/enum.test.mjs undoes and redoes those.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';

import { describe, expect, it } from 'vitest';

const PRIVATE = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private');
const EDITOR = join(PRIVATE, 'Domains', 'ControlEditor');

/** Block and line comments removed, so no assertion can be satisfied by prose. */
const strip = (path: string): string =>
  readFileSync(path, 'utf8').replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');
const read = (...parts: string[]): string => strip(join(EDITOR, ...parts));
/** The guard lives beside the enum-safe undo it lets through, for every undo across steps to share. */
const guard = (): string => strip(join(PRIVATE, 'Safety', 'McpSafeOperationsEnumUndo.h'));

describe('an undo step that holds an enum is refused from UE 5.7', () => {
  it('the check reads the step\'s objects, only where the engine asserts', () => {
    const support = guard();
    const body = support.slice(support.indexOf('inline bool McpStepRestoresEnum(const FTransaction* Step)'));
    expect(body).toMatch(/^inline bool McpStepRestoresEnum[\s\S]*?#if MCP_UNDO_ENUM_RESTORE_CRASHES/u);
    expect(body).toContain('Step->GetTransactionObjects(Objects);');
    expect(body).toContain('Object->IsA<UEnum>()');
    const compat = readFileSync(join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'Core', 'Compatibility', 'McpVersionCompatibility.h'), 'utf8');
    expect(compat).toContain('#define MCP_UNDO_ENUM_RESTORE_CRASHES MCP_ENGINE_AT_LEAST(5, 7)');
  });

  it('a step whose enums this server recorded as a change passes', () => {
    const support = guard();
    const body = support.slice(support.indexOf('inline bool McpStepRestoresEnum(const FTransaction* Step)'));
    expect(body).toContain('if (Step && !McpSafeOperations::McpEnumChangeSteps().Contains(Step->GetContext().TransactionId))');
    expect(read('McpEditorSupport.h')).toContain('#include "Safety/McpSafeOperationsEnumUndo.h"');
  });

  it('undo and redo refuse the step they would apply, before applying anything', () => {
    const source = read('McpEditorTransactions.cpp');
    const step = source.indexOf('const int32 Next = Trans->GetQueueLength() - Trans->GetUndoCount() - (bUndo ? 1 : 0);');
    expect(step).toBeGreaterThan(0);
    const check = source.indexOf('McpStepRestoresEnum(Step)');
    expect(check).toBeGreaterThan(source.indexOf('bool RefuseStep('));
    expect(source.indexOf('TEXT("UNDO_WOULD_CRASH")')).toBeGreaterThan(check);
    // Each step of the call is judged (RefuseStep) before the first is applied.
    const judged = source.indexOf('if (RefuseStep(Bridge, RequestId, Socket, Step, bUndo)) {', step);
    expect(judged).toBeGreaterThan(step);
    expect(source.indexOf('GEditor->UndoTransaction()')).toBeGreaterThan(judged);
  });

  it('a rollback refuses before its first undo', () => {
    const source = read('Checkpoint', 'McpEditorCheckpoint.cpp');
    const refusal = source.indexOf('Steps.FindByPredicate(&McpStepRestoresEnum)');
    expect(refusal).toBeGreaterThan(0);
    expect(source.indexOf('TEXT("UNDO_WOULD_CRASH")', refusal)).toBeGreaterThan(refusal);
    expect(source.indexOf('GEditor->UndoTransaction()')).toBeGreaterThan(refusal);
  });
});

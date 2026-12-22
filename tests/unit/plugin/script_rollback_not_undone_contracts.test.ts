// A failed script rolls back through a restore point, which undoes the steps on the editor's undo stack. A step that
// changed an asset and recorded no transaction (not every handler opens one: adding a component to a Blueprint did
// not) leaves nothing there: the script answered rolledBack true, "Its steps left nothing to undo", with the component
// still on the Blueprint. Such assets are now kept per step and named in notUndone, and the script is not rolled back.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const scripts = (file: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Domains/Scripts/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('what a script step changed outside any undo step', () => {
  const call = scripts('McpScriptCall.cpp');
  const rollback = scripts('McpScriptRollback.cpp');
  const handler = scripts('McpScriptHandler.cpp');

  it('is kept for each step that answered at once, judged by the undo stack\'s top and the journal', () => {
    const dispatch = call.slice(call.indexOf('bool FRunner::Dispatch('));
    expect(dispatch).toContain('const uint64 SeqBefore = McpChangeJournal::JournalState().Seq;');
    expect(dispatch).toContain('const FGuid TopBefore = UndoTop();');
    expect(dispatch.indexOf('const FGuid TopBefore = UndoTop();')).toBeLessThan(dispatch.indexOf('Subsystem.RunHandlerInProcess('));
    expect(dispatch.indexOf('NoteOutsideUndo(SeqBefore, TopBefore);')).toBeGreaterThan(dispatch.indexOf('Subsystem.RunHandlerInProcess('));
    expect(rollback).toMatch(/if \(UndoTop\(\) != TopBefore\)\s*\{\s*return;/u);
    // A refused step had an undo step open that held its edit and kept nothing: its assets were named as not undone.
    expect(rollback).toContain('for (const FString& Package : McpChangeJournal::ChangedOutsideUndo(SeqBefore))');
  });

  it('leaves out the assets the run created, which cleanupCall names', () => {
    expect(rollback).toContain('McpHandlerUtils::GetStringArrayField(Undone, TEXT("assetsCreatedByRun"))');
    expect(rollback).toContain('Result->SetArrayField(TEXT("notUndone"), McpHandlerUtils::ToJsonStringArray(Left));');
  });

  it('makes the script not rolled back, and says so, for a run and for a trial', () => {
    expect(handler).toContain('const int32 Left = LeftByRollback(Runner, Undone.Result, Result).Num();');
    expect(handler).toMatch(/SetBoolField\(TEXT\("rolledBack"\), [^\n]*&& Left == 0\);/u);
    expect(handler).toContain('the assets in notUndone stay as they left them');
    expect(handler).toMatch(/Outcome\.bRestored = [^;]*LeftByRollback\(Runner, Undone\.Result, nullptr\)\.Num\(\) == 0;/u);
  });

  it('is a declared output of run_script', () => {
    const record = readFileSync('src/tools/catalog/capabilities/records/system-control/scripts.ts', 'utf8');
    expect(record).toContain('notUndone: { type: \'array\', items: { type: \'string\' }');
  });
});

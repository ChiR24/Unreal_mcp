// Adding a function to a Blueprint created its graph outside any transaction: the call left no undo step, so undo took
// back the call before it and a failed script's rollback left the function in place. It is one undo step now, as the
// editor's own Add Function is, cancelled where the add fails and closed before the compile and save.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = readFileSync('plugins/EngineWire/Source/EngineWire/Private/Domains/Blueprint/Functions/McpBPAddFunction.cpp', 'utf8').replace(/\r\n/gu, '\n');

describe('adding a function to a Blueprint', () => {
  const open = source.indexOf('FMcpOwnTransaction Transaction(FText::FromString(TEXT("Add Function")));');

  it('records the Blueprint before the graph is made', () => {
    expect(open).toBeGreaterThan(-1);
    const create = source.indexOf('FBlueprintEditorUtils::CreateNewGraph(', open);
    expect(source.slice(open, create)).toContain('Blueprint->Modify();');
  });

  it('drops the step on each path that adds nothing, without cancelling one it is nested in', () => {
    const body = source.slice(open, source.indexOf('Transaction.Keep();', open));
    expect(body.split('Transaction.Drop();').length - 1).toBe(2);
    expect(body).toMatch(/RemoveGraph\(Blueprint, NewGraph, EGraphRemoveFlags::MarkTransient\);\s*Transaction\.Drop\(\);/u);
  });

  it('closes the step before the compile and save', () => {
    const close = source.indexOf('Transaction.Keep();', open);
    expect(close).toBeGreaterThan(open);
    expect(close).toBeLessThan(source.indexOf('McpSafeCompileBlueprint(Blueprint);', open));
  });
});

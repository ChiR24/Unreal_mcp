// fix_coplanar kept one undo step open across its passes, and moving a Blueprint's part compiles the Blueprint. A
// compile inside an open step makes the replacement of the Blueprint's placed actors part of that step: undoing the
// fix took every placed copy of the Blueprint out of the level. The step now covers the actors and instances a pass
// moves and ends before a part is moved; the part's move is a step of its own.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const fix = readFileSync(
  'plugins/EngineWire/Source/EngineWire/Private/Domains/ControlActor/Placement/Coplanar/McpCoplanarFix.cpp',
  'utf8',
).replace(/\r\n/gu, '\n');

describe('the undo step of fix_coplanar', () => {
  it('is opened for each pass and ended before a Blueprint part is moved', () => {
    const loop = fix.slice(fix.indexOf('while (Passes < (bDryRun ? 1 : 4))'));
    const open = loop.indexOf('bDryRun ? nullptr : MakeUnique<FScopedTransaction>(NSLOCTEXT("McpCoplanar", "FixCoplanar", "Fix Coplanar Faces"))');
    const moves = loop.indexOf('McpMoveActorBy(Entry.Key, Entry.Value);');
    const close = loop.indexOf('PassStep.Reset();');
    const parts = loop.indexOf('MovePartsInBlueprints(PartMoves, bDryRun, PinnedBlueprints, BlueprintsFixed, BlueprintSkips);');
    expect(open).toBeGreaterThan(-1);
    expect(moves).toBeGreaterThan(open);
    expect(close).toBeGreaterThan(moves);
    expect(parts).toBeGreaterThan(close);
  });

  it('is not held open across the whole fix any more', () => {
    expect(fix).not.toContain('const FScopedTransaction Transaction(NSLOCTEXT("McpCoplanar"');
    expect(fix.match(/MakeUnique<FScopedTransaction>/gu)).toHaveLength(1);
  });
});

/**
 * Source contracts for the names of actors in another team's level streamed into a world a held caller is given: its
 * replies say the placeholder in their place and its log lines naming one are not shown to it.
 *
 * EngineWire.PathGate.ActorNames proves the judgment; these fail if the names stop being read from the caller's own
 * paths, are read off the game thread, outlive a change to the world, or are withheld from a request that said them.
 */

import { readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const strip = (source: string): string => source.replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');
const code = (file: string): string => strip(readFileSync(join(privateRoot, file), 'utf8').replace(/\r\n?/gu, '\n'));
// The body of a function defined at the top level of a source file, from its signature to the closing brace in column 0.
const body = (source: string, signature: RegExp): string => {
  const at = source.search(signature);
  return at < 0 ? '' : source.slice(at, source.indexOf('\n}', at));
};

describe('a held caller is not told the names of actors in a level outside its paths', () => {
  const words = code('Core/Security/McpReplyWords.cpp');
  const read = body(words, /FJudge::ForeignWords\s*\(\s*\)/u);

  it("reads them on the game thread, from the caller's paths alone", () => {
    expect(read, 'ForeignWords is defined').not.toBe('');
    expect(read).toMatch(/!\s*IsInGameThread\s*\(\s*\)[^;{]*\)\s*\{\s*return/u);
    expect(read).toContain('GetWorldContexts()');
    expect(read).toContain('AllowedPathPrefixes');
    // What the request named does not open another team's level to it.
    expect(read).not.toMatch(/\bNamed\b/u);
  });

  it('reads them again once the world changes, not only on a new frame', () => {
    const follow = body(words, /void\s+FollowNameChanges\s*\(\s*\)/u);
    for (const event of ['OnActorLabelChanged', 'PostUndoRedo', 'LevelAddedToWorld', 'LevelRemovedFromWorld', 'OnLevelActorAdded', 'OnLevelActorDeleted']) {
      expect(follow, event).toMatch(new RegExp(String.raw`${event}\b[^;]*\+\+`, 'u'));
    }
    expect(read).toMatch(/FollowNameChanges\s*\(\s*\)/u);
    expect(read).toMatch(/GFrameCounter/u);
  });

  it('says back what the request said itself', () => {
    expect(body(words, /bool\s+FJudge::IsForeign\s*\(/u)).toMatch(/^[^;]*\{\s*if\s*\(\s*Named\.Contains\(/u);
    const scope = code('Core/Security/McpReplyScope.cpp');
    expect(body(scope, /void\s+Remember\s*\(/u)).toMatch(/Named\.Append\(/u);
  });
});

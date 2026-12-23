/**
 * Source contracts for the names of actors in another team's level streamed into a world a held caller is given: its
 * replies say the placeholder in their place and its log lines naming one are not shown to it.
 *
 * EngineWire.PathGate.ActorNames and .OrdinaryNames prove the judgment; these fail if the names stop being read from the
 * caller's own paths, are read off the game thread, outlive a change to the world, are withheld from a request that said
 * them, or an ordinary word (Camera, Cube) is taken for an actor's name where no field says an actor.
 */

import { readdirSync, readFileSync } from 'node:fs';
import { basename, join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const strip = (source: string): string => source.replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');
const code = (file: string): string => strip(readFileSync(join(privateRoot, file), 'utf8').replace(/\r\n?/gu, '\n'));
// The handwritten product sources under root.
const sources = (root: string): string[] =>
  readdirSync(root, { recursive: true, encoding: 'utf8' })
    .filter((file) => /\.(?:cpp|h)$/u.test(file) && !/ThirdParty|[\\/]Tests[\\/]|Tests\.cpp$/u.test(file))
    .map((file) => join(root, file));
// The body of a function defined at the top level of a source file, from its signature to the closing brace in column 0.
const body = (source: string, signature: RegExp): string => {
  const at = source.search(signature);
  return at < 0 ? '' : source.slice(at, source.indexOf('\n}', at));
};

describe('a held caller is not told the names of actors in a level outside its paths', () => {
  const names = code('Core/Security/Names/McpForeignNames.cpp');
  const words = code('Core/Security/McpReplyWords.cpp');
  const read = body(names, /WithheldFrom\s*\(/u);

  it("reads them on the game thread, from the caller's paths alone", () => {
    expect(read, 'WithheldFrom is defined').not.toBe('');
    expect(read).toMatch(/!\s*IsInGameThread\s*\(\s*\)[^;{]*\)\s*\{\s*return/u);
    expect(read).toContain('GetWorldContexts()');
    expect(read).toContain('AllowedPathPrefixes');
    // What the request named does not open another team's level to it.
    expect(read).not.toMatch(/\bNamed\b/u);
  });

  it('reads them again once the world changes, not only on a new frame', () => {
    const follow = body(names, /void\s+FollowNameChanges\s*\(\s*\)/u);
    for (const event of ['OnActorLabelChanged', 'PostUndoRedo', 'LevelAddedToWorld', 'LevelRemovedFromWorld', 'OnLevelActorAdded', 'OnLevelActorDeleted']) {
      expect(follow, event).toMatch(new RegExp(String.raw`${event}\b[^;]*\+\+`, 'u'));
    }
    expect(read).toMatch(/FollowNameChanges\s*\(\s*\)/u);
    expect(read).toMatch(/GFrameCounter/u);
  });

  it('takes an ordinary word for a name only in a field that says an actor', () => {
    expect(body(words, /bool\s+FJudge::IsForeign\s*\(/u)).toMatch(/!\s*Name->bOrdinary\s*\|\|\s*SaysActor\(Field, \*Name\)/u);
    // Running text and a field's key say no field, and both match a name as it is spelled.
    expect(body(words, /void\s+FJudge::Words\s*\(/u)).toMatch(/!\s*Each\.bOrdinary[\s\S]*Each\.Is\(In\.Mid\(/u);
    const judge = code('Core/Security/McpReplyJudge.cpp');
    expect(judge).toMatch(/\bText\(Key, KeyReach, KeyReplaced\);/u);
    expect(judge).toMatch(/Value\(Field\.Value, Depth, FField\{Key, Class, bOfActor, Of\}\)/u);
    expect(code('Core/Security/Names/McpForeignNames.h')).toMatch(/bool Is\([^)]*\) const \{ return Name\.Equals\(Said, ESearchCase::CaseSensitive\); \}/u);
  });

  // An ordinary word is judged by its key, so a reply that starts to give an actor's name under another key gives it to
  // everyone until SaysActor knows that key.
  it("knows every key a reply gives an actor's name under", () => {
    const says = (list: string): string[] =>
      [...(new RegExp(String.raw`${list}\[\]\s*=\s*\{([^}]*)\}`, 'u').exec(words)?.[1] ?? '').matchAll(/TEXT\("(\w+)"\)/gu)].map((match) => match[1] ?? '');
    const known = new Set([...says('ActorKeys'), ...says('RelationKeys')]);
    expect(known.has('mountedOn') && known.has('attachedTo')).toBe(true);
    const elsewhere = new Set([
      'name', 'label', // beside the row's class, or in ActorRows
      'subject', // of a composition; an audit's is its finding's
      'group', 'field', 'plan', // made by the call itself, and the keys hold other things elsewhere
      'in', 'placementWarning', // running text
    ]);
    const unknown = new Set<string>();
    for (const file of sources(resolve(process.cwd(), 'plugins/EngineWire/Source'))) {
      const text = strip(readFileSync(file, 'utf8'));
      for (const [, key = '', value = ''] of text.matchAll(/Set(?:String|Array)Field\(\s*TEXT\("(\w+)"\)\s*,([^;]*);/gu)) {
        if (/McpActorRef\(|GetActorLabel\(\)|GetActorNameOrLabel\(\)/u.test(value) && !/actor/iu.test(key) && !known.has(key) && !elsewhere.has(key)) {
          unknown.add(`${key} (${basename(file)})`);
        }
      }
    }
    expect([...unknown]).toEqual([]);
  });

  it('says back what the request said itself', () => {
    expect(body(words, /bool\s+FJudge::IsForeign\s*\(/u)).toMatch(/^[^;]*\{\s*if\s*\(\s*Named\.Contains\(/u);
    const scope = code('Core/Security/McpReplyScope.cpp');
    expect(body(scope, /void\s+Remember\s*\(/u)).toMatch(/Named\.Append\(/u);
    // Every word of it: one left out past a limit would be said back only while no actor has such a label.
    expect(scope).not.toMatch(/Said\.Num\(\)/u);
  });
});

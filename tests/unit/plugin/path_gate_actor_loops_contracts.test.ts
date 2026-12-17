/**
 * Source contract: every actor loop that picks an actor by its name asks the path rule.
 *
 * A loop of its own that matched a label or name over the whole world let a path-restricted caller reach an actor in
 * another team's level (a streamed level, a sublevel). Each such loop, in any plugin, skips the actors
 * McpCapabilityPrincipal::ActiveRequestPermitsObject refuses, or calls the shared finder that does.
 */

import { readFileSync } from 'node:fs';
import { join, relative, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { pluginSources } from './plugin-contract-fixtures.js';

const pluginsRoot = resolve(process.cwd(), 'plugins');
const RULE = 'McpCapabilityPrincipal::ActiveRequestPermitsObject';
const NAME = String.raw`It->(?:GetActorLabel|GetName|GetFName|GetActorNameOrLabel|GetPathName)\(\)`;
// The name compared, tested by prefix or suffix, split, or looked up in a list of names.
const COMPARED = new RegExp(
  [
    String.raw`${NAME}\s*(?:==|!=)`,
    String.raw`(?:==|!=)\s*${NAME}`,
    String.raw`${NAME}\.(?:Equals|Compare|StartsWith|EndsWith|Split|Contains|MatchesWildcard)\(`,
    String.raw`\.Contains\(\s*${NAME}`,
  ].join('|'),
  'u',
);

// Loops that match a name for every caller on purpose.
const EXEMPT = new Map<string, string>([
  ['EngineWire/Source/EngineWire/Private/Domains/ControlActor/McpActorLookup.cpp', 'a new name is taken in any level'],
  ['EngineWire/Source/EngineWireOnline/Private/LagComp/McpLagCompState.cpp', 'the client copy of an actor already reached'],
  ['EngineWireRuntime/Source/EngineWireRuntime/Private/McpRuntimeReads.cpp', 'the running game, no editor caller'],
]);

const code = (path: string): string =>
  readFileSync(path, 'utf8')
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '');

// The body of each `for (TActorIterator<...> It ...)` loop, up to its closing brace.
const loops = (text: string): string[] => {
  const found: string[] = [];
  const head = /for\s*\(\s*TActorIterator<[^>]+>\s+It\b/gu;
  for (let m = head.exec(text); m; m = head.exec(text)) {
    const open = text.indexOf('{', m.index);
    if (open < 0) break;
    let depth = 0;
    let end = open;
    for (; end < text.length; ++end) {
      if (text[end] === '{') ++depth;
      else if (text[end] === '}' && --depth === 0) break;
    }
    found.push(text.slice(m.index, end + 1));
  }
  return found;
};

const matchesName = (loop: string): boolean => COMPARED.test(loop);

describe('actor loops that pick an actor by name keep a held caller inside its paths', () => {
  const files = pluginSources().map((file) => join(pluginsRoot, file));

  it('finds the plugin sources', () => {
    expect(files.length).toBeGreaterThan(1000);
  });

  it('every name-matching loop asks the rule', () => {
    const open: string[] = [];
    for (const file of files) {
      const rel = relative(pluginsRoot, file).split('\\').join('/');
      if (EXEMPT.has(rel)) continue;
      const text = code(file);
      if (!text.includes('TActorIterator')) continue;
      for (const loop of loops(text)) {
        if (matchesName(loop) && !loop.includes(RULE)) open.push(rel);
      }
    }
    expect(open).toEqual([]);
  });

  it('each exemption still holds a name-matching loop', () => {
    for (const rel of EXEMPT.keys()) {
      expect(loops(code(join(pluginsRoot, rel))).some(matchesName), rel).toBe(true);
    }
  });
});

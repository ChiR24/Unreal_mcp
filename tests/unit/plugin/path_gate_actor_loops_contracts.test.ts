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

// Where the bracket opened at `open` closes.
const closeOf = (text: string, open: number): number => {
  const [from, to] = text[open] === '(' ? ['(', ')'] : ['{', '}'];
  let depth = 0;
  for (let at = open; at < text.length; ++at) {
    if (text[at] === from) ++depth;
    else if (text[at] === to && --depth === 0) return at;
  }
  throw new Error(`no closing bracket for the one at ${String(open)}`);
};

// Where the statement at `at` ends: a block at its brace; an if, for or while (and an else) at the end of the statement it
// holds; anything else at its semicolon, a lambda's braces in it included.
const statementEnd = (text: string, at: number): number => {
  const start = at + text.slice(at).search(/\S/u);
  if (text[start] === '{') return closeOf(text, start);
  if (/^(?:if|for|while)\b/u.test(text.slice(start, start + 6))) {
    const end = statementEnd(text, closeOf(text, text.indexOf('(', start)) + 1);
    const other = /^\s*else\b/u.exec(text.slice(end + 1));
    return other ? statementEnd(text, end + 1 + other[0].length) : end;
  }
  for (let end = start; end < text.length; ++end) {
    if (text[end] === '(' || text[end] === '{') end = closeOf(text, end);
    else if (text[end] === ';') return end;
  }
  throw new Error(`no end for the statement at ${String(start)}`);
};

// Each `for (TActorIterator<...> It ...)` loop with the statement it runs, in braces or not.
const loops = (text: string): string[] =>
  [...text.matchAll(/for\s*\(\s*TActorIterator<[^>]+>\s+It\b/gu)].map((head) =>
    text.slice(head.index, statementEnd(text, head.index) + 1));

const matchesName = (loop: string): boolean => COMPARED.test(loop);

describe('actor loops that pick an actor by name keep a held caller inside its paths', () => {
  const files = pluginSources().map((file) => join(pluginsRoot, file));

  it('reads a loop with or without braces, up to its own end', () => {
    const head = 'for (TActorIterator<AActor> It(World); It; ++It)';
    const after = '\nreturn Other->GetActorLabel() == Name;';
    for (const body of [
      ' if (It->GetActorLabel() == Name) return *It;',
      ' if (It->GetActorLabel() == Name) { return *It; } else { ++Seen; }',
      ' { if (It->GetActorLabel() == Name) return *It; }',
      ' Names.RemoveAll([&](const FString& Each) { return Each == It->GetActorLabel(); });',
    ]) {
      expect(loops(`{ ${head}${body}${after} }`)).toEqual([head + body]);
      expect(matchesName(head + body), body).toBe(true);
    }
  });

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

  it('verify_replay picks replay actors as its caller, from the ticker that runs with none', () => {
    const probe = code(join(pluginsRoot, 'EngineWire/Source/EngineWireCinematics/Private/Replay/McpReplayProbe.cpp'));
    expect(probe).toMatch(/Caller = Asking \? .*MakeShared<FMcpCapabilityPrincipal>\(\*Asking\)/u);
    const sample = code(join(pluginsRoot, 'EngineWire/Source/EngineWireCinematics/Private/Replay/McpReplaySample.cpp'));
    expect(sample).toMatch(/AActor\* CounterpartOf\([^)]*\bCaller\)\s*\{\s*const McpCapabilityPrincipal::FActiveRequestScope \w+\(Caller\);/u);
    expect(sample).toMatch(/CounterpartOf\(World, Track, [^;]*Caller\.Get\(\)\);/u);
  });

  it('a run over a world tells a held caller that the actors of a level outside its paths were left out', () => {
    const online = 'EngineWire/Source/EngineWireOnline/Private/LagComp/';
    const crowd = 'EngineWire/Source/EngineWireGameplayAI/Private/Crowd/McpCrowdStore.cpp';
    for (const [asks, tells] of [['McpLagCompCorrections.cpp', 'McpLagCompCorrectionJudge.cpp'], ['McpLagCompRollback.cpp', 'McpLagCompJudge.cpp']].map((pair) => pair.map((file) => online + file)).concat([[crowd, crowd]])) {
      expect(code(join(pluginsRoot, asks ?? '')), asks).toMatch(/McpHandlerUtils::HasLevelOutsideCaller\((?:Server|World|&World)\)/u);
      expect(code(join(pluginsRoot, tells ?? '')), tells).toMatch(/SetStringField\(TEXT\("leftOut"\), McpHandlerUtils::LeftOutMessage\)/u);
    }
    expect(code(join(pluginsRoot, `${online}McpLagCompCorrections.cpp`))).toMatch(
      /ActiveRequestPermitsObject\(Player->GetPawn\(\)\)\)\s*\{\s*State->Driven\.Add\(Player->GetPawn\(\)\);/u);
  });

  it('a kept combat test states no hitless swing while a level its caller may not read is loaded', () => {
    const feel = code(join(pluginsRoot, 'EngineWire/Source/EngineWireGameplayAI/Private/Domains/Combat/Feel/McpFeelPlay.cpp'));
    const near = feel.slice(feel.indexOf('bool TargetNear('));
    expect(loops(near)[0]).toMatch(/if \(!McpCapabilityPrincipal::ActiveRequestPermitsObject\(\*It\)\) \{\s*return true;/u);
  });

  it('audit_companion passes over a companion placed outside its caller\'s paths before it judges one', () => {
    const audit = code(join(pluginsRoot, 'EngineWire/Source/EngineWireGameplayAI/Private/Domains/AI/Companion/McpCompanionAudit.cpp'));
    const placed = loops(audit).filter((loop) => loop.includes('Placed.Add('));
    expect(placed).toHaveLength(1);
    expect(placed[0]).toMatch(/\+\+It\) \{\s*if \(!McpCapabilityPrincipal::ActiveRequestPermitsObject\(\*It\)\) \{\s*continue;/u);
  });

  it('each exemption still holds a name-matching loop', () => {
    for (const rel of EXEMPT.keys()) {
      expect(loops(code(join(pluginsRoot, rel))).some(matchesName), rel).toBe(true);
    }
  });
});

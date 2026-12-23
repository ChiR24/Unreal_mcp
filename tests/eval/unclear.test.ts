// tests/eval/unclear.test.ts
// Holds the word half of "none of these clearly matches" (Search/Unclear/McpSearchUnclear.cpp), what search judges its
// first row by where the cross-encoder is off: requests with an answer are not told so, jobs nothing is made for are. The
// counts are measured; a change may better them, never worsen them to pass. The whole rule, with the cross-encoder, is
// held by the EngineWire.Gateway.SearchHeldOut automation test.

import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { finalRegistryRecords, readSource } from './fixtures.js';
import { nativeHeld, nativeScored } from './native-rerank.js';
import { PLAIN_PROBE, type PlainProbeCase } from './plain-probe.data.js';
import { EVERYDAY_PROBE, NONE_LONG, NONE_SHORT } from './unclear-probe.data.js';
import { WORDING_PROBE } from './wording-probe.data.js';

const source = readSource(join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'MCP', 'Gateway', 'Search', 'Unclear', 'McpSearchUnclear.cpp'));
const constant = (name: string): number => Number(source.match(new RegExp(`constexpr (?:double|int32) ${name} = ([0-9.]+);`, 'u'))?.[1]);
const HELD_BY_WORDS = constant('HeldByWords');
const MOST_WORDS = constant('MostWords');

const isShort = (query: string): boolean => query.trim().split(/\s+/u).length <= MOST_WORDS;
const isUnclear = (query: string): boolean => {
  const first = nativeScored(query)[0]?.id;
  return first === undefined || nativeHeld(query, first) < HELD_BY_WORDS;
};
/** The short requests whose first row is right and which are told all the same that nothing clearly matches. */
const falseAlarms = (cases: readonly PlainProbeCase[]): string[] =>
  cases.filter((entry) => isShort(entry.query) && entry.accepted.includes(String(nativeScored(entry.query)[0]?.id)) && isUnclear(entry.query)).map((entry) => entry.query);

describe('a search nothing clearly matches', () => {
  it('reads its constants from the C++', () => {
    expect(HELD_BY_WORDS).toBeGreaterThan(0);
    expect(MOST_WORDS).toBeGreaterThan(0);
  });

  it('is not said of a plain request search answers', () => {
    // Every fifth probe: the set is long and each search ranks the whole catalogue.
    expect(falseAlarms(PLAIN_PROBE.filter((_, at) => at % 5 === 0)).length).toBeLessThanOrEqual(1);
  });

  it('is seldom said of a request in a user\'s own words that search answers', () => {
    expect(falseAlarms(WORDING_PROBE).length).toBeLessThanOrEqual(6);
    expect(falseAlarms(EVERYDAY_PROBE).length).toBeLessThanOrEqual(0);
  });

  it('is said of half the jobs no capability is made for', () => {
    expect([...NONE_SHORT, ...NONE_LONG].filter((query) => isShort(query) && isUnclear(query)).length).toBeGreaterThanOrEqual(63);
  });

  it('names only capabilities the catalogue has', () => {
    const ids = new Set(finalRegistryRecords().map((record) => String(record.id)));
    expect(EVERYDAY_PROBE.flatMap((entry) => entry.accepted).filter((id) => !ids.has(id))).toEqual([]);
    const advice = source.match(/Advice = ([\s\S]*?);\n/u)?.[1] ?? '';
    const named = [...advice.matchAll(/\((inspect|control_actor|blueprint|system_control) ([a-z_]+)(?:, ([a-z_]+))?/gu)]
      .flatMap(([, tool, ...actions]) => actions.filter(Boolean).map((action) => `${tool}.${action}`));
    expect(named.length).toBeGreaterThanOrEqual(5);
    expect(named.filter((id) => !ids.has(id))).toEqual([]);
  });
});

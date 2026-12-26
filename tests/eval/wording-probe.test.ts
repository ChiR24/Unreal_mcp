// tests/eval/wording-probe.test.ts
// Holds search to floors on the wording probe, requests in a user's own words: how many rank an accepted capability
// first, and how many find one on the first page the native door sends (it stops where a row scores under
// McpSearchKeepRatioPercent of the first, so a small model reads few rows). The floors are measured counts; raise them
// when a change gains cases, never lower them to make a change pass.

import { describe, expect, it } from 'vitest';
import { finalRegistryRecords } from './fixtures.js';
import { firstPage, KEEP_RATIO_PERCENT, nativeScored } from './native-rerank.js';
import { PLAIN_PROBE, type PlainProbeCase } from './plain-probe.data.js';
import { WORDING_PROBE } from './wording-probe.data.js';

const FLOORS = { first: 227, page: 274, plainPage: 1205 } as const;

const count = (cases: readonly PlainProbeCase[], hit: (entry: PlainProbeCase) => boolean): number => cases.filter(hit).length;

describe('wording probe', () => {
  it('accepts only capabilities that exist', () => {
    const ids = new Set(finalRegistryRecords().map((record) => String(record.id)));
    for (const entry of WORDING_PROBE) {
      for (const id of entry.accepted) expect(ids.has(id), `${entry.query} -> ${id}`).toBe(true);
    }
  });

  it(`ranks an accepted capability first for at least ${FLOORS.first}`, () => {
    expect(count(WORDING_PROBE, (entry) => entry.accepted.includes(String(nativeScored(entry.query)[0]?.id)))).toBeGreaterThanOrEqual(FLOORS.first);
  });

  it(`puts an accepted capability on the first page for at least ${FLOORS.page}`, () => {
    expect(KEEP_RATIO_PERCENT).toBeGreaterThan(0);
    expect(count(WORDING_PROBE, (entry) => firstPage(entry.query).some((id) => entry.accepted.includes(id)))).toBeGreaterThanOrEqual(FLOORS.page);
  });

  it(`puts a plain-phrasing probe answer on the first page for at least ${FLOORS.plainPage}`, () => {
    expect(count(PLAIN_PROBE, (entry) => firstPage(entry.query).some((id) => entry.accepted.includes(id)))).toBeGreaterThanOrEqual(FLOORS.plainPage);
  });
});

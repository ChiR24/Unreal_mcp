// tests/eval/wording-probe.test.ts
// Holds search to floors on the wording probe, requests in a user's own words: how many rank an accepted capability
// first, and how many find one on the first page the native door sends (it stops where a row scores under
// McpSearchKeepRatioPercent of the first, so a small model reads few rows). The floors are measured counts; raise them
// when a change gains cases, never lower them to make a change pass.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { finalRegistryRecords, GATEWAY_DEFAULT_SEARCH_LIMIT } from './fixtures.js';
import { nativeScored } from './native-rerank.js';
import { PLAIN_PROBE, type PlainProbeCase } from './plain-probe.data.js';
import { WORDING_PROBE } from './wording-probe.data.js';

const FLOORS = { first: 227, page: 274, plainPage: 1197 } as const;

const nativeHeader = readFileSync(join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'MCP', 'Gateway', 'McpNativeGatewaySearch.h'), 'utf8');
const KEEP_RATIO_PERCENT = Number(nativeHeader.match(/constexpr int32 McpSearchKeepRatioPercent = (\d+);/u)?.[1]);

/** The ids of the first page McpGatewaySearchCapabilities sends for the query at the default limit. */
function firstPage(query: string): string[] {
  const scored = nativeScored(query);
  const page: string[] = [];
  for (const row of scored) {
    if (page.length >= GATEWAY_DEFAULT_SEARCH_LIMIT) break;
    if (page.length >= 3 && row.score * 100 < (scored[0]?.score ?? 0) * KEEP_RATIO_PERCENT) break;
    page.push(row.id);
  }
  return page;
}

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

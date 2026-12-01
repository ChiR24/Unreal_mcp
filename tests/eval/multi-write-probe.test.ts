// tests/eval/multi-write-probe.test.ts
// Holds the multi-property write path to its contract: a request that changes several properties finds a write that
// takes them in one call, that write's catalog entry shows the call and the diff it answers with, and the native
// handlers fill that diff (before, or unchanged) on every row. The floors are measured counts; raise them when a change
// gains cases, never lower them to make a change pass.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { finalRegistryRecords, GATEWAY_DEFAULT_SEARCH_LIMIT } from './fixtures.js';
import { MULTI_WRITE_PROBE } from './multi-write-probe.data.js';
import { nativeScored } from './native-rerank.js';

const FLOORS = { first: 6, page: 10 } as const;

const PRIVATE = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private');
const nativeHeader = readFileSync(join(PRIVATE, 'MCP', 'Gateway', 'McpNativeGatewaySearch.h'), 'utf8');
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

const record = (id: string) => finalRegistryRecords().find((entry) => String(entry.id) === id);
const source = (...path: string[]) => readFileSync(join(PRIVATE, ...path), 'utf8');

describe('multi-write probe', () => {
  it('accepts only capabilities that exist', () => {
    for (const entry of MULTI_WRITE_PROBE) {
      for (const id of entry.accepted) expect(record(id), `${entry.query} -> ${id}`).toBeDefined();
    }
  });

  it(`ranks a one-call write first for at least ${FLOORS.first}`, () => {
    const hits = MULTI_WRITE_PROBE.filter((entry) => entry.accepted.includes(String(nativeScored(entry.query)[0]?.id))).length;
    expect(hits).toBeGreaterThanOrEqual(FLOORS.first);
  });

  it(`puts a one-call write on the first page for at least ${FLOORS.page}`, () => {
    const hits = MULTI_WRITE_PROBE.filter((entry) => firstPage(entry.query).some((id) => entry.accepted.includes(id))).length;
    expect(hits).toBeGreaterThanOrEqual(FLOORS.page);
  });

  it('shows the one-call write and the diff it answers with', () => {
    const setProperty = record('inspect.set_property');
    const output = setProperty?.schemas.output as { properties?: Record<string, { description?: string }> } | undefined;
    for (const field of ['properties', 'targets']) {
      expect(output?.properties?.[field]?.description, field).toMatch(/before/u);
      expect(output?.properties?.[field]?.description, field).toMatch(/unchanged/u);
    }
    const example = setProperty?.examples[0] as { input: Record<string, unknown>; output: { properties?: Array<Record<string, unknown>> } } | undefined;
    expect(Object.keys(example?.input.properties ?? {}).length, 'the example writes several properties in one call').toBeGreaterThanOrEqual(2);
    const rows = example?.output.properties ?? [];
    expect(rows.some((row) => 'before' in row), 'a row names the value its write replaced').toBe(true);
    expect(rows.some((row) => row.unchanged === true), 'a row says its write changed nothing').toBe(true);
  });

  it('fills the diff on every row the native writes send', () => {
    const diff = source('Domains', 'Property', 'McpPropWriteDiff.cpp');
    expect(diff).toContain('Reply.SetBoolField(TEXT("unchanged"), true)');
    expect(diff).toContain('Reply.SetField(TEXT("before"), Before)');
    // A single write states its own diff, and a batch row carries the one its write stated.
    expect(source('Domains', 'Property', 'McpPropObjectSet.cpp')).toContain('McpPropertyDiff::AddWriteDiff(');
    expect(source('Domains', 'Property', 'McpPropActorAccess.cpp')).toContain('McpPropertyDiff::AddWriteDiff(');
    const batch = source('Domains', 'Property', 'McpPropObjectSetBatch.cpp');
    expect(batch.match(/TEXT\("before"\), TEXT\("unchanged"\)/gu)?.length, 'properties rows and targets rows').toBe(2);
    expect(source('Domains', 'ControlActor', 'McpActorComponentProps.cpp')).toContain('McpPropertyDiff::Rows(');
  });
});


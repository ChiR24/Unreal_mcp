// tests/eval/search-statistics.test.ts
// BM25's collection statistics (McpSearchBm25.h): the native index and its TypeScript copy (native-rerank.ts) read
// them from Resources/Search/bm25-statistics.json, frozen with the ranking weights fitted on them, so a record added
// or reworded moves its own scores and no other record's. A refit of the weights first writes the file again from the
// catalog as it is then:
//   SEARCH_STATISTICS_WRITE=1 npx vitest run --config tests/eval/vitest.eval.config.ts tests/eval/search-statistics.test.ts

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { readSource } from './fixtures.js';
import { BM25_STATISTICS_FILE, formatBm25Statistics, frozenBm25Statistics, liveBm25Statistics, parseBm25Statistics } from './native-rerank.js';

const nativeBm25 = readSource(join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'MCP', 'Gateway', 'Search', 'McpSearchBm25.cpp'));

describe('BM25 collection statistics', () => {
  it.runIf(process.env.SEARCH_STATISTICS_WRITE === '1')('writes the catalog\'s own statistics for a refit', () => {
    writeFileSync(BM25_STATISTICS_FILE, formatBm25Statistics(liveBm25Statistics()));
  });

  it('reads the frozen file the native index reads', () => {
    expect(nativeBm25).toContain('TEXT("Resources"), TEXT("Search"), TEXT("bm25-statistics.json")');
    expect(nativeBm25).toContain('new FMcpSearchBm25Index(Store.GetRecords(), FMcpSearchBm25Statistics::Frozen())');
    const frozen = frozenBm25Statistics();
    expect(frozen, `${BM25_STATISTICS_FILE} is missing or out of range`).toBeDefined();
    expect(frozen?.documents.size).toBeGreaterThan(0);
  });

  it('keeps the file as it writes it: words in ASCII order, one to a line', () => {
    const frozen = frozenBm25Statistics();
    if (!frozen) throw new Error(`${BM25_STATISTICS_FILE} does not read`);
    expect(readSource(BM25_STATISTICS_FILE)).toBe(formatBm25Statistics(frozen));
  });

  it('reads back what it writes', () => {
    const live = liveBm25Statistics();
    expect(parseBm25Statistics(formatBm25Statistics(live))).toEqual(live);
  });

  it('refuses a file with a field missing or out of range, as the native index does', () => {
    const file = (records: unknown, fieldLengths: unknown, documents: unknown): string => JSON.stringify({ records, fieldLengths, documents });
    expect(parseBm25Statistics(file(2, [1, 2, 3, 4, 5], { cue: 2 }))?.documents.get('cue')).toBe(2);
    expect(parseBm25Statistics(file(0, [1, 2, 3, 4, 5], {}))).toBeUndefined();
    expect(parseBm25Statistics(file(2, [1, 2, 3, 4], { cue: 1 }))).toBeUndefined();
    expect(parseBm25Statistics(file(2, [1, 2, -3, 4, 5], { cue: 1 }))).toBeUndefined();
    expect(parseBm25Statistics(file(2, [1, 2, 3, 4, 5], { cue: 3 }))).toBeUndefined();
    expect(parseBm25Statistics(file(2, [1, 2, 3, 4, 5], { cue: 0 }))).toBeUndefined();
    expect(parseBm25Statistics(file(2, [1, 2, 3, 4, 5], { cue: 1.5 }))).toBeUndefined();
    expect(parseBm25Statistics(file(2, [1, 2, 3, 4, 5], [1]))).toBeUndefined();
    expect(parseBm25Statistics(JSON.stringify({ records: 2, fieldLengths: [1, 2, 3, 4, 5] }))).toBeUndefined();
  });
});

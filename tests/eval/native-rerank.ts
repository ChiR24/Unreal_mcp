// tests/eval/native-rerank.ts
// A TypeScript copy of the native gateway's reranker (Private/MCP/Gateway/Search/McpSearchBm25.cpp and
// McpSearchRerank.cpp): field-weighted BM25 over each record's names, topics, summary, when-to-use and
// family/domain/parent, the match rules' own ranking (native-ranker.ts), and what the request's first word asks for,
// combined by the learned weights McpSearchRerank.cpp holds. Its weights and constants are read from the C++ source,
// so a value changed on one side only fails native-gate.test.ts. Like the C++ index, BM25 takes its collection
// statistics from Resources/Search/bm25-statistics.json (search-statistics.test.ts).

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { compareAscii } from '../../src/utils/serialization/ordering.js';
import { GATEWAY_DEFAULT_SEARCH_LIMIT, readSource } from './fixtures.js';
import type { GatewayRanker } from './measure-retrieval.js';
import {
  type NativeRecord, RETRIEVAL_FUNCTION_WORDS, lastSegment, nativeReadQuery, nativeRecords, nativeRuleScored, nativeSplitCamelCase, searchWords,
} from './native-ranker.js';

const SEARCH = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'MCP', 'Gateway', 'Search');
export const BM25_STATISTICS_FILE = join('plugins', 'EngineWire', 'Resources', 'Search', 'bm25-statistics.json');
const bm25Source = readSource(join(SEARCH, 'McpSearchBm25.h'));
const rerankSource = readSource(join(SEARCH, 'McpSearchRerank.cpp'));
const intentSource = readSource(join(SEARCH, 'McpSearchIntent.cpp'));

const constant = (source: string, name: string): number => {
  const value = Number(source.match(new RegExp(`constexpr double ${name} = (-?[0-9.]+);`, 'u'))?.[1]);
  if (!Number.isFinite(value)) throw new Error(`${name} is not a constexpr double`);
  return value;
};
const wordList = (source: string, name: string): ReadonlySet<string> => {
  const start = source.indexOf(`${name}[]`);
  return new Set([...source.slice(start, source.indexOf('};', start)).matchAll(/TEXT\("([a-z]+)"\)/gu)].map((match) => String(match[1])));
};

export const BM25_K1 = constant(bm25Source, 'McpBm25K1');
export const BM25_B = constant(bm25Source, 'McpBm25B');
/** McpBm25FieldWeights: names, topics, summary, whenToUse, context, in EMcpSearchField order. */
export const BM25_FIELD_WEIGHTS: readonly number[] = (() => {
  const start = bm25Source.indexOf('McpBm25FieldWeights[');
  return [...bm25Source.slice(start, bm25Source.indexOf('};', start)).matchAll(/(-?[0-9]+\.[0-9]+)/gu)].map((match) => Number(match[1]));
})();
/** McpRerankWeights, one per feature in EMcpRerankFeature order. */
export const RERANK_WEIGHTS: readonly number[] = (() => {
  const start = rerankSource.indexOf('McpRerankWeights[');
  return [...rerankSource.slice(start, rerankSource.indexOf('};', start)).matchAll(/(-?[0-9]+\.[0-9]+)/gu)].map((match) => Number(match[1]));
})();
export const RERANK_SCORE_SCALE = constant(rerankSource, 'McpRerankScoreScale');
const READ_INTENT = wordList(intentSource, 'ReadIntentWords');
const DELETE_INTENT = wordList(intentSource, 'DeleteIntentWords');

const FIELD_COUNT = 5;
/** McpSearchBm25Terms: the folded content words of a record field, its CamelCase split first ('SoundCue' -> sound, cue). */
const terms = (text: string): string[] =>
  searchWords(nativeSplitCamelCase(text)).filter((word) => !RETRIEVAL_FUNCTION_WORDS.has(word));

type IndexedRecord = {
  readonly record: NativeRecord;
  readonly counts: readonly ReadonlyMap<string, number>[];
  readonly lengths: readonly number[];
  readonly words: ReadonlySet<string>;
  readonly own: ReadonlySet<string>;
};
type Bm25Index = { readonly records: readonly IndexedRecord[]; readonly idf: ReadonlyMap<string, number>; readonly average: readonly number[] };
/** FMcpSearchBm25Statistics: a record count, each field's summed length over those records, and how many hold each word. */
export type Bm25Statistics = { readonly records: number; readonly fieldLengths: readonly number[]; readonly documents: ReadonlyMap<string, number> };

let indexed: readonly IndexedRecord[] | undefined;
/** Each record's field term counts, as FMcpSearchBm25Index indexes them. */
function indexedRecords(): readonly IndexedRecord[] {
  return indexed ??= nativeRecords().map((record): IndexedRecord => {
    const fields = [
      [lastSegment(record.id), ...record.aliases.map(lastSegment)].flatMap(terms),
      record.topics.flatMap(terms),
      terms(record.summary),
      record.whenToUse.flatMap(terms),
      [record.family, record.domain, record.parent].flatMap(terms),
    ];
    const counts = fields.map((field) => {
      const map = new Map<string, number>();
      for (const word of field) map.set(word, (map.get(word) ?? 0) + 1);
      return map;
    });
    return { record, counts, lengths: fields.map((field) => field.length), words: new Set(fields.flat()), own: new Set(terms(lastSegment(record.id))) };
  });
}

/** The catalog's statistics as its records are now: what a refit writes to bm25-statistics.json. */
export function liveBm25Statistics(): Bm25Statistics {
  const records = indexedRecords();
  const documents = new Map<string, number>();
  for (const entry of records) for (const word of entry.words) documents.set(word, (documents.get(word) ?? 0) + 1);
  return {
    records: records.length,
    fieldLengths: Array.from({ length: FIELD_COUNT }, (_, field) => records.reduce((sum, entry) => sum + (entry.lengths[field] ?? 0), 0)),
    documents: new Map([...documents].sort(([left], [right]) => compareAscii(left, right))),
  };
}

/** FMcpSearchBm25Statistics::Parse: undefined when a field is missing or out of range. */
export function parseBm25Statistics(json: string): Bm25Statistics | undefined {
  const value = JSON.parse(json) as { records?: unknown; fieldLengths?: unknown; documents?: unknown };
  const { records, fieldLengths, documents } = value;
  if (typeof records !== 'number' || !Number.isInteger(records) || records < 1) return undefined;
  if (!Array.isArray(fieldLengths) || fieldLengths.length !== FIELD_COUNT || !fieldLengths.every((sum) => typeof sum === 'number' && sum >= 0)) return undefined;
  if (typeof documents !== 'object' || documents === null || Array.isArray(documents)) return undefined;
  const counts = Object.entries(documents as Record<string, unknown>);
  if (!counts.every(([, count]) => typeof count === 'number' && Number.isInteger(count) && count >= 1 && count <= records)) return undefined;
  // JSON.parse puts integer-like keys ('0', '10') first; the file holds every word in ASCII order.
  const sorted = (counts as [string, number][]).sort(([left], [right]) => compareAscii(left, right));
  return { records, fieldLengths: fieldLengths as number[], documents: new Map(sorted) };
}

/** FMcpSearchBm25Statistics::Frozen: bm25-statistics.json, or undefined when it is missing or does not read. */
export function frozenBm25Statistics(): Bm25Statistics | undefined {
  try {
    return parseBm25Statistics(readFileSync(BM25_STATISTICS_FILE, 'utf8'));
  } catch {
    return undefined;
  }
}

/** bm25-statistics.json's text for these statistics: the words in ASCII order, one to a line. */
export function formatBm25Statistics(statistics: Bm25Statistics): string {
  const words = [...statistics.documents].map(([word, count]) => `    ${JSON.stringify(word)}: ${count}`);
  return `{\n  "records": ${statistics.records},\n  "fieldLengths": [${statistics.fieldLengths.join(', ')}],\n  "documents": {\n${words.join(',\n')}\n  }\n}\n`;
}

let index: Bm25Index | undefined;
/** FMcpSearchBm25Index::Get: each record's field term counts, and each term's idf and the mean field lengths from the
 *  frozen statistics (a word they lack counts the records that hold it now, at most their record count). */
export function bm25Index(): Bm25Index {
  if (index) return index;
  const records = indexedRecords();
  const live = liveBm25Statistics();
  const statistics = frozenBm25Statistics() ?? live;
  const n = statistics.records;
  const idf = new Map([...live.documents].map(([word, count]) => {
    const holding = Math.min(statistics.documents.get(word) ?? count, n);
    return [word, Math.log(1 + (n - holding + 0.5) / (holding + 0.5))];
  }));
  const average = statistics.fieldLengths.map((sum) => sum / Math.max(1, n));
  return index = { records, idf, average };
}

/** McpSearchBm25: the record's BM25 for the query terms over the fields weighted by weights (one per field). */
function bm25(entry: IndexedRecord, query: readonly string[], weights: readonly number[]): number {
  const { idf, average } = bm25Index();
  let score = 0;
  for (const word of query) {
    let tf = 0;
    for (let field = 0; field < FIELD_COUNT; field += 1) {
      const weight = weights[field] ?? 0;
      const count = entry.counts[field]?.get(word) ?? 0;
      if (weight === 0 || count === 0) continue;
      tf += weight * count / (1 - BM25_B + BM25_B * (entry.lengths[field] ?? 0) / Math.max(average[field] ?? 1, 1e-9));
    }
    if (tf > 0) score += (idf.get(word) ?? 0) * tf * (BM25_K1 + 1) / (tf + BM25_K1);
  }
  return score;
}

const only = (field: number): number[] => Array.from({ length: FIELD_COUNT }, (_, at) => (at === field ? 1 : 0));

export type RerankCandidate = { readonly id: string; readonly features: readonly number[] };

/** McpSearchRerankFeatures: every record a match rule fires on or BM25 scores, with its features in EMcpRerankFeature order. */
export function nativeRerankFeatures(intent: string): readonly RerankCandidate[] {
  const query = nativeReadQuery(intent);
  const content = [...new Set(searchWords(query).filter((word) => !RETRIEVAL_FUNCTION_WORDS.has(word)))];
  const { records, idf } = bm25Index();
  const rules = nativeRuleScored(intent);
  const ruleRank = new Map(rules.map((entry, at) => [entry.id, at]));
  const ruleTop = rules[0]?.score ?? 0;
  const ruleMargin = rules.length > 1 && ruleTop > 0 ? (ruleTop - (rules[1]?.score ?? 0)) / ruleTop : 1;
  const totals = records.map((entry) => bm25(entry, content, BM25_FIELD_WEIGHTS));
  const order = records.map((_, at) => at).sort((left, right) => (totals[right] ?? 0) - (totals[left] ?? 0) || left - right);
  const bm25Rank = new Map(order.map((record, at) => [record, at]));
  const candidates = records.map((_, at) => at).filter((at) => (totals[at] ?? 0) > 0 || ruleRank.has(records[at]?.record.id ?? ''));
  if (candidates.length === 0) return [];
  const best = (values: readonly number[]): number => Math.max(...values) || 1;
  const topTotal = best(candidates.map((at) => totals[at] ?? 0));
  const perField = Array.from({ length: FIELD_COUNT }, (_, field) => candidates.map((at) => bm25(records[at] as IndexedRecord, content, only(field))));
  const fieldTop = perField.map(best);
  const first = query.match(/[a-z0-9]+/u)?.[0] ?? '';
  const asksRead = READ_INTENT.has(first);
  const asksDelete = DELETE_INTENT.has(first);
  const asked = new Set(content);
  const askedIdf = content.reduce((sum, word) => sum + (idf.get(word) ?? 0), 0) || 1;
  return candidates.map((at, row) => {
    const entry = records[at] as IndexedRecord;
    const rank = ruleRank.get(entry.record.id);
    const ruleScore = rank === undefined ? 0 : (rules[rank]?.score ?? 0);
    const ownAsked = [...entry.own].filter((word) => asked.has(word)).length;
    const effect = entry.record.effect;
    return {
      id: entry.record.id,
      features: [
        (totals[at] ?? 0) / topTotal,
        1 / (1 + (bm25Rank.get(at) ?? 0)),
        rank === undefined ? 0 : 1 / (1 + rank),
        ...perField.map((scores, field) => (scores[row] ?? 0) / (fieldTop[field] ?? 1)),
        asksRead && effect === 'read' ? 1 : 0,
        asksRead && effect !== 'read' ? 1 : 0,
        asksDelete && effect === 'destructive' ? 1 : 0,
        !asksDelete && effect === 'destructive' ? 1 : 0,
        ruleTop > 0 ? ruleScore / ruleTop : 0,
        rank === 0 ? ruleMargin : 0,
        content.filter((word) => entry.words.has(word)).reduce((sum, word) => sum + (idf.get(word) ?? 0), 0) / askedIdf,
        entry.own.size > 0 ? ownAsked / entry.own.size : 0,
        entry.own.size > 0 && ownAsked === entry.own.size ? 1 : 0,
      ],
    };
  });
}

/** Every record the native door ranks for a query, best first: its score is McpRerankScoreScale times its share of the
 * first row's (exp of the weighted features less the first row's), rounded, so the first row scores the scale. */
export function nativeScored(intent: string): readonly { readonly id: string; readonly score: number }[] {
  const candidates = nativeRerankFeatures(intent);
  const raw = candidates.map((candidate) => candidate.features.reduce((sum, value, at) => sum + value * (RERANK_WEIGHTS[at] ?? 0), 0));
  const top = Math.max(...raw);
  return candidates
    .map((candidate, at) => ({ id: candidate.id, score: Math.floor(RERANK_SCORE_SCALE * Math.exp((raw[at] ?? 0) - top) + 0.5) }))
    .sort((left, right) => right.score - left.score || compareAscii(left.id, right.id));
}

/**
 * HeldShare (Search/Unclear/McpSearchUnclear.cpp): the share of the request's content words a record
 * holds, each weighted by its idf, a word no record holds as the rarest there is.
 */
export function nativeHeld(intent: string, id: string): number {
  const { records, idf } = bm25Index();
  const entry = records.find((each) => each.record.id === id);
  const content = [...new Set(searchWords(nativeReadQuery(intent)).filter((word) => !RETRIEVAL_FUNCTION_WORDS.has(word)))];
  const rarest = Math.max(...idf.values());
  const weight = (words: readonly string[]): number => words.reduce((sum, word) => sum + (idf.get(word) ?? rarest), 0);
  return entry === undefined || content.length === 0 ? 0 : weight(content.filter((word) => entry.words.has(word))) / weight(content);
}

const nativeHeader = readSource(join(SEARCH, '..', 'McpNativeGatewaySearch.h'));
export const KEEP_RATIO_PERCENT = Number(nativeHeader.match(/constexpr int32 McpSearchKeepRatioPercent = (\d+);/u)?.[1]);

/** The first page uses the native score cutoff after at least three rows, unlike the fixed-size ranker below. */
export function firstPage(query: string): string[] {
  const scored = nativeScored(query);
  const page: string[] = [];
  for (const row of scored) {
    if (page.length >= GATEWAY_DEFAULT_SEARCH_LIMIT) break;
    if (page.length >= 3 && row.score * 100 < (scored[0]?.score ?? 0) * KEEP_RATIO_PERCENT) break;
    page.push(row.id);
  }
  return page;
}

export const nativeSearchRanker: GatewayRanker = (intent, limit) =>
  nativeScored(intent).slice(0, limit).map((entry) => entry.id);

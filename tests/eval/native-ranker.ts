// tests/eval/native-ranker.ts
// A TypeScript copy of the native gateway's match rules
// (Private/MCP/Gateway/McpNativeGatewaySearchMatch.cpp, McpNativeGatewaySearch.cpp and Search/), which the reranker
// (native-rerank.ts) reads as one of its features, so the eval gate measures search without an editor. Its word lists
// are read from the C++ source; native-gate.test.ts pins its weights to it, so a constant changed on one side only
// fails there.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import type { CapabilityRecord } from '../../src/tools/catalog/capabilities/model.js';
import { compareAscii } from '../../src/utils/serialization/ordering.js';
import { finalRegistryRecords } from './fixtures.js';
import type { GatewayRanker } from './measure-retrieval.js';

const GATEWAY = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'MCP', 'Gateway');
const NATIVE_MATCH_FILE = 'McpNativeGatewaySearchMatch.cpp';
const NATIVE_INTENT_FILE = join('Search', 'McpSearchIntent.cpp');

/** One `const TCHAR* const <name>[] = { TEXT("..."), ... };` array of the C++ ranker. */
function nativeWordList(file: string, name: string): ReadonlySet<string> {
  const source = readFileSync(join(GATEWAY, file), 'utf8');
  const start = source.indexOf(`${name}[]`);
  if (start < 0) throw new Error(`${name}[] is not in ${file}`);
  const block = source.slice(start, source.indexOf('};', start));
  return new Set([...block.matchAll(/TEXT\("([a-z]+)"\)/gu)].map((match) => String(match[1])));
}

export const RETRIEVAL_FUNCTION_WORDS = nativeWordList(NATIVE_MATCH_FILE, 'FunctionWords');
const RETRIEVAL_READ_INTENT_WORDS = nativeWordList(NATIVE_INTENT_FILE, 'ReadIntentWords');
const RETRIEVAL_DELETE_INTENT_WORDS = nativeWordList(NATIVE_INTENT_FILE, 'DeleteIntentWords');

export const NATIVE_RULE_WEIGHTS = {
  'id-exact': 100, id: 50, family: 20, domain: 15, topic: 12, summary: 8, parent: 5,
} as const;
export const NATIVE_WORD_COVERAGE_BONUS = 5;
export const NATIVE_ACTION_COVERED_BONUS = 50;
export const NATIVE_FULL_COVERAGE_BONUS = 100;
export const NATIVE_PHRASE_TOPIC_BONUS = 50;
export const NATIVE_READ_INTENT_BONUS = 40;
export const NATIVE_DELETE_INTENT_BONUS = 40;
export const NATIVE_GENERIC_WORD_TOOLS = 10;

export type NativeRecord = {
  readonly id: string;
  readonly aliases: readonly string[];
  readonly family: string;
  readonly domain: string;
  readonly topics: readonly string[];
  readonly summary: string;
  readonly whenToUse: readonly string[];
  readonly parent: string;
  readonly effect: string;
};

/** Suffix rewrites only (FoldInflection), then the delete synonyms (FoldSynonym). A function word stays whole. */
function foldWord(word: string): string {
  if (RETRIEVAL_FUNCTION_WORDS.has(word)) return word;
  const length = word.length;
  let folded = word;
  if (length > 4 && folded.endsWith('ies')) folded = `${folded.slice(0, -3)}y`;
  else if (length > 4 && ['ses', 'xes', 'ches', 'shes'].some((suffix) => folded.endsWith(suffix))) folded = folded.slice(0, -2);
  else if (length > 3 && folded.endsWith('s') && !folded.endsWith('ss')) folded = folded.slice(0, -1);
  else if (length > 5 && folded.endsWith('ing')) folded = folded.slice(0, -3);
  else if (length > 4 && folded.endsWith('ed')) folded = folded.slice(0, -2);
  return folded === 'remove' || folded === 'destroy' || folded === 'erase' ? 'delete' : folded;
}

/** McpSplitCamelCaseWord: the parts of one ASCII alphanumeric run at its CamelCase boundaries ("GameplayEffect" ->
 * Gameplay, Effect; "DSLParser" -> DSL, Parser). A boundary is a lower-case letter before an upper-case one, unless the
 * lower-case letters open the run and no lower-case letter follows ("sRGB", "iOS", "macOS"); or the last letter of an
 * upper-case run before a lower-case one, unless that would leave one letter in front ("UObject", "AActor") or the
 * lower-case one is a closing plural s ("LODs", "NPCs"). A digit is never a boundary ("Texture2D", "K2Node"). */
export function nativeSplitCamelCaseWord(run: string): string[] {
  const upper = (ch: string): boolean => ch >= 'A' && ch <= 'Z';
  const lower = (ch: string): boolean => ch >= 'a' && ch <= 'z';
  const parts: string[] = [];
  let start = 0;
  for (let at = 1; at < run.length; at += 1) {
    const prev = run.charAt(at - 1);
    const next = run.charAt(at + 1);
    if (!upper(run.charAt(at))) continue;
    const split = lower(prev)
      ? !(/^[a-z]+$/u.test(run.slice(0, at)) && !/[a-z]/u.test(run.slice(at)))
      : upper(prev) && lower(next) && at - start > 1 && !(next === 's' && at + 2 === run.length);
    if (!split) continue;
    parts.push(run.slice(start, at));
    start = at;
  }
  parts.push(run.slice(start));
  return parts;
}

/** McpSplitCamelCase: the raw query with a space at each boundary of nativeSplitCamelCaseWord, before it is
 * lower-cased, so an engine class name typed whole reads as its words. */
export function nativeSplitCamelCase(text: string): string {
  return text.replace(/[A-Za-z0-9]+/gu, (run) => nativeSplitCamelCaseWord(run).join(' '));
}

// Record text repeats across every query of a probe; re-tokenizing it per query word took the
// 364-case plain probe past vitest's 10 s budget.
const wordCache = new Map<string, string[]>();
export const searchWords = (text: string): string[] => {
  let words = wordCache.get(text);
  if (words === undefined) {
    words = (text.toLowerCase().match(/[a-z0-9]+/gu) ?? []).map(foldWord);
    wordCache.set(text, words);
  }
  return words;
};
export const lastSegment = (id: string): string => id.slice(id.lastIndexOf('.') + 1);
const containsWord = (text: string, word: string): boolean => searchWords(text).includes(word);
const actionKey = (id: string): string => searchWords(lastSegment(id)).join('_');

function actionHasWord(record: NativeRecord, word: string): boolean {
  return containsWord(lastSegment(record.id), word) || record.aliases.some((alias) => containsWord(lastSegment(alias), word));
}

let genericWords: ReadonlySet<string> | undefined;
/** McpSearchGenericWords: the words the actions (ids and aliases) of NATIVE_GENERIC_WORD_TOOLS or more parent tools hold. */
export function nativeGenericWords(): ReadonlySet<string> {
  if (genericWords) return genericWords;
  const tools = new Map<string, Set<string>>();
  for (const record of nativeRecords()) {
    for (const word of [record.id, ...record.aliases].flatMap((name) => searchWords(lastSegment(name)))) {
      const holders = tools.get(word) ?? new Set<string>();
      holders.add(record.parent);
      tools.set(word, holders);
    }
  }
  return genericWords = new Set([...tools].filter(([, holders]) => holders.size >= NATIVE_GENERIC_WORD_TOOLS).map(([word]) => word));
}

/** AliasAsked: the request holds a word that sets the alias apart (not generic, not a function word, not the verb of
 * the record's own action), or the alias has no such word. */
function aliasAsked(words: readonly string[], own: readonly string[], content: readonly string[]): boolean {
  const apart = words.filter((word) => !RETRIEVAL_FUNCTION_WORDS.has(word) && !nativeGenericWords().has(word) && word !== own[0]);
  return apart.length === 0 || apart.some((word) => content.includes(word));
}

/** McpSearchActionWords: the content words the id rule scores, which are those of the record's own action, those its
 * domain or family names as well as one of its names, and those of the one alias that adds the most to them. In a
 * request that opens with an action verb, an alias it does not ask for adds only its own verb, its first word. */
function scoredActionWords(record: NativeRecord, content: readonly string[], leadIsAction: boolean): ReadonlySet<string> {
  const own = searchWords(lastSegment(record.id));
  const aliases = record.aliases.map((alias) => searchWords(lastSegment(alias)));
  const subject = [...searchWords(record.domain), ...searchWords(record.family)];
  const scored = new Set(content.filter((word) => own.includes(word) || (subject.includes(word) && aliases.some((words) => words.includes(word)))));
  let best: readonly string[] = [];
  for (const words of aliases) {
    const asked = !leadIsAction || aliasAsked(words, own, content);
    const added = content.filter((word) => words.includes(word) && !scored.has(word) && (asked || word === words[0]));
    if (added.length > best.length) best = added;
  }
  for (const word of best) scored.add(word);
  return scored;
}

function actionEquals(record: NativeRecord, key: string): boolean {
  return key !== '' && (actionKey(record.id) === key || record.aliases.some((alias) => actionKey(alias) === key));
}

/** ContainsPhrase: the text holds the phrase as whole words ("link pins" is not in 'unlink pins' nor in 'link pinsets'). */
function containsPhrase(text: string, phrase: string): boolean {
  const wordChar = (ch: string): boolean => ch !== '' && 'abcdefghijklmnopqrstuvwxyz0123456789'.includes(ch);
  for (let at = text.indexOf(phrase); at >= 0; at = text.indexOf(phrase, at + 1)) {
    if (!wordChar(text.charAt(at - 1)) && !wordChar(text.charAt(at + phrase.length))) return true;
  }
  return false;
}

export const NATIVE_JOINED_SPAN_WORDS = 4;

/** McpSearchJoinedSpans: each run of 2 to NATIVE_JOINED_SPAN_WORDS adjacent query words written as one word, with the
 * content words it covers ("sound cue" -> soundcue), so an engine name a topic or summary spells whole ('SoundCue',
 * 'PlayerController') is found from its parts, whether they were typed spaced or as CamelCase (split before the query
 * is lower-cased). Family, domain and parent are identifiers the id rules already read whole. */
type JoinedSpan = { readonly word: string; readonly covers: readonly string[] };
function joinedSpans(query: string, content: readonly string[]): readonly JoinedSpan[] {
  // Joined from the words as typed, then folded: "directories to scan" is 'DirectoriesToScan', not directorytoscan.
  const raw = query.match(/[a-z0-9]+/gu) ?? [];
  const spans: JoinedSpan[] = [];
  for (let from = 0; from < raw.length; from += 1) {
    for (let to = from + 2; to <= Math.min(raw.length, from + NATIVE_JOINED_SPAN_WORDS); to += 1) {
      const covers = raw.slice(from, to).map(foldWord).filter((word) => content.includes(word));
      spans.push({ word: foldWord(raw.slice(from, to).join('')), covers });
    }
  }
  return spans;
}

const nameCache = new Map<string, ReadonlySet<string>>();
/** McpSearchNameWords: the folded runs of the text that open with a capital, the way an engine name is spelled
 * ('PlayerController', 'SoundCue', 'Blackboard'); a lower-camel field name ('currentLevel', 'assetPath') is not one. */
function nameWords(text: string): ReadonlySet<string> {
  let names = nameCache.get(text);
  if (names === undefined) {
    names = new Set((text.match(/[A-Za-z0-9]+/gu) ?? []).filter((run) => /^[A-Z]/u.test(run)).map((run) => foldWord(run.toLowerCase())));
    nameCache.set(text, names);
  }
  return names;
}

/** McpSearchFieldHolds: the text holds the word itself, or a joined span that covers it as one word. Summary prose
 * counts a span only where it spells it as a name (namesOnly); a topic is written to be matched, so any word counts. */
function fieldHolds(text: string, word: string, spans: readonly JoinedSpan[], namesOnly: boolean): boolean {
  const whole = namesOnly ? nameWords(text) : new Set(searchWords(text));
  return searchWords(text).includes(word) || spans.some((span) => span.covers.includes(word) && whole.has(span.word));
}

/** McpSearchLeadTied: the record's action, an alias or a topic holds the first content word and another one. */
function leadTied(record: NativeRecord, content: readonly string[]): boolean {
  const holds = (words: readonly string[]): boolean => words.includes(content[0] ?? '') && content.slice(1).some((word) => words.includes(word));
  return content.length < 2 || [record.id, ...record.aliases].some((name) => holds(searchWords(lastSegment(name))))
    || record.topics.some((topic) => holds(searchWords(topic)));
}

function scoreRecord(record: NativeRecord, query: string, all: readonly string[], content: readonly string[], leadIsAction: boolean, spans: readonly JoinedSpan[]): number | null {
  let score = 0;
  let fired = false;
  const fire = (rule: keyof typeof NATIVE_RULE_WEIGHTS): void => { score += NATIVE_RULE_WEIGHTS[rule]; fired = true; };
  if (record.id.toLowerCase() === query || actionEquals(record, all.join('_')) || actionEquals(record, content.join('_'))) fire('id-exact');
  if (all.length >= 2) {
    if (record.topics.some((topic) => containsPhrase(topic.toLowerCase(), query))) {
      fire('topic');
      score += NATIVE_PHRASE_TOPIC_BONUS;
    }
    if (containsPhrase(record.summary.toLowerCase(), query)) fire('summary');
  }
  let matched = 0;
  let named = 0;
  let leadNamed = false;
  const scored = scoredActionWords(record, content, leadIsAction);
  for (const [index, word] of content.entries()) {
    // A word any of the record's names holds is named and matched; the id rule scores it only in scoredActionWords.
    const action = actionHasWord(record, word);
    const hits: [keyof typeof NATIVE_RULE_WEIGHTS, boolean][] = [
      ['id', scored.has(word)],
      ['family', containsWord(record.family, word)],
      ['domain', containsWord(record.domain, word)],
      ['topic', record.topics.some((topic) => fieldHolds(topic, word, spans, false))],
      ['summary', fieldHolds(record.summary, word, spans, true)],
      ['parent', containsWord(record.parent, word)],
    ];
    let any = false;
    for (const [rule, hit] of hits) {
      if (!hit) continue;
      any = true;
      fire(rule);
    }
    if (any || action) matched += 1;
    if (action || hits.some(([rule, hit]) => hit && rule !== 'summary' && rule !== 'parent')) named += 1;
    if (index === 0) leadNamed = action || hits.some(([rule, hit]) => hit && (rule === 'family' || rule === 'domain'));
  }
  score += matched * NATIVE_WORD_COVERAGE_BONUS;
  const first = query.match(/[a-z0-9]+/u)?.[0] ?? '';
  const tieLead = (leadIsAction && !leadNamed) || (RETRIEVAL_DELETE_INTENT_WORDS.has(first) && record.effect !== 'destructive');
  if (content.length >= 2 && named === content.length && (!tieLead || leadTied(record, content))) score += NATIVE_FULL_COVERAGE_BONUS;
  const own = searchWords(lastSegment(record.id));
  const ownCovered = own.length >= 2 && own.every((word) => content.includes(word));
  const run = ` ${content.join(' ')} `;
  const aliasRun = record.aliases.some((alias) => {
    const words = searchWords(lastSegment(alias));
    return words.length >= 2 && run.includes(` ${words.join(' ')} `);
  });
  if (matched === content.length && (ownCovered || aliasRun)) score += NATIVE_ACTION_COVERED_BONUS;
  if (!fired) return null;
  if (record.effect === 'read' && RETRIEVAL_READ_INTENT_WORDS.has(first)) score += NATIVE_READ_INTENT_BONUS;
  else if (record.effect === 'destructive' && RETRIEVAL_DELETE_INTENT_WORDS.has(first)) score += NATIVE_DELETE_INTENT_BONUS;
  return score;
}

let records: readonly NativeRecord[] | undefined;
export function nativeRecords(): readonly NativeRecord[] {
  return records ??= finalRegistryRecords().map((record: CapabilityRecord) => ({
    id: String(record.id),
    aliases: record.aliases.map(String),
    family: record.discovery.family,
    domain: record.discovery.domain,
    topics: record.discovery.topics,
    summary: record.discovery.summary,
    whenToUse: record.discovery.whenToUse,
    parent: record.routing.parentTool,
    effect: record.behavior.effect,
  }));
}

let wholeActions: ReadonlySet<string> | undefined;
/** McpSearchIsWholeAction's set: every word that is the whole action of an id or an alias ("move", "delete"). */
export function nativeWholeActions(): ReadonlySet<string> {
  return wholeActions ??= new Set(nativeRecords().flatMap((record) => [record.id, ...record.aliases])
    .map((name) => searchWords(lastSegment(name))).filter((words) => words.length === 1).map((words) => words[0] ?? ''));
}

/** The native door's typo correction (Private/MCP/Gateway/Search/McpSearchTypos.cpp), copied for the eval. */
export const NATIVE_TYPO_SWAP_LENGTH = 4;
export const NATIVE_TYPO_MIN_LENGTH = 5;
export const NATIVE_TYPO_LONG_LENGTH = 8;

const KEY_ROWS = ['qwertyuiop', 'asdfghjkl', 'zxcvbnm'] as const;
function keyPlace(ch: string): readonly [number, number] | undefined {
  for (const [row, keys] of KEY_ROWS.entries()) {
    const col = keys.indexOf(ch);
    if (col >= 0) return [row, col + 0.5 * row];
  }
  return undefined;
}
function neighbourKeys(a: string, b: string): boolean {
  const p = keyPlace(a);
  const q = keyPlace(b);
  return p !== undefined && q !== undefined && Math.abs(p[0] - q[0]) <= 1 && Math.abs(p[1] - q[1]) <= 1;
}

/** Optimal string alignment distance; a substitution between keys that are not neighbours costs 2. */
export function nativeEditDistance(a: string, b: string, limit: number): number {
  if (Math.abs(a.length - b.length) > limit) return limit + 1;
  const cell = (cells: readonly number[], index: number): number => cells[index] ?? 0;
  let older = new Array<number>(b.length + 1).fill(0);
  let prev = Array.from({ length: b.length + 1 }, (_, j) => j);
  let row = new Array<number>(b.length + 1).fill(0);
  for (let i = 1; i <= a.length; i += 1) {
    row[0] = i;
    let rowMin = i;
    for (let j = 1; j <= b.length; j += 1) {
      const substitute = a.charAt(i - 1) === b.charAt(j - 1) ? 0 : neighbourKeys(a.charAt(i - 1), b.charAt(j - 1)) ? 1 : 2;
      let value = Math.min(cell(prev, j) + 1, cell(row, j - 1) + 1, cell(prev, j - 1) + substitute);
      if (i > 1 && j > 1 && a.charAt(i - 1) === b.charAt(j - 2) && a.charAt(i - 2) === b.charAt(j - 1)) value = Math.min(value, cell(older, j - 2) + 1);
      row[j] = value;
      rowMin = Math.min(rowMin, value);
    }
    if (rowMin > limit) return limit + 1;
    [older, prev, row] = [prev, row, older];
  }
  return Math.min(cell(prev, b.length), limit + 1);
}

function isSwapOf(a: string, b: string): boolean {
  if (a.length !== b.length) return false;
  const [first, second, ...rest] = [...a].flatMap((ch, index) => (ch === b.charAt(index) ? [] : [index]));
  return first !== undefined && second !== undefined && rest.length === 0 &&
    a.charAt(first) === b.charAt(second) && a.charAt(second) === b.charAt(first);
}

let typoWords: { readonly known: ReadonlySet<string>; readonly names: ReadonlyMap<string, number> } | undefined;
function typoVocabulary(): { readonly known: ReadonlySet<string>; readonly names: ReadonlyMap<string, number> } {
  if (typoWords) return typoWords;
  const known = new Set<string>();
  const names = new Map<string, number>();
  for (const record of nativeRecords()) {
    const own = new Set<string>([
      ...searchWords(lastSegment(record.id)), ...record.aliases.flatMap((alias) => searchWords(lastSegment(alias))),
      ...record.topics.flatMap((topic) => searchWords(topic)), ...searchWords(record.family), ...searchWords(record.domain),
      ...searchWords(record.parent),
    ]);
    for (const word of own) {
      names.set(word, (names.get(word) ?? 0) + 1);
      known.add(word);
    }
    for (const word of searchWords(record.summary)) known.add(word);
  }
  return typoWords = { known, names };
}

/** The query with each word no record can match replaced by the nearest catalog name, as the native door does. */
export function nativeCorrectQuery(query: string): { readonly query: string; readonly corrected: readonly { from: string; to: string }[] } {
  const { known, names } = typoVocabulary();
  const corrected: { from: string; to: string }[] = [];
  const out = query.replace(/[a-z0-9]+/gu, (raw) => {
    const folded = searchWords(raw)[0] ?? '';
    if (RETRIEVAL_FUNCTION_WORDS.has(folded) || folded.length < NATIVE_TYPO_SWAP_LENGTH || /[0-9]/u.test(raw) || known.has(folded)) return raw;
    const limit = folded.length >= NATIVE_TYPO_LONG_LENGTH ? 2 : 1;
    let best = '';
    let bestDistance = limit + 1;
    let bestCount = 0;
    for (const [name, count] of names) {
      const distance = nativeEditDistance(folded, name, limit);
      if (distance > limit || (folded.length < NATIVE_TYPO_MIN_LENGTH && !isSwapOf(folded, name))) continue;
      if (distance < bestDistance || (distance === bestDistance && (count > bestCount || (count === bestCount && compareAscii(name, best) < 0)))) {
        best = name;
        bestDistance = distance;
        bestCount = count;
      }
    }
    if (best === '') return raw;
    corrected.push({ from: raw, to: best });
    return best;
  });
  return { query: out, corrected };
}

/** The query as the native door reads it: at most McpSearchMaxQueryChars, CamelCase split, lower-cased, typos corrected. */
export function nativeReadQuery(intent: string): string {
  return nativeCorrectQuery(nativeSplitCamelCase(intent.slice(0, 512).trim()).toLowerCase()).query;
}

/** Every record the match rules (McpSearchScoreRecord) fire on for a query, best first, with its rule score. */
export function nativeRuleScored(intent: string): readonly { readonly id: string; readonly score: number }[] {
  // The native door reads at most McpSearchMaxQueryChars (512) characters of a query, before its typo pass, and
  // splits CamelCase while the query still has its case.
  const query = nativeReadQuery(intent);
  const all = searchWords(query);
  const content = [...new Set(all.filter((word) => !RETRIEVAL_FUNCTION_WORDS.has(word)))];
  const leadIsAction = content.length >= 2 && nativeWholeActions().has(content[0] ?? '');
  const spans = joinedSpans(query, content);
  return nativeRecords()
    .map((record) => ({ id: record.id, score: scoreRecord(record, query, all, content, leadIsAction, spans) }))
    .filter((entry): entry is { id: string; score: number } => entry.score !== null)
    .sort((left, right) => right.score - left.score || compareAscii(left.id, right.id));
}

/** The match rules' ranking alone, before the reranker (native-rerank.ts) reads it. */
export const nativeRuleRanker: GatewayRanker = (intent, limit) =>
  nativeRuleScored(intent).slice(0, limit).map((entry) => entry.id);

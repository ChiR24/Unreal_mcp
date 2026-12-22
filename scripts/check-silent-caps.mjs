// No silent caps: a loop or list cut at a limit must say so. Checked over the plugins' C++ sources:
//
//   node scripts/check-silent-caps.mjs [--list]
//
// A cap site is a break, continue or return taken when a count reaches a limit (`Out.Num() >= MaxRows`, `Rows.Num() ==
// Limit`, `Count >= Cap`), or a list cut to one (`Items.SetNum(MaxItems)`). The limit is any name holding Max, Limit or
// Cap. A site passes when the function it is in reports the cut (it names truncated, a total, an omitted or dropped
// count, an overflow or a cut, as a field or a flag the caller reports), or when the site carries a reason the cut is
// no silent loss, on its line or the line above:
//
//   // mcp-cap: input   the limit refuses the call (an error says so); nothing is dropped
//   // mcp-cap: bound   a bound on the work (search steps, a tokenizer's length), not on what the reply lists
//   // mcp-cap: sample  the reply says it holds a sample, and how many there were
//   // mcp-cap: reported <field>  the cut is counted here and the reply reports it elsewhere, in that field
//
// Any other site fails the check, with its file and line, so a new cap cannot drop rows without the reply telling.
import { readFileSync, readdirSync, statSync } from 'node:fs';
import { join, relative } from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = join(fileURLToPath(import.meta.url), '..', '..');
const PLUGINS = join(ROOT, 'plugins');
const SKIP_DIR = /(^|\/)(Generated|ThirdParty|Intermediate|Binaries)(\/|$)/;
// Tests are left out as isTestSource has it (tests/unit/plugin/plugin-contract-fixtures.ts): Domains/Play/Tests is the
// play-test feature, whose replies are held to this rule like any other.
const isTest = (rel) => rel.endsWith('Tests.cpp') || (/(^|\/)Tests\//.test(rel) && !/(^|\/)Domains\/Play\/Tests\//.test(rel));
const LIMIT = String.raw`(?!FMath::)(?:[A-Za-z_][\w:]*?)?(?:Max|Limit|Cap)\w*(?:\([^()]*\))?`;
const SITES = [
  new RegExp(String.raw`if\s*\(([^;{}]*?(?:\.Num\(\)|\bCount\b|\w+Count\b)\s*(?:>=|==|>)\s*${LIMIT}[^;{}]*?)\)\s*\{?\s*(?:break|continue|return)\b`, 'g'),
  new RegExp(String.raw`\.SetNum\(\s*${LIMIT}`, 'g'),
];
const REPORTS = /truncat|Truncat|omitted|Omitted|dropped|Dropped|Overflow|overflow|\bbCut\b|bCapped|capped|Capped|hasMore|bMore\b|moreThan/;
const REASONS = new Set(['input', 'bound', 'sample', 'reported']);

function* sources(dir) {
  for (const name of readdirSync(dir)) {
    const path = join(dir, name);
    const rel = relative(PLUGINS, path).replaceAll('\\', '/');
    if (statSync(path).isDirectory()) {
      if (!SKIP_DIR.test(rel)) yield* sources(path);
    } else if (name.endsWith('.cpp') && !isTest(rel)) {
      yield path;
    }
  }
}

// The body of each top-level function (depth 0 to 1 braces), as [start, end] offsets, comments and strings ignored.
function functionSpans(text) {
  const spans = [];
  let depth = 0;
  let start = -1;
  for (let i = 0; i < text.length; i++) {
    const c = text[i];
    if (c === '/' && text[i + 1] === '/') { i = text.indexOf('\n', i); if (i < 0) break; continue; }
    if (c === '/' && text[i + 1] === '*') { i = text.indexOf('*/', i + 2) + 1; continue; }
    if (c === '"' || c === '\'') { for (i++; i < text.length && text[i] !== c; i++) if (text[i] === '\\') i++; continue; }
    if (c === '{') {
      // A namespace's braces do not start a function.
      const before = text.slice(Math.max(0, i - 200), i);
      if (/namespace(\s+\w+(::\w+)*)?\s*$/.test(before) || /extern\s+"C"\s*$/.test(before)) continue;
      if (depth === 0) start = i;
      depth++;
    } else if (c === '}' && depth > 0) {
      depth--;
      if (depth === 0) spans.push([start, i]);
    }
  }
  return spans;
}

function reason(lines, line) {
  for (const at of [line, line - 1]) {
    const m = /\/\/\s*mcp-cap:\s*(\w+)/.exec(lines[at - 1] ?? '');
    if (m) return m[1];
  }
  return null;
}

const failures = [];
const passed = [];
for (const file of sources(PLUGINS)) {
  const text = readFileSync(file, 'utf8');
  const lines = text.split('\n');
  const spans = functionSpans(text);
  for (const pattern of SITES) {
    for (const m of text.matchAll(pattern)) {
      const line = text.slice(0, m.index).split('\n').length;
      const rel = relative(ROOT, file).replaceAll('\\', '/');
      const why = reason(lines, line);
      const span = spans.find(([s, e]) => s <= m.index && m.index <= e);
      const body = span ? text.slice(span[0], span[1]) : text;
      const site = `${rel}:${line}  ${m[0].replace(/\s+/g, ' ').slice(0, 110)}`;
      if (why !== null && !REASONS.has(why)) failures.push(`${site}\n    mcp-cap reason '${why}' is not one of ${[...REASONS].join(', ')}`);
      else if (why !== null || REPORTS.test(body)) passed.push(site);
      else failures.push(site);
    }
  }
}

if (process.argv.includes('--list')) for (const site of passed) console.log(`ok    ${site}`);
if (failures.length > 0) {
  console.error(`${failures.length} silent cap(s): each drops items at a limit without the reply saying so. Report the cut (truncated and a total), or mark the site // mcp-cap: input|bound|sample.`);
  for (const site of failures) console.error(`  ${site}`);
  process.exit(1);
}
console.log(`No silent caps (${passed.length} cap sites report their cut or give a reason).`);

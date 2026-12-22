// One name for one thing in every reply. Checked over the generated catalog (npm run generate first):
//
//   node scripts/check-reply-names.mjs [--list]
//
// The table in src/tools/catalog/capabilities/records/reply-names/names.ts retires older reply names: the canonical
// property is declared with "x-aliases" and a declared old name is marked "deprecated". This check holds the catalog to it:
//   - every deprecated property has a sibling that lists it in x-aliases (the gateway fills the canonical name from it);
//   - every x-aliases entry names a different property, and no canonical property is itself deprecated;
//   - a name the table retired (actorLabel, nodeGuid, savedAssetPath, durationPolicy...; generic leaves such as name,
//     label, path and guid excepted) is declared nowhere as a current reply name, so a new record answers the canonical
//     name instead of bringing the old one back.
// --list prints every canonical name with the records and places it covers.
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = join(fileURLToPath(import.meta.url), '..', '..');
const REGISTRY = join(ROOT, 'src/tools/catalog/capabilities/generated/canonical-registry.generated.json');
const GENERIC = new Set(['name', 'label', 'path', 'guid', 'id']);

const { records } = JSON.parse(readFileSync(REGISTRY, 'utf8'));
const isObject = (value) => typeof value === 'object' && value !== null && !Array.isArray(value);

// Every object schema with declared properties, with where it is.
function* holders(schema, at) {
  if (!isObject(schema)) return;
  if (isObject(schema.properties)) {
    yield { properties: schema.properties, at };
    for (const [key, value] of Object.entries(schema.properties)) yield* holders(value, at ? `${at}.${key}` : key);
  }
  if (isObject(schema.items)) yield* holders(schema.items, `${at}[]`);
}

const problems = [];
const retired = new Set();
const covered = new Map();
const all = [];
for (const record of records) {
  for (const holder of holders(record.schemas.output, '')) all.push({ id: record.id, ...holder });
}
for (const { id, properties, at } of all) {
  const place = (name) => `${id} ${at ? `${at}.` : ''}${name}`;
  const filledFrom = new Set();
  for (const [name, schema] of Object.entries(properties)) {
    const aliases = isObject(schema) ? schema['x-aliases'] : undefined;
    if (aliases === undefined) continue;
    if (!Array.isArray(aliases) || aliases.some((alias) => typeof alias !== 'string' || alias === name)) {
      problems.push(`${place(name)}: x-aliases must list other names`);
      continue;
    }
    if (schema.deprecated === true) problems.push(`${place(name)}: a canonical name is itself deprecated`);
    for (const alias of aliases) filledFrom.add(alias);
    const places = covered.get(name) ?? [];
    places.push(`${place(name)} <- ${aliases.join(', ')}`);
    covered.set(name, places);
  }
  for (const [name, schema] of Object.entries(properties)) {
    if (!isObject(schema) || schema.deprecated !== true) continue;
    if (!filledFrom.has(name)) problems.push(`${place(name)}: deprecated, but no sibling lists it in x-aliases`);
    if (!GENERIC.has(name)) retired.add(name);
  }
}
for (const { id, properties, at } of all) {
  for (const [name, schema] of Object.entries(properties)) {
    if (retired.has(name) && isObject(schema) && schema.deprecated !== true) {
      problems.push(`${id} ${at ? `${at}.` : ''}${name}: ${name} is a retired reply name; declare the canonical name it was retired for`);
    }
  }
}

if (process.argv.includes('--list')) {
  for (const [name, places] of [...covered].sort()) console.log(`${name}\n  ${places.join('\n  ')}`);
}
if (problems.length > 0) {
  console.error(`[reply-names] ${problems.length} problem(s):\n  ${problems.join('\n  ')}`);
  process.exitCode = 1;
} else {
  console.log(`[reply-names] ${covered.size} canonical names over ${[...covered.values()].flat().length} places; ${retired.size} retired names declared nowhere else.`);
}

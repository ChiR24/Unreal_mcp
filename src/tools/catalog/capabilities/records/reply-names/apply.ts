// src/tools/catalog/capabilities/records/reply-names/apply.ts
//
// Declares the canonical reply names of names.ts in the records' output schemas: the canonical property with "x-aliases"
// (the gateway's McpProjectCanonicalOutput fills it from the first alias the handler answers) and "deprecated" on an old
// name the schema declares. Attached in parser.ts before hashing, so the hashes cover it.

import type { CapabilityRecordSource } from '../../model.js';
import { REPLY_NAMES } from './names.js';

type Entry = {
  readonly canonical: string;
  readonly description: string;
  readonly alias: string;
  readonly parent: readonly string[];
  readonly keep: boolean;
};

const BY_CAPABILITY = new Map<string, Entry[]>();
for (const name of REPLY_NAMES) {
  for (const [capability, at, keep] of name.members) {
    const parts = at.split('.');
    const alias = parts.pop() as string;
    const entries = BY_CAPABILITY.get(capability) ?? [];
    entries.push({ canonical: name.canonical, description: name.description, alias, parent: parts, keep: keep === 'keep' });
    BY_CAPABILITY.set(capability, entries);
  }
}

const isObject = (value: unknown): value is Record<string, unknown> =>
  typeof value === 'object' && value !== null && !Array.isArray(value);

function fail(capability: string, entry: Entry, why: string): never {
  throw new TypeError(`reply name ${entry.canonical} <- ${[...entry.parent, entry.alias].join('.')} on ${capability}: ${why}`);
}

// The object schema at a member's parent path. A field below the top that the schema leaves open (in details, or inside an
// open list item) is declared there as an open object, or an open list of them, so it can name the canonical property. A
// top-level field is never declared here, which would move it out of details: a record without it (the unfolded form of
// a folded record) is left as it is, and apply.test.ts holds every member to the record the catalog serves.
function container(root: Record<string, unknown>, capability: string, entry: Entry): Record<string, unknown> | undefined {
  let node = root;
  for (const segment of entry.parent) {
    const list = segment.endsWith('[]');
    const key = list ? segment.slice(0, -2) : segment;
    if (!isObject(node.properties)) node.properties = {};
    const properties = node.properties as Record<string, unknown>;
    if (!isObject(properties[key])) {
      if (node === root) return undefined;
      const open = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true };
      properties[key] = list ? { type: 'array', items: open } : open;
    }
    let next = properties[key] as Record<string, unknown>;
    if (list) {
      if (next.type !== 'array') fail(capability, entry, `${key} is not a list`);
      if (!isObject(next.items)) next.items = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true };
      next = next.items as Record<string, unknown>;
    }
    node = next;
  }
  if (!isObject(node.properties)) node.properties = {};
  return node;
}

function declare(output: Record<string, unknown>, capability: string, entry: Entry): void {
  const node = container(output, capability, entry);
  if (!node) return;
  const properties = node.properties as Record<string, unknown>;
  // A property is marked on a copy of its schema: a record may declare several properties with one schema object
  // (structuredClone keeps that sharing), and marking it in place would retire every one of them.
  const old = properties[entry.alias];
  if (isObject(old) && !entry.keep) {
    const said = typeof old.description === 'string' && !old.description.includes(`use ${entry.canonical}`);
    properties[entry.alias] = { ...old, deprecated: true, ...(said ? { description: `${old.description} Deprecated: use ${entry.canonical}.` } : {}) };
  }
  const existing = properties[entry.canonical];
  if (isObject(existing)) {
    if (existing.deprecated === true) fail(capability, entry, `${entry.canonical} is itself deprecated`);
    const aliases = Array.isArray(existing['x-aliases']) ? (existing['x-aliases'] as string[]) : [];
    if (!aliases.includes(entry.alias)) properties[entry.canonical] = { ...existing, 'x-aliases': [...aliases, entry.alias] };
    return;
  }
  // A kept name only fills a declared canonical property (the unfolded form of a record may not declare it).
  if (entry.keep) return;
  const type = isObject(old) && typeof old.type === 'string' ? old.type : 'string';
  properties[entry.canonical] = { type, description: entry.description, 'x-aliases': [entry.alias] };
}

export function withReplyNames(source: CapabilityRecordSource): CapabilityRecordSource {
  const entries = BY_CAPABILITY.get(source.id);
  if (!entries) return source;
  const output = structuredClone(source.schemas.output) as unknown as Record<string, unknown>;
  for (const entry of entries) declare(output, source.id, entry);
  return { ...source, schemas: { ...source.schemas, output: output as unknown as typeof source.schemas.output } };
}

/** The records names.ts lists, for the test that holds every member to a record. */
export const REPLY_NAME_CAPABILITIES: readonly string[] = [...BY_CAPABILITY.keys()];


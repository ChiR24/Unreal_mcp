import { describe, expect, it } from 'vitest';

import { ALL_CAPABILITY_RECORDS } from '../aggregate.js';
import { REPLY_NAME_CAPABILITIES, withReplyNames } from './apply.js';
import { REPLY_NAMES } from './names.js';

type Node = Record<string, unknown>;
const byId = new Map(ALL_CAPABILITY_RECORDS.map((record) => [String(record.id), record]));

// The object schema that holds a member's canonical property.
function holder(output: Node, at: string): Node {
  let node = output;
  for (const segment of at.split('.').slice(0, -1)) {
    const key = segment.replace(/\[\]$/u, '');
    node = (node.properties as Node)[key] as Node;
    if (segment.endsWith('[]')) node = node.items as Node;
  }
  return node.properties as Node;
}

describe('reply names', () => {
  it('names only records that exist', () => {
    for (const id of REPLY_NAME_CAPABILITIES) expect(byId.has(id), id).toBe(true);
  });

  it('declares each canonical name beside its old one, filled from it', () => {
    for (const name of REPLY_NAMES) {
      for (const [capability, at, keep] of name.members) {
        const properties = holder(byId.get(capability)?.schemas.output as unknown as Node, at);
        const alias = at.split('.').pop() as string;
        const canonical = properties[name.canonical] as Node;
        expect(canonical['x-aliases'], `${capability} ${at}`).toContain(alias);
        expect(canonical.deprecated, `${capability} ${name.canonical}`).toBeUndefined();
        const old = properties[alias] as Node | undefined;
        if (old) expect(old.deprecated, `${capability} ${at}`).toBe(keep === 'keep' ? undefined : true);
      }
    }
  });

  it('gives each canonical name one meaning across the table', () => {
    const canonicals = REPLY_NAMES.map((name) => name.canonical);
    expect(new Set(canonicals).size).toBe(canonicals.length);
    const aliases = REPLY_NAMES.flatMap((name) => name.members.map(([capability, at]) => `${capability} ${at}`));
    expect(new Set(aliases).size).toBe(aliases.length);
  });

  it('marks only the old name when properties share one schema object', () => {
    const record = byId.get('manage_gas.get_gas_info');
    if (!record) throw new Error('manage_gas.get_gas_info is gone');
    const shared = { type: 'string', description: 'A string.' };
    const output = { type: 'object', properties: { durationPolicy: shared, gasType: shared } };
    const named = withReplyNames({ ...record, schemas: { ...record.schemas, output } } as unknown as typeof record);
    const properties = (named.schemas.output as unknown as Node).properties as Node;
    expect((properties.durationPolicy as Node).deprecated).toBe(true);
    expect((properties.gasType as Node).deprecated).toBeUndefined();
    expect(shared).toEqual({ type: 'string', description: 'A string.' });
  });

  it('is stable when applied again', () => {
    for (const id of REPLY_NAME_CAPABILITIES) {
      const record = byId.get(id);
      if (record) expect(withReplyNames(record).schemas.output, id).toEqual(record.schemas.output);
    }
  });

  it('leaves records it does not name as they are', () => {
    const record = ALL_CAPABILITY_RECORDS.find((entry) => !REPLY_NAME_CAPABILITIES.includes(String(entry.id)));
    if (!record) throw new Error('every record is named');
    expect(withReplyNames(record)).toBe(record);
  });
});

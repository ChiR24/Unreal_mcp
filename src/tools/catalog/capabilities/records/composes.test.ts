import { describe, expect, it } from 'vitest';

import type { CapabilityRecord } from '../model.js';
import { ALL_CAPABILITY_RECORDS } from './aggregate.js';
import { COMPOSING_IDS, validateComposes } from './composes.js';

const byId = new Map<string, CapabilityRecord>(ALL_CAPABILITY_RECORDS.map((record) => [record.id, record]));
const recordOf = (id: string): CapabilityRecord => {
  const record = byId.get(id);
  if (!record) throw new Error(`no record ${id}`);
  return record;
};

describe('composes links', () => {
  it('puts every declared link on its engine record', () => {
    for (const id of COMPOSING_IDS) expect(byId.get(id)?.discovery.composes?.length ?? 0).toBeGreaterThan(0);
    const carrying = ALL_CAPABILITY_RECORDS.filter((record) => record.discovery.composes !== undefined).map((record) => record.id);
    expect(carrying.sort()).toEqual([...COMPOSING_IDS].sort());
  });

  it('links the layout engines to the steps a caller would take by hand', () => {
    const plannersOf = (id: string) => ALL_CAPABILITY_RECORDS
      .filter((record) => record.discovery.composes?.includes(id)).map((record) => record.id);
    expect(plannersOf('control_actor.set_transform')).toEqual(expect.arrayContaining([
      'control_actor.arrange_by_relations', 'build_environment.compile_interior']));
    expect(plannersOf('control_actor.spawn')).toEqual(expect.arrayContaining([
      'build_environment.compile_interior', 'build_environment.compile_building']));
  });

  it('refuses a link to a read, to itself, to no capability, or from outside a compile family', () => {
    const engine = recordOf('control_actor.arrange_by_relations');
    const withLinks = (record: CapabilityRecord, composes: string[]): CapabilityRecord =>
      ({ ...record, discovery: { ...record.discovery, composes } });
    const others = ALL_CAPABILITY_RECORDS.filter((record) => record.id !== engine.id);
    expect(() => validateComposes([...others, withLinks(engine, ['control_actor.get_transform'])])).toThrow(/is a read/u);
    expect(() => validateComposes([...others, withLinks(engine, [engine.id])])).toThrow(/names itself/u);
    expect(() => validateComposes([...others, withLinks(engine, ['control_actor.no_such'])])).toThrow(/no capability/u);
    expect(() => validateComposes([...others, withLinks(engine, ['control_actor.spawn', 'control_actor.spawn'])])).toThrow(/twice/u);
    const read = recordOf('control_actor.describe_relations');
    const rest = ALL_CAPABILITY_RECORDS.filter((record) => record.id !== read.id);
    expect(() => validateComposes([...rest, withLinks(read, ['control_actor.spawn'])])).toThrow(/not a compile intent family/u);
  });
});

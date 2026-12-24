// Check every published example, not just the first one. Historic captures can outlive a contract change.
import { describe, expect, it } from 'vitest';
import { z } from 'zod';
import { ALL_CAPABILITY_RECORDS } from '../../../src/tools/catalog/capabilities/records/aggregate.js';
import { applyDeclaredDefaults, validateAgainstCapabilitySchema } from '../support/schema-validate.js';

describe('published capability examples', () => {
  it('provides at least one example for every capability', () => {
    expect(ALL_CAPABILITY_RECORDS.filter((r) => !r.examples.length).map((r) => r.id)).toEqual([]);
  });

  it('shows valid calls, including every folded member and its own requirements', () => {
    const errors: string[] = [];
    for (const record of ALL_CAPABILITY_RECORDS) {
      const schema = record.schemas.input;
      const family = record.routing.dispatchBy;
      if (family) expect(Object.keys(family.examples ?? {}).sort(), record.id).toEqual(Object.keys(family.actions).sort());
      const calls = [...record.examples.map((e) => e.input), ...Object.values(family?.examples ?? {})];
      for (const [index, call] of calls.entries()) {
        const label = `${record.id} input ${index}`;
        const { action, ...params } = call;
        const pair = record.legacyIds.find((p) => p.action === action);
        if (action !== undefined && !pair) errors.push(`${label}: unknown action ${String(action)}`);
        for (const [key, pin] of Object.entries(pair?.folded ?? {})) {
          if (Object.hasOwn(params, key) && params[key] !== pin) errors.push(`${label}: ${key} conflicts with ${action}`);
        }
        const input = applyDeclaredDefaults({ ...pair?.folded, ...params }, schema);
        if (Object.hasOwn(schema.properties, 'action')) input.action = record.legacyIds[0].action;
        const violation = validateAgainstCapabilitySchema(input, schema);
        if (violation) errors.push(`${label}${violation.pointer}: ${violation.message}`);
        if (!family) continue;
        const value = String(input[family.param]);
        const needs = family.requires?.[family.actions[value]];
        for (const name of Object.keys(params)) {
          const owners = family.declaredBy?.[name];
          if (owners && !owners.includes(value)) errors.push(`${label}: ${value} does not read ${name}`);
        }
        for (const name of needs?.required ?? []) {
          if (!Object.hasOwn(input, name)) errors.push(`${label}: ${value} requires ${name}`);
        }
        if (needs?.oneOf?.length && !needs.oneOf.some((name) => Object.hasOwn(input, name))) {
          errors.push(`${label}: ${value} requires one of ${needs.oneOf.join(', ')}`);
        }
      }
    }
    expect(errors).toEqual([]);
  });

  it('shows outputs that satisfy the current contract', () => {
    const errors: string[] = [];
    for (const record of ALL_CAPABILITY_RECORDS) {
      // The native-style validator stops at reflection boundaries. Published properties
      // inside them (for example, a component's relativeLocation) still have a JSON type.
      const published = z.fromJSONSchema(record.schemas.output as z.core.JSONSchema.JSONSchema);
      for (const [index, example] of record.examples.entries()) {
        const violation = validateAgainstCapabilitySchema(example.output, record.schemas.output);
        if (violation) errors.push(`${record.id} output ${index}${violation.pointer}: ${violation.message}`);
        const parsed = published.safeParse(example.output);
        if (!parsed.success) errors.push(`${record.id} output ${index}: ${parsed.error.message}`);
      }
    }
    expect(errors).toEqual([]);
  });
});

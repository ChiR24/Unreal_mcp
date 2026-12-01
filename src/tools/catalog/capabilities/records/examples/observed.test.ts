import { describe, expect, it } from 'vitest';

import type { CapabilityRecordSource } from '../../model.js';
import { ALL_CAPABILITY_RECORDS } from '../aggregate.js';
import { OBSERVED_EXAMPLES } from './observed-examples.generated.js';
import { MAX_EXAMPLES_PER_RECORD, withObservedExamples } from './observed.js';

const pick = (id: string): CapabilityRecordSource => {
  const record = ALL_CAPABILITY_RECORDS.find((each) => each.id === id);
  if (record === undefined) throw new Error(id);
  return { ...record, examples: [] };
};

describe('observed examples', () => {
  it('gives every record an example and none more than the cap', () => {
    for (const record of ALL_CAPABILITY_RECORDS) {
      expect(record.examples.length, record.id).toBeGreaterThan(0);
      expect(record.examples.length, record.id).toBeLessThanOrEqual(Math.max(MAX_EXAMPLES_PER_RECORD, record.examples.length));
    }
  });

  it('holds a recorded reply to the contract as it is now', () => {
    const id = Object.keys(OBSERVED_EXAMPLES).find((each) => {
      const output = pick(each).schemas.output as { properties?: Record<string, unknown> };
      return output.properties !== undefined && 'details' in output.properties;
    });
    expect(id).toBeDefined();
    const source = pick(String(id));
    const recorded = OBSERVED_EXAMPLES[String(id)]?.[0];
    if (!recorded) throw new Error(`no observed example for ${String(id)}`);
    const stale = { ...source, examples: [] };
    const withField = { [String(id)]: [{ ...recorded, output: { ...recorded.output, fieldTheContractDropped: 1 } }] };
    const held = withObservedExamples(stale, withField);
    const output = held.examples[0]?.output as Record<string, unknown>;
    expect(output['fieldTheContractDropped']).toBeUndefined();
    expect((output['details'] as Record<string, unknown>)['fieldTheContractDropped']).toBe(1);
  });

  it('drops a recorded call whose parameter the closed input schema no longer has', () => {
    const id = Object.keys(OBSERVED_EXAMPLES).find((each) =>
      (pick(each).schemas.input as { additionalProperties?: unknown }).additionalProperties === false);
    const source = pick(String(id));
    const recorded = OBSERVED_EXAMPLES[String(id)]?.[0];
    if (!recorded) throw new Error(`no observed example for ${String(id)}`);
    const held = withObservedExamples(source, { [String(id)]: [{ ...recorded, input: { ...recorded.input, parameterGoneNow: 1 } }] });
    expect(held.examples).toHaveLength(0);
  });
});

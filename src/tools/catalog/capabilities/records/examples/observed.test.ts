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
      expect(record.examples.length, record.id).toBeLessThanOrEqual(MAX_EXAMPLES_PER_RECORD);
    }
  });

  it('keeps complete examples instead of publishing clipped vectors or misrouted batches', () => {
    const transform = pick('control_actor.get_transform');
    const clipped = OBSERVED_EXAMPLES[transform.id].filter(({ output }) => Array.isArray(output.location) && output.location.length < 3);
    expect(clipped.length).toBeGreaterThan(0);
    expect(withObservedExamples(transform, { [transform.id]: clipped }).examples).toHaveLength(0);
    const spawn = withObservedExamples(pick('control_actor.spawn')).examples;
    expect(spawn.some(({ input }) => input.action === 'spawn_batch')).toBe(true);
    expect(spawn.some(({ input }) => input.action === 'spawn' && input.actors && !input.spawnKind)).toBe(false);
  });

  it('rejects clipped result lists without confusing the page size with the total', () => {
    const assets = withObservedExamples(pick('asset.list')).examples;
    expect(assets.some(({ output }) => output.count === 1 && Number(output.totalCount) > 1)).toBe(true);
    for (const { output } of assets) {
      if (Array.isArray(output.assets)) expect(output.assets).toHaveLength(Number(output.count));
    }
    const graph = pick('blueprint.inspect_graph');
    const clipped = OBSERVED_EXAMPLES[graph.id].filter(({ input }) => input.action === 'get_graph_details');
    expect(clipped.length).toBeGreaterThan(0);
    expect(withObservedExamples(graph, { [graph.id]: clipped }).examples).toHaveLength(0);
    const inspection = pick('inspect.query_object');
    const oldBounds = OBSERVED_EXAMPLES[inspection.id].filter(({ input }) => input.action === 'get_bounding_box');
    expect(oldBounds.length).toBeGreaterThan(0);
    expect(withObservedExamples(inspection, { [inspection.id]: oldBounds }).examples).toHaveLength(0);
  });

  it('shows what a contract declares at the top of a reply, where execute puts it', () => {
    for (const record of ALL_CAPABILITY_RECORDS) {
      const declared = record.schemas.output.properties;
      for (const { output } of record.examples) {
        expect(Object.keys(output.details ?? {}).filter((key) => Object.hasOwn(declared, key)), record.id).toEqual([]);
      }
    }
    expect(withObservedExamples(pick('control_actor.delete')).examples.some(({ output }) => output.deletedCount === 1)).toBe(true);
  });

  it('shows canonical names alongside aliases in examples and member schemas', () => {
    const find = ALL_CAPABILITY_RECORDS.find((r) => r.id === 'control_actor.find');
    expect(find?.examples[0].output.actors).toContainEqual(expect.objectContaining({ label: 'Light1', actorName: 'Light1' }));
    const graph = ALL_CAPABILITY_RECORDS.find((r) => r.id === 'blueprint.edit_graph');
    const reroute = graph?.examples.find((e) => e.input.action === 'create_reroute_node');
    expect(reroute?.output.nodeGuid).toBeDefined();
    expect(reroute?.output.nodeId).toBe(reroute?.output.nodeGuid);
    expect(graph?.routing.dispatchBy?.outputsBy?.nodeId).toEqual(expect.arrayContaining(['add_node', 'create_reroute_node']));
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

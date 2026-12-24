/**
 * tests/unit/capability-records/held-callers.test.ts
 *
 * A caller held to content paths is kept to them by the gate's path checks, which see only what a call names. A
 * capability that changes something and names no content path says instead, as policy.heldCallers, what such a caller
 * may do with it (records/held-callers.ts). This holds the shipped catalogue to that table: every such record has a
 * stance, every entry names a shipped record, and the folded actions and parameters a confined record still refuses
 * are ones it has.
 */
import { describe, expect, it } from 'vitest';
import { CANONICAL_CAPABILITY_RECORDS } from '../../../src/tools/catalog/capabilities/generated/canonical-registry.generated.js';
import {
  HELD_CALLER_IDS,
  isContentPathKey,
  needsHeldStance,
} from '../../../src/tools/catalog/capabilities/records/held-callers.js';

const byId = new Map<string, (typeof CANONICAL_CAPABILITY_RECORDS)[number]>(CANONICAL_CAPABILITY_RECORDS.map((record) => [record.id, record]));

describe('held callers: what a caller held to paths may do with a capability that names no content path', () => {
  it('every record that changes something and names no content path says which it is', () => {
    const missing = CANONICAL_CAPABILITY_RECORDS.filter((record) => needsHeldStance(record) && record.policy.heldCallers === undefined)
      .map((record) => record.id);
    expect(missing, 'add each to REFUSED, NARROWED or CONFINED in records/held-callers.ts').toEqual([]);
  });

  it('a folded family one of whose variants names no content path says which it is', () => {
    // queue_render reads jobId, never the sequencePath create_render_job declares: the gate judges the variant that runs.
    const mrq = byId.get('sequence.mrq.create_render_job');
    expect(mrq && needsHeldStance(mrq)).toBe(true);
    expect(mrq?.policy.heldCallers).toBe('confined');
    // The net driver's rates go to the engine ini, whatever blueprintPath the family's other variants read.
    const replication = byId.get('manage_networking.configure_replication');
    expect(replication?.policy.heldRefusedActions).toContain('configure_net_driver');
    // A fold every variant of which names a content path needs none.
    const folds = CANONICAL_CAPABILITY_RECORDS.filter((record) => record.routing.dispatchBy?.declaredBy !== undefined);
    expect(folds.some((record) => record.policy.requiredScope === 'write' && !needsHeldStance(record))).toBe(true);
  });

  it('every entry of the table names a shipped record', () => {
    expect(HELD_CALLER_IDS.filter((id) => !byId.has(id))).toEqual([]);
    for (const id of HELD_CALLER_IDS) {
      expect(byId.get(id)?.policy.heldCallers, id).toMatch(/^(?:confined|refused)$/u);
    }
  });

  it('a record whose content path is not what it writes says so: the path checks alone would let it through', () => {
    expect(byId.get('manage_networking.configure_iris')?.policy.heldCallers).toBe('refused');
    expect(byId.get('manage_networking.configure_game_mode')?.policy.heldRefusedParams).toEqual(['makeDefault']);
    expect(byId.get('manage_networking.configure_replication')?.policy.heldRefusedActions).toEqual(['configure_net_driver']);
  });

  it('a confined record refuses only folded actions it dispatches and parameters it declares', () => {
    for (const record of CANONICAL_CAPABILITY_RECORDS) {
      const actions = new Set<string>(record.legacyIds.map((legacy) => legacy.action));
      for (const action of record.policy.heldRefusedActions ?? []) {
        expect(actions.has(action), `${record.id} refuses ${action}, which it does not dispatch`).toBe(true);
      }
      const properties = Object.keys(record.schemas.input.properties ?? {});
      for (const param of record.policy.heldRefusedParams ?? []) {
        expect(properties, `${record.id} refuses ${param}, which it does not declare`).toContain(param);
      }
      if (record.policy.heldRefusedActions || record.policy.heldRefusedParams) {
        expect(record.policy.heldCallers, `${record.id} narrows a stance it must declare confined`).toBe('confined');
      }
    }
  });

  it('a key is read as a content path as the gate reads it', () => {
    for (const key of ['path', 'assetPath', 'newStructPath', 'behaviorTreePath', 'sourcePaths', 'targetFolder']) {
      expect(isContentPathKey(key), key).toBe(true);
    }
    // A reflection member, a class, an actor, or a file on disk, also under a longer name (the gate matches the end).
    for (const key of ['propertyPath', 'classPath', 'actorPath', 'filePath', 'sourceFilePath', 'outputLogPath', 'name']) {
      expect(isContentPathKey(key), key).toBe(false);
    }
  });
});

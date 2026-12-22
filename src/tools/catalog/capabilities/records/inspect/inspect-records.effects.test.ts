/**
 * Effect-distribution tests for the inspect capability record catalog.
 *
 * Proves: delete_object is the only destructive action and is not safe to
 * retry, and the exact write-action set.
 */
import { describe, expect, it } from 'vitest';
import { findByAction, INSPECT_UNFOLDED_RECORDS as INSPECT_RECORDS } from './inspect-records.shared.js';

describe('inspect effects: read/write/destructive distribution', () => {
	it('delete_object is the only destructive action and is not safe to retry', () => {
		const destructive = INSPECT_RECORDS.filter(
			(r) => r.behavior.effect === 'destructive',
		);
		expect(destructive.map((r) => r.legacyIds[0].action)).toEqual([
			'delete_object',
		]);
		const del = findByAction('delete_object');
		expect(del.behavior.safeToRetry).toBe(false);
		expect(del.policy.consent).toBe('explicit');
	});

	it('write actions are exactly set_property, set_component_property, add_tag, create_snapshot, restore_snapshot, capture_look, delete_look, compile_store_shots', () => {
		const writeActions = INSPECT_RECORDS.filter(
			(r) => r.behavior.effect === 'write',
		)
			.map((r) => r.legacyIds[0].action)
			.sort();
		expect(writeActions).toEqual([
			'add_tag',
			'capture_look',
			'compile_store_shots',
			'create_snapshot',
			'delete_look',
			'restore_snapshot',
			'set_component_property',
			'set_property',
		]);
	});
});

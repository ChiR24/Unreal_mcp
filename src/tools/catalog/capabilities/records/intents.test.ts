import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';

import { INTENT_FAMILIES } from '../constants.js';
import { ALL_CAPABILITY_RECORDS } from './aggregate.js';
import { INTENT_OVERRIDE_IDS, deriveIntent } from './intents.js';

const NATIVE_FAMILIES = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'MCP', 'Gateway', 'Search', 'McpSearchIntentFamilies.cpp');
const NATIVE_DEFINITION = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'MCP', 'Gateway', 'McpNativeGatewayDefinition.cpp');

describe('intent families', () => {
  it('lists the same 12 families, in the same order, as the plugin', () => {
    const native = [...readFileSync(NATIVE_FAMILIES, 'utf8').matchAll(/\{TEXT\("([a-z]+\.[a-z]+)"\), TEXT\(/gu)].map((match) => match[1]);
    expect(native).toEqual([...INTENT_FAMILIES]);
    expect(INTENT_FAMILIES).toHaveLength(12);
  });

  it('declares the 12 as the gateway tool intent enum', () => {
    const source = readFileSync(NATIVE_DEFINITION, 'utf8');
    const start = source.indexOf('StringEnum(TEXT("intent")');
    const enumText = source.slice(start, source.indexOf('}', start));
    expect([...enumText.matchAll(/TEXT\("([a-z]+\.[a-z]+)"\)/gu)].map((match) => match[1])).toEqual([...INTENT_FAMILIES]);
  });

  it('tags every record with one family and leaves no family empty', () => {
    const used = new Set<string>();
    for (const record of ALL_CAPABILITY_RECORDS) {
      expect(INTENT_FAMILIES, record.id).toContain(record.discovery.intent);
      used.add(String(record.discovery.intent));
    }
    expect([...used].sort()).toEqual([...INTENT_FAMILIES].sort());
  });

  it('names only records that exist, and only where the rules would place them otherwise', () => {
    const byId = new Map(ALL_CAPABILITY_RECORDS.map((record) => [String(record.id), record]));
    for (const id of INTENT_OVERRIDE_IDS) expect(byId.has(id), id).toBe(true);
  });

  it('places every read that audits, verifies or proves under verify.prove', () => {
    for (const record of ALL_CAPABILITY_RECORDS) {
      const action = String(record.id).slice(String(record.id).lastIndexOf('.') + 1);
      if (record.behavior.effect === 'read' && /^(?:audit|verify|prove|validate|lint|check|test)_/u.test(action)) {
        expect(record.discovery.intent, record.id).toBe('verify.prove');
      }
    }
  });

  it('keeps a check that changes only the running game under verify.prove', () => {
    const playOnly = ALL_CAPABILITY_RECORDS.filter((record) => record.availability.editorStates.length > 0
      && record.availability.editorStates.every((state) => state === 'pie')
      && /(?:\.(?:audit|verify|prove|validate|lint|check|test)_|_playtest$)/u.test(String(record.id)));
    expect(playOnly.map((record) => String(record.id))).toEqual(expect.arrayContaining([
      'manage_ai.run_bot_playtest', 'manage_character.verify_gameplay_camera', 'manage_sequence.verify_photo_mode',
      'manage_networking.test_rollback', 'manage_networking.test_corrections', 'animation_physics.test_collapse',
    ]));
    for (const record of playOnly) expect(record.discovery.intent, record.id).toBe('verify.prove');
  });

  it('derives the same family a record carries', () => {
    for (const record of ALL_CAPABILITY_RECORDS) {
      const { intent: _intent, ...discovery } = record.discovery;
      expect(deriveIntent({ ...record, discovery }), record.id).toBe(record.discovery.intent);
    }
  });
});

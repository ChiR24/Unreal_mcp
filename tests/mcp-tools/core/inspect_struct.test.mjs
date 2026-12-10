#!/usr/bin/env node

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TEST_FOLDER = '/Game/MCPTest/CoreAssets';
const WEAPON = `E_MCP_InspectWeapon_${ts}`;

// These scenarios require a live Unreal Editor with the bridge plugin loaded.
// inspect_struct is read-only reflection: it never saves or mutates the target.
const testCases = [
  // === STRUCT INSPECTION (read-only reflection, issue #struct-ecosystem) ===
  { scenario: 'STRUCT: inspect_struct on a known engine struct', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: '/Script/CoreUObject.Vector' }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.structName', equals: 'Vector', label: 'engine struct name reported' }, { path: 'structuredContent.result.result.members', minLength: 1, label: 'at least one member enumerated' }] },
  { scenario: 'ENUM: inspect_struct lists the values of an engine enum by its bare name', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: 'EMovementMode' }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.enumName', equals: 'EMovementMode', label: 'the enum found by name' }, { path: 'structuredContent.result.result.valueCount', gte: 5, label: 'its values listed' }] },
  { scenario: 'ENUM: inspect_struct finds an engine enum by its name without the E', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: 'MovementMode' }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.enumName', equals: 'EMovementMode', label: 'the engine enum found' }] },
  { scenario: 'ENUM: inspect_struct finds an engine enum by its /Script path', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: '/Script/Engine.EMovementMode' }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.enumPath', equals: '/Script/Engine.EMovementMode', label: 'the engine enum found' }] },
  // A project's own enum, made as a designer makes one, read by each path a caller holds for it.
  { scenario: 'ENUM SETUP: a Blueprint weapon-type enum', toolName: 'manage_asset', arguments: { action: 'create_enum', name: WEAPON, path: TEST_FOLDER, values: ['Melee', 'Ranged', 'Thrown'] }, expected: 'success' },
  { scenario: 'ENUM: inspect_struct reads a Blueprint enum by its package path', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: `${TEST_FOLDER}/${WEAPON}` }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.enumPath', equals: `${TEST_FOLDER}/${WEAPON}.${WEAPON}`, label: 'the Blueprint enum found' }, { path: 'structuredContent.result.result.valueCount', equals: 3, label: 'its three values' }, { path: 'structuredContent.result.result.values', includesObject: { displayName: 'Ranged' }, label: 'by the names the editor shows' }] },
  { scenario: 'ENUM: inspect_struct reads a Blueprint enum by its object path', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: `${TEST_FOLDER}/${WEAPON}.${WEAPON}` }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.valueCount', equals: 3, label: 'its three values' }] },
  { scenario: 'ENUM: inspect_struct reads a Blueprint enum by its name', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: WEAPON }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.enumName', equals: WEAPON, label: 'the Blueprint enum found' }] },
  { scenario: 'ENUM CLEANUP: delete the weapon-type enum', toolName: 'manage_asset', arguments: { action: 'delete_enum', enumPath: `${TEST_FOLDER}/${WEAPON}` }, expected: 'success' },
  { scenario: 'STRUCT: inspect_struct on a known gameplay struct', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: '/Script/CoreUObject.Transform' }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.structName', equals: 'Transform', label: 'gameplay struct name reported' }] },
  { scenario: 'STRUCT ERROR: a /Script path in the wrong module names where the struct is', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: '/Script/Engine.Vector' }, expected: 'error', assertions: [{ path: 'structuredContent.message', includes: '/Script/CoreUObject.Vector', label: 'the right path named' }] },
  { scenario: 'STRUCT ERROR: inspect_struct missing structPath', toolName: 'inspect', arguments: { action: 'inspect_struct' }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', includes: 'MISSING_REQUIRED_PARAMETER', label: 'missing structPath reported' }] },
  { scenario: 'STRUCT ERROR: inspect_struct unresolved struct path', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: '/Script/Engine.MCP_NonExistent_Struct_XYZ_' + ts }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', includes: 'ASSET_NOT_FOUND', label: 'unresolved struct reported' }] },
];

runToolTests('inspect', testCases);

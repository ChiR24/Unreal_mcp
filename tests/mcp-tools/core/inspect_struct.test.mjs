#!/usr/bin/env node

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();

// These scenarios require a live Unreal Editor with the bridge plugin loaded.
// inspect_struct is read-only reflection: it never saves or mutates the target.
const testCases = [
  // === STRUCT INSPECTION (read-only reflection, issue #struct-ecosystem) ===
  { scenario: 'STRUCT: inspect_struct on a known engine struct', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: '/Script/CoreUObject.Vector' }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.structName', equals: 'Vector', label: 'engine struct name reported' }, { path: 'structuredContent.result.result.members', minLength: 1, label: 'at least one member enumerated' }] },
  { scenario: 'ENUM: inspect_struct lists the values of an engine enum by its bare name', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: 'EMovementMode' }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.enumName', equals: 'EMovementMode', label: 'the enum found by name' }, { path: 'structuredContent.result.result.valueCount', gte: 5, label: 'its values listed' }] },
  { scenario: 'STRUCT: inspect_struct on a known gameplay struct', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: '/Script/CoreUObject.Transform' }, expected: 'success', assertions: [{ path: 'structuredContent.result.result.structName', equals: 'Transform', label: 'gameplay struct name reported' }] },
  { scenario: 'STRUCT ERROR: a /Script path in the wrong module names where the struct is', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: '/Script/Engine.Vector' }, expected: 'error', assertions: [{ path: 'structuredContent.message', includes: '/Script/CoreUObject.Vector', label: 'the right path named' }] },
  { scenario: 'STRUCT ERROR: inspect_struct missing structPath', toolName: 'inspect', arguments: { action: 'inspect_struct' }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', includes: 'MISSING_REQUIRED_PARAMETER', label: 'missing structPath reported' }] },
  { scenario: 'STRUCT ERROR: inspect_struct unresolved struct path', toolName: 'inspect', arguments: { action: 'inspect_struct', structPath: '/Script/Engine.MCP_NonExistent_Struct_XYZ_' + ts }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', includes: 'ASSET_NOT_FOUND', label: 'unresolved struct reported' }] },
];

runToolTests('inspect', testCases);

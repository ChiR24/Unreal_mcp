#!/usr/bin/env node
// manage_blueprint compile_digital_twin and audit_digital_twin: a lamp, a machine and a speaker are driven by MQTT
// topics (a temperature as a JSON field onto the lamp's intensity and colour, a running flag onto its visibility, a
// level onto the speaker's volume property, a load onto the machine's LOD as an integer); the twin is written, placed
// with its targets set, the static machine made movable, and the audit drives sample payloads through the compiled
// handlers and puts every target back. Two bindings that set one member from overlapping filters fail the audit, and
// bad requests are refused. Needs the engine's MQTT plugin enabled for the project.
// (tests/mcp-tools/gameplay/compile-digital-twin.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Twin_${ts}`;
const BP = `${DIR}/BP_PlantTwin`;
const CLASH = `${DIR}/BP_ClashTwin`;
const PLAIN = `${DIR}/BP_Plain`;
const TAG = `mcp.test.twin.${ts}`;
const LAMP = `TwinLamp_${ts}`, SPEAKER = `TwinSpeaker_${ts}`, MACHINE = `TwinMachine_${ts}`;
const TWIN = `PlantTwin_${ts}`;
const bindings = [
  { topic: 'plant/line1/+/temperature', field: 'temp', target: LAMP, function: 'SetIntensity', map: { inMin: 20, inMax: 90, outMin: 0, outMax: 5000 } },
  { topic: 'plant/line1/motor3/temperature', field: 'temp', target: LAMP, function: 'SetLightColor', map: { inMin: 20, inMax: 90, outMin: 0, outMax: 1 }, colors: { low: { r: 0, g: 0.2, b: 1, a: 1 }, high: { r: 1, g: 0, b: 0, a: 1 } } },
  { topic: 'plant/line1/motor3/running', target: LAMP, function: 'SetVisibility', readProperty: 'bVisible', threshold: 0.5 },
  { topic: 'plant/hall/sound/#', field: 'level', target: SPEAKER, component: 'AudioComponent', property: 'VolumeMultiplier', map: { inMin: 0, inMax: 100, outMin: 0, outMax: 1 } },
  { topic: 'plant/line1/motor3/load', target: MACHINE, function: 'SetForcedLodModel', map: { inMin: 0, inMax: 100, outMin: 0, outMax: 3 } },
];

const testCases = [
  { scenario: 'Setup: the twin Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BP, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a second one', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: CLASH, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: one that is no twin', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a lamp', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PointLight', actorName: LAMP, location: { x: 0, y: 9000, z: 300 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: a speaker', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.AmbientSound', actorName: SPEAKER, location: { x: 200, y: 9000, z: 100 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: a machine', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: MACHINE, location: { x: 400, y: 9000, z: 50 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: the machine Static, as a placed prop is', toolName: 'control_actor', arguments: { action: 'set_component_properties', actorName: MACHINE, componentName: 'StaticMeshComponent0', properties: { Mobility: 'Static' } }, expected: 'success' },
  { scenario: 'COMPILE: the twin written, placed and proved', toolName: 'manage_blueprint', arguments: { action: 'compile_digital_twin', blueprintPath: BP, bindings, host: 'broker.plant.local', port: 1884, username: 'twin', actorName: TWIN, location: { x: 0, y: 9000, z: 0 } }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.compiled', equals: true, label: 'compiled' },
    { path: 'structuredContent.result.twin', equals: TWIN, label: 'placed' },
    { path: 'structuredContent.result.proof.samples', gte: 15, label: 'every binding driven' },
    { path: 'structuredContent.result.proof.rules.applies.failed', equals: 0, label: 'each payload set what it should' },
    { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'every target put back' },
    { path: 'structuredContent.result.proof.rules.subscribes.failed', equals: 0, label: 'every filter subscribed' },
    { path: 'structuredContent.result.madeMovable', length: 1, label: 'the static machine made movable' },
  ] },
  { scenario: 'COMPILE: again, the same twin rewritten', toolName: 'manage_blueprint', arguments: { action: 'compile_digital_twin', blueprintPath: BP, bindings, actorName: TWIN }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved again' },
    { path: 'structuredContent.result.madeMovable', length: 0, label: 'nothing left static' },
  ] },
  { scenario: 'AUDIT: the placed twin passes', toolName: 'manage_blueprint', arguments: { action: 'audit_digital_twin', blueprintPath: BP, actorName: TWIN }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.bindings', equals: 5, label: 'five bindings' },
  ] },
  { scenario: 'COMPILE: two bindings set one member from overlapping filters', toolName: 'manage_blueprint', arguments: { action: 'compile_digital_twin', blueprintPath: CLASH, bindings: [{ topic: 'plant/+/temp', target: LAMP, function: 'SetIntensity' }, { topic: 'plant/line1/+', target: LAMP, function: 'SetIntensity' }], location: { x: 0, y: 9200, z: 0 } }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.proof.rules.conflicts.failed', equals: 1, label: 'the clash found' },
  ] },
  { scenario: 'ERROR: a filter with # inside', toolName: 'manage_blueprint', arguments: { action: 'compile_digital_twin', blueprintPath: CLASH, bindings: [{ topic: 'plant/#/temp', target: LAMP, function: 'SetIntensity' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no such actor', toolName: 'manage_blueprint', arguments: { action: 'compile_digital_twin', blueprintPath: CLASH, bindings: [{ topic: 'a/b', target: `Nothing_${ts}`, function: 'SetIntensity' }] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a member taking no value it can map', toolName: 'manage_blueprint', arguments: { action: 'compile_digital_twin', blueprintPath: CLASH, bindings: [{ topic: 'a/b', target: LAMP, function: 'K2_SetActorLocation' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a twin needs bindings', toolName: 'manage_blueprint', arguments: { action: 'compile_digital_twin', blueprintPath: CLASH, bindings: [] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a Blueprint that is no twin', toolName: 'manage_blueprint', arguments: { action: 'audit_digital_twin', blueprintPath: PLAIN }, expected: 'error|NOT_A_TWIN' },
  { scenario: 'Cleanup: the twins', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [TWIN, 'BP_ClashTwin'] }, expected: 'success' },
  { scenario: 'Cleanup: the targets', toolName: 'control_actor', arguments: { action: 'delete', deleteScope: 'by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-digital-twin', testCases, {});

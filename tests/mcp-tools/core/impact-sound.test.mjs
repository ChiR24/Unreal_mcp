#!/usr/bin/env node
// manage_audio compile_impact_sound and audit_impact_sound: a 2 m x 20 cm x 2 cm wooden plank in the level, struck
// off-centre. Its modes are solved on its voxels and written as a MetaSound bank, which the engine plays offline and
// which must ring every mode at its pitch, decay and level; the audit then passes for the plank as wood, fails for the
// same plank as plywood (other modes) and for a strike elsewhere (other levels), and an engine cube of steel struck
// at its centre gives its first bending mode as beam theory does (struck where a mesh asset's strikeAt would name it);
// a compile for another source is refused the plank's sound.
// (tests/mcp-tools/core/impact-sound.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPImpactTag_${ts}`;
const PLANK = `MCP_ImpactPlank_${ts}`;
const FOLDER = `/Game/MCPTest_Impact_${ts}`;
const SOUND = `${FOLDER}/MS_Plank`;
const STRUCK = { actorName: PLANK, material: 'wood', strikeAt: { x: 40, y: 20, z: 3001 }, modes: 24 };

const testCases = [
  { scenario: 'Setup: a wooden plank', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: PLANK, location: [0, 0, 3000], rotation: [0, 30, 0], scale: [2, 0.2, 0.02], tags: [TAG] }, expected: 'success' },
  { scenario: 'WRITE: the plank struck, as a MetaSound the engine plays', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', ...STRUCK, assetPath: SOUND }, expected: 'success', assertions: [
    { path: 'structuredContent.result.body.massKg', gte: 5.5, label: 'the plank weighs what 8 litres of wood weigh' },
    { path: 'structuredContent.result.body.massKg', lte: 5.7, label: 'and no more' },
    { path: 'structuredContent.result.modes', minLength: 10, label: 'many modes ring' },
    { path: 'structuredContent.result.modes.0.heard.hz', gte: 50, label: 'the lowest heard is its first audible bending mode' },
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'pitch, decay, level and fit as solved' },
  ] },
  { scenario: 'READ: the audit passes for the plank as wood', toolName: 'manage_audio', arguments: { action: 'audit_impact_sound', ...STRUCK, assetPath: SOUND }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'every rule holds' },
  ] },
  { scenario: 'READ: the audit passes with wood given as its own material, a hard strike straight down', toolName: 'manage_audio', arguments: { action: 'audit_impact_sound', actorName: PLANK, strikeAt: STRUCK.strikeAt, modes: STRUCK.modes, customMaterial: { name: 'wood', youngPa: 10e9, poisson: 0.3, densityKgM3: 700, lossFactor: 0.01 }, strikeDirection: { x: 0, y: 0, z: -1 }, contactMs: 0.5, assetPath: SOUND }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'the same solid, the same strike' },
  ] },
  { scenario: 'READ: the audit fails for the plank as plywood', toolName: 'manage_audio', arguments: { action: 'audit_impact_sound', ...STRUCK, material: 'plywood', assetPath: SOUND }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'fail', label: 'other modes' },
  ] },
  { scenario: 'READ: the audit fails for a strike near the end', toolName: 'manage_audio', arguments: { action: 'audit_impact_sound', ...STRUCK, strikeAt: { x: -86, y: -50, z: 3001 }, assetPath: SOUND }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'fail', label: 'other levels' },
  ] },
  { scenario: 'WRITE: a 1 m steel bar 2.5 cm square struck at its middle', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', meshPath: '/Engine/BasicShapes/Cube', scale: { x: 1, y: 0.025, z: 0.025 }, material: 'steel', modes: 12, voxels: 2000, assetPath: `${FOLDER}/MS_Bar` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.modes.0.hz', gte: 128.8, label: 'first bending mode near Euler-Bernoulli\'s 130.1 Hz (shear lowers it a little)' },
    { path: 'structuredContent.result.modes.0.hz', lte: 130.5, label: 'and not above it' },
    { path: 'structuredContent.result.body.struckAt.z', gte: 40, label: 'struck at its top, given in the cube\'s own space (50 cm), not the bar\'s scaled 1.25 cm' },
    { path: 'structuredContent.result.body.struckAt.z', lte: 60, label: 'and no higher' },
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'played as solved' },
  ] },
  { scenario: 'ERROR: a compile refuses the sound it made for another source (the plank) at the same path', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', meshPath: '/Engine/BasicShapes/Cube', scale: { x: 1, y: 0.025, z: 0.025 }, material: 'steel', modes: 4, voxels: 200, assetPath: SOUND }, expected: 'error|ASSET_EXISTS' },
  { scenario: 'WRITE: the same bar with its modes shortened to 1 s', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', meshPath: '/Engine/BasicShapes/Cube', scale: { x: 1, y: 0.025, z: 0.025 }, material: 'steel', modes: 12, voxels: 2000, maxSeconds: 1, assetPath: `${FOLDER}/MS_BarShort` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.body.decayCapped', equals: true, label: 'steel rings longer than 1 s, so its decays are shortened' },
    { path: 'structuredContent.result.body.seconds', lte: 1.01, label: 'the sound lasts the contact and 1 s' },
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'played as shortened' },
  ] },
  { scenario: 'READ: the shortened bar audits as shortened', toolName: 'manage_audio', arguments: { action: 'audit_impact_sound', meshPath: '/Engine/BasicShapes/Cube.Cube', scale: { x: 1, y: 0.025, z: 0.025 }, material: 'steel', modes: 12, voxels: 2000, maxSeconds: 1, assetPath: `${FOLDER}/MS_BarShort.MS_BarShort` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'the object path compile returns is audited' },
  ] },
  { scenario: 'READ: and fails against the 4 s decays it was not made with', toolName: 'manage_audio', arguments: { action: 'audit_impact_sound', meshPath: '/Engine/BasicShapes/Cube.Cube', scale: { x: 1, y: 0.025, z: 0.025 }, material: 'steel', modes: 12, voxels: 2000, maxSeconds: 4, assetPath: `${FOLDER}/MS_BarShort` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'fail', label: 'other decays' },
  ] },
  { scenario: 'ERROR: maxSeconds past 20 s (the schema refuses it)', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', meshPath: '/Engine/BasicShapes/Cube', material: 'steel', maxSeconds: 25 }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: a fractional mode count (the schema refuses it)', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', meshPath: '/Engine/BasicShapes/Cube', material: 'steel', modes: 2.5 }, expected: 'error|INVALID_PARAMETER_TYPE' },
  { scenario: 'ERROR: a scale with no volume', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', meshPath: '/Engine/BasicShapes/Cube', material: 'steel', scale: { x: 1, y: 0, z: 1 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: nothing to strike', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', material: 'steel' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no such material', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', actorName: PLANK, material: 'unobtainium' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Setup: a MetaSound made by hand', toolName: 'manage_audio', arguments: { action: 'create_metasound', assetPath: `${FOLDER}/MS_Hand`, save: true }, expected: 'success' },
  { scenario: 'ERROR: a compile refuses a MetaSound it did not make', toolName: 'manage_audio', arguments: { action: 'compile_impact_sound', ...STRUCK, assetPath: `${FOLDER}/MS_Hand` }, expected: 'error|ASSET_EXISTS' },
  { scenario: 'ERROR: no such MetaSound to audit', toolName: 'manage_audio', arguments: { action: 'audit_impact_sound', ...STRUCK, assetPath: `${FOLDER}/MS_Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'Cleanup: the MetaSounds', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
  { scenario: 'DELETE: the plank by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('impact-sound', testCases, {});

#!/usr/bin/env node
// Looks as visual regression checks: the looks kept for a level are judged again by the audits that judge how it renders
// (audit_rendering and audit_materials, their looks check). An unchanged scene keeps its look; a change a player would
// see makes it a finding, placed around the actor where it shows. Other looks kept for the same level are judged too, so
// the assertions pick this test's look by name. The change grows the block rather than moving it, so that the runner's
// twin of the spawn (a second block in place) does not hide it. The scene brings its own sun, so the looks show it
// whatever level the editor has open. Needs an editor that renders.

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPLookRegTag_${ts}`;
const FLOOR = `MCP_LookRegFloor_${ts}`;
const BLOCK = `MCP_LookRegBlock_${ts}`;
const CAMERA = `MCP_LookRegCam_${ts}`;
const LOOK = `LookReg_${ts}`;

const testCases = [
  { scenario: 'Setup: a floor and a block on it', toolName: 'control_actor', arguments: { action: 'spawn', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: FLOOR, location: { x: 61000, y: 61000, z: 0 }, scale: [10, 10, 0.2] },
    { actorName: BLOCK, location: { x: 61000, y: 61000, z: 70 }, scale: [1, 1, 1] },
  ] }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'Setup: a camera on the block', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.CameraActor', actorName: CAMERA, location: { x: 60500, y: 61000, z: 250 }, rotation: { pitch: -15, yaw: 0, roll: 0 }, tags: [TAG] }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'Setup: a sun of its own, so the look does not hang on the lights of whatever level is open', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.DirectionalLight', actorName: `MCP_LookRegSun_${ts}`, location: { x: 61000, y: 61000, z: 600 }, rotation: { pitch: -50, yaw: 30, roll: 0 }, tags: [TAG] }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'CREATE: the camera\'s look is kept', toolName: 'inspect', arguments: { action: 'capture_look', name: LOOK, camera: CAMERA, width: 256 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.black', exists: false, label: 'the kept frame shows the scene, not black' },
  ] },

  { scenario: 'READ: unchanged, the rendering audit judges the kept look the same', toolName: 'inspect', arguments: { action: 'audit_rendering', checks: ['looks'], lookNames: [LOOK] }, expected: 'success', timeoutMs: 1800000, assertions: [
    { path: 'structuredContent.result.checks', includes: 'looks', label: 'the looks check ran' },
    { path: 'structuredContent.result.facts.looks.looks', includesObject: { name: LOOK, verdict: 'same' }, label: 'the look holds' },
    { path: 'structuredContent.result.findings', notIncludes: LOOK, label: 'no finding for it' },
  ] },
  { scenario: 'READ: the rendering audit by default leaves looks out', toolName: 'inspect', arguments: { action: 'audit_rendering' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.checks', notIncludes: 'looks', label: 'looks runs only when asked' },
  ] },

  { scenario: 'UPDATE: the block grows where the camera sees it', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: BLOCK, location: { x: 61000, y: 61000, z: 170 }, scale: { x: 3, y: 3, z: 3 } }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'READ: the rendering audit finds the look changed, around the block', toolName: 'inspect', arguments: { action: 'audit_rendering', checks: ['looks'], lookNames: [LOOK] }, expected: 'success', timeoutMs: 1800000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'issues', label: 'a defect' },
    { path: 'structuredContent.result.findings', includesObject: { check: 'looks', kind: 'look_changed', subject: LOOK }, label: 'the look is a finding' },
    { path: 'structuredContent.result.facts.looks.looks', includesObject: { name: LOOK, verdict: 'changed' }, label: 'changed' },
  ] },
  { scenario: 'READ: the material audit finds it too', toolName: 'inspect', arguments: { action: 'audit_materials', checks: ['looks'], lookNames: [LOOK] }, expected: 'success', timeoutMs: 1800000, assertions: [
    { path: 'structuredContent.result.looks.looks', includesObject: { name: LOOK, verdict: 'changed' }, label: 'changed' },
  ] },
  { scenario: 'READ: a look not kept is unknown, not a pass', toolName: 'inspect', arguments: { action: 'audit_rendering', checks: ['looks'], lookNames: [`NeverKept_${ts}`] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.facts.looks.unknown', equals: 1, label: 'unknown' },
    { path: 'structuredContent.result.facts.looks.judged', equals: 0, label: 'nothing judged' },
  ] },
  { scenario: 'ERROR: an unknown check refuses', toolName: 'inspect', arguments: { action: 'audit_rendering', checks: ['looks', 'nope'], lookNames: [LOOK] }, expected: 'error' },

  { scenario: 'DELETE: the kept look', toolName: 'inspect', arguments: { action: 'delete_look', name: LOOK }, expected: 'success', assertions: [
    { path: 'structuredContent.result.removed', length: 2, label: 'its image and its record' },
  ] },
  { scenario: 'READ: a look asked for by name and no longer kept is unknown, not left out', toolName: 'inspect', arguments: { action: 'audit_rendering', checks: ['looks'], lookNames: [LOOK] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.facts.looks.looks', includesObject: { name: LOOK, verdict: 'unknown' }, label: 'unknown' },
    { path: 'structuredContent.result.facts.looks.judged', equals: 0, label: 'nothing judged' },
    { path: 'structuredContent.result.facts.looks.unknown', equals: 1, label: 'and said so' },
  ] },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('look-regressions', testCases, {});

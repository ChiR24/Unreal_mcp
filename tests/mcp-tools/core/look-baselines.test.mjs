#!/usr/bin/env node
// Looks kept as baselines and compared with FLIP (Andersson et al. 2020): inspect capture_look keeps what a camera sees,
// diff_look and the looksLike assertion compare the camera's view now with it, compare_images compares two image files,
// delete_look removes a kept look (so a run leaves none behind for later audits of the level to judge).
// A lit floor and a table with a lamp, far from everything else, seen by a camera; the lamp then moves into the middle
// of the view. Needs a renderer (as analyze_view's cases do): under -nullrhi each capture is refused with
// RENDERING_UNAVAILABLE.

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPLookTag_${ts}`;
const FLOOR = `MCP_LookFloor_${ts}`;
const TABLE = `MCP_LookTable_${ts}`;
const LAMP = `MCP_LookLamp_${ts}`;
const SUN = `MCP_LookSun_${ts}`;
const CAMERA = `MCP_LookCamera_${ts}`;
const LOOK = `Look_${ts}`;
const LOOK_HDR = `LookHdr_${ts}`;

const testCases = [
  { scenario: 'Setup: a floor and a table on it', toolName: 'control_actor', arguments: { action: 'spawn', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: FLOOR, location: { x: 52000, y: 52000, z: 0 }, scale: [10, 10, 0.2] },
    { actorName: TABLE, location: { x: 52000, y: 52000, z: 50 }, scale: [2, 1, 0.8] },
  ] }, expected: 'success' },
  { scenario: 'Setup: a sun', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.DirectionalLight', actorName: SUN, location: { x: 52000, y: 52000, z: 800 }, rotation: { pitch: -40, yaw: 150, roll: 0 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: a camera on the table', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.CameraActor', actorName: CAMERA, location: { x: 51500, y: 52000, z: 250 }, rotation: { pitch: -15, yaw: 0, roll: 0 }, tags: [TAG] }, expected: 'success' },

  { scenario: 'Setup: a lamp on the table', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: LAMP, location: { x: 52000, y: 52000, z: 115 }, scale: [0.3, 0.3, 0.5], tags: [TAG] }, options: { generateTest: false }, expected: 'success' },
  // Looks: a kept capture, compared again with FLIP.
  { scenario: 'CREATE: the camera\'s look is kept', toolName: 'inspect', arguments: { action: 'capture_look', name: LOOK, camera: CAMERA, width: 256 }, expected: 'success', captureResult: { key: 'lookPath', fromField: 'result.path' }, assertions: [
    { path: 'structuredContent.result.name', equals: LOOK, label: 'kept under its name' },
    { path: 'structuredContent.result.noiseFloor', gte: 0, label: 'two captures of the same still scene measured against each other' },
  ] },
  { scenario: 'ERROR: a kept name is not overwritten without replace', toolName: 'inspect', arguments: { action: 'capture_look', name: LOOK, camera: CAMERA, width: 256 }, expected: 'error|NAME_TAKEN' },
  { scenario: 'CREATE: the same view kept as scene light (HDR), with fewer warm-up frames', toolName: 'inspect', arguments: { action: 'capture_look', name: LOOK_HDR, camera: CAMERA, width: 256, source: 'hdr', warmupFrames: 4 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.source', equals: 'hdr', label: 'kept as HDR' },
  ] },
  { scenario: 'UPDATE: replace keeps it again under the same name', toolName: 'inspect', arguments: { action: 'capture_look', name: LOOK_HDR, camera: CAMERA, width: 256, source: 'hdr', replace: true }, expected: 'success' },
  { scenario: 'READ: the HDR look from its kept pose, tone mapped with Hable, is the same', toolName: 'inspect', arguments: { action: 'diff_look', name: LOOK_HDR, useKeptPose: true, toneMapper: 'hable', regionThreshold: 0.3 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'same', label: 'same' },
    { path: 'structuredContent.result.flip.metric', equals: 'HDR-FLIP', label: 'judged as HDR' },
    { path: 'structuredContent.result.view', equals: 'the pose the look was kept at', label: 'from the kept pose' },
  ] },
  { scenario: 'READ: seen on a laptop at arm\'s length, still the same', toolName: 'inspect', arguments: { action: 'diff_look', name: LOOK, viewing: { distanceM: 0.5, displayWidthPx: 1920, displayWidthM: 0.34 }, regionShare: 0.05 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.regionShare', equals: 0.05, label: 'the share one area may cover, as asked' },
    { path: 'structuredContent.result.verdict', equals: 'same', label: 'same' },
  ] },
  { scenario: 'READ: nothing changed, the look is the same', toolName: 'inspect', arguments: { action: 'diff_look', name: LOOK }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'same', label: 'same' },
    { path: 'structuredContent.result.settle.captures', gte: 1, label: 'with how the frame settled' },
    { path: 'structuredContent.result.regionShare', equals: 0.005, label: 'and the share one area may cover' },
  ] },
  { scenario: 'READ: looksLike holds while nothing changed', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: LAMP }, options: { expect: [`${CAMERA} looksLike ${LOOK}`] }, expected: 'success', assertions: [
    { path: 'structuredContent.receipt.expectations.0.verdict', equals: 'ok', label: 'the camera still sees the kept look' },
  ] },
  { scenario: 'AUDIT: audit_materials judges the kept look at the threshold and region share asked', toolName: 'inspect', arguments: { action: 'audit_materials', checks: ['looks'], lookNames: [LOOK], lookThreshold: 0.3, lookRegionShare: 1 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.looks.threshold', equals: 0.3, label: 'the threshold asked' },
    { path: 'structuredContent.result.looks.judged', equals: 1, label: 'the one look named' },
    { path: 'structuredContent.result.looks.changed', equals: 0, label: 'nothing changed yet' },
  ] },
  { scenario: 'AUDIT: audit_rendering judges it too', toolName: 'inspect', arguments: { action: 'audit_rendering', checks: ['looks'], lookNames: [LOOK], lookThreshold: 0.25, lookRegionShare: 0.5 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.facts.looks.threshold', equals: 0.25, label: 'the threshold asked' },
    { path: 'structuredContent.result.facts.looks.judged', equals: 1, label: 'the one look named' },
  ] },
  { scenario: 'UPDATE: the lamp moves into the middle of the view', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: LAMP, location: { x: 51800, y: 52000, z: 230 }, scale: [1.5, 1.5, 1.5] }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'READ: the look changed, and where', toolName: 'inspect', arguments: { action: 'diff_look', name: LOOK }, expected: 'success', captureResult: { key: 'changedPath', fromField: 'result.flip.files.test' }, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'changed', label: 'changed' },
    { path: 'structuredContent.result.flip.regions.0.actors', includes: LAMP, label: 'the lamp is where it changed' },
  ] },
  { scenario: 'READ: looksLike fails once the view changed', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: LAMP }, options: { expect: [`${CAMERA} looksLike ${LOOK} within 0.02`] }, expected: 'success', assertions: [
    { path: 'structuredContent.receipt.expectations.0.verdict', equals: 'failed', label: 'the camera no longer sees the kept look' },
  ] },
  { scenario: 'ERROR: an unknown look', toolName: 'inspect', arguments: { action: 'diff_look', name: `NoSuchLook_${ts}` }, expected: 'error|NOT_FOUND' },
  { scenario: 'READ: the kept look against itself differs by nothing', toolName: 'inspect', arguments: { action: 'compare_images', reference: '${captured:lookPath}', test: '${captured:lookPath}', dynamicRange: 'ldr', ppd: 30, regionShare: 0.25 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'same', label: 'same' },
    { path: 'structuredContent.result.flip.max', equals: 0, label: 'not a pixel differs' },
  ] },
  { scenario: 'READ: the kept look against the frame after the move, as files', toolName: 'inspect', arguments: { action: 'compare_images', reference: '${captured:lookPath}', test: '${captured:changedPath}', ppdFrom: 'fov', fov: 90 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'changed', label: 'changed' },
    { path: 'structuredContent.result.flip.metric', equals: 'LDR-FLIP', label: 'an EXR of display values against a PNG is compared as LDR' },
  ] },
  { scenario: 'ERROR: compare_images reads only project files', toolName: 'inspect', arguments: { action: 'compare_images', reference: '/etc/passwd', test: '/etc/passwd' }, expected: 'error|SECURITY_VIOLATION' },

  { scenario: 'ERROR: ppd and viewing both say how far the frame is seen', toolName: 'inspect', arguments: { action: 'diff_look', name: LOOK, ppd: 30, viewing: { distanceM: 0.5, displayWidthPx: 1920, displayWidthM: 0.34 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: ppd and ppdFrom both say how far the frame is seen', toolName: 'inspect', arguments: { action: 'compare_images', reference: '${captured:lookPath}', test: '${captured:lookPath}', ppd: 30, ppdFrom: 'fov' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'DELETE: the kept looks, so later audits of this level do not judge them', toolName: 'inspect', arguments: { action: 'delete_look', name: LOOK }, expected: 'success', assertions: [
    { path: 'structuredContent.result.removed', length: 2, label: 'its image and its record' },
  ] },
  { scenario: 'DELETE: the HDR look', toolName: 'inspect', arguments: { action: 'delete_look', name: LOOK_HDR }, expected: 'success' },
  { scenario: 'ERROR: a deleted look is gone', toolName: 'inspect', arguments: { action: 'diff_look', name: LOOK }, expected: 'error|NOT_FOUND' },
  { scenario: 'ERROR: deleting it again finds nothing', toolName: 'inspect', arguments: { action: 'delete_look', name: LOOK }, expected: 'error|NOT_FOUND' },
  { scenario: 'ERROR: a name that is no look name', toolName: 'inspect', arguments: { action: 'delete_look', name: '../Escape' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('look-baselines', testCases, {});

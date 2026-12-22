#!/usr/bin/env node
// build_environment compile_toon_look and audit_toon_look: an empty level with a floor, a block and a ball, lit as noon,
// drawn as a three-band toon look with 2 px outlines (bands and edge thresholds solved from the view, proved against the
// stencil ground truth), kept as a look and judged again with FLIP; a ball put in view is caught by it. The volume
// blended out by hand fails the audit, and thresholds that draw no outline fail outlines. Stricter outline bars and a
// band share no three bands can meet are judged against the bars given; silhouette-only and crease-only outlines are
// compiled; a look compiled under a new name takes the earlier one off the volume and is the one judged. A view of only
// sky is refused and leaves nothing behind. The kept look is judged by name with its own threshold and region share, and
// still judged by a compile that keeps none (keepLook false); a volume switched off is probed all the same; a look kept
// as an HDR frame of its own width, and as a Play test held for the time given; a name another material's instance holds
// is refused. Bad requests, thresholds out of range among them, are refused. The kept looks, Play test and instances are
// removed at the end. Needs an editor that renders. (tests/mcp-tools/core/compile-toon-look.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Toon_${ts}`;
const R = 'structuredContent.result';
const VIEW = { viewLocation: [-700, -250, 300], viewRotation: [-18, 18, 0], fieldOfView: 70 };
const TOON = '/Game/EngineWire/Toon';
const TAKEN = `taken${ts}`;
const rule = (prefix, name, failed) => ({ path: `${prefix}.rules.${name}.failed`, equals: failed, label: `${name} ${failed ? 'fails' : 'holds'}` });

const testCases = [
  { scenario: 'Setup: an empty level', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Toon_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Plane', actorName: `ToonFloor_${ts}`, location: { x: 0, y: 0, z: 0 }, scale: [40, 40, 1] }, expected: 'success' },
  { scenario: 'Setup: a block', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `ToonBlock_${ts}`, location: { x: 0, y: -150, z: 100 }, rotation: { pitch: 0, yaw: 30, roll: 0 }, scale: [2, 2, 2] }, expected: 'success' },
  { scenario: 'Setup: a ball', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Sphere', actorName: `ToonBall_${ts}`, location: { x: 50, y: 200, z: 120 }, scale: [2.4, 2.4, 2.4] }, expected: 'success' },
  { scenario: 'Setup: lit as noon', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'noon', latitude: 40, date: '2026-06-21', ...VIEW }, expected: 'success', timeoutMs: 600000 },
  { scenario: 'ERROR: a view of only sky', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: `T${ts}`, ...VIEW, viewRotation: [70, 18, 0] }, expected: 'error|CAPTURE_FAILED', timeoutMs: 600000 },
  { scenario: 'ERROR: no toon look yet (the refused compile took its volume back)', toolName: 'build_environment', arguments: { action: 'audit_toon_look', ...VIEW }, expected: 'error|TOON_LOOK_NOT_FOUND' },
  { scenario: 'COMPILE: three bands and 2 px outlines, kept as a look', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: `T${ts}`, bands: 3, outlineWidth: 2, keepLook: true, ...VIEW }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'toonVolume', fromField: 'result.volume' }, assertions: [
    { path: `${R}.bands.levels`, length: 3, label: 'three levels' },
    { path: `${R}.bands.thresholds`, length: 2, label: 'two thresholds' },
    { path: `${R}.bands.tints`, length: 3, label: 'a light colour per band' },
    { path: `${R}.bands.pixels`, gte: 1000, label: 'solved from the lit surface' },
    { path: `${R}.edges.depthFromOtsu`, equals: true, label: 'depth threshold from Otsu' },
    { path: `${R}.look.kept`, equals: true, label: 'the toon frame kept' },
    rule(`${R}.proof`, 'bands', false), rule(`${R}.proof`, 'flatness', false), rule(`${R}.proof`, 'exposure', false), rule(`${R}.proof`, 'outlines', false),
    { path: `${R}.proof.outline.recall`, gte: 0.9, label: 'the true silhouettes outlined' },
    { path: `${R}.proof.outline.precision`, gte: 0.8, label: 'the outline on true contours' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'AUDIT: the toon look holds and renders as kept', toolName: 'build_environment', arguments: { action: 'audit_toon_look', ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.look.bands`, equals: 3, label: 'the kept look read back' },
    { path: `${R}.looks.judged`, equals: 1, label: 'its kept frame judged' },
    { path: `${R}.exposureStops`, gte: -0.25, lte: 0.25, label: 'exposure kept' },
    rule(R, 'looks', false),
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'AUDIT: the kept look named, with its own threshold and region share', toolName: 'build_environment', arguments: { action: 'audit_toon_look', lookNames: [`Toon_T${ts}`], lookThreshold: 0.1, lookRegionShare: 0.01, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.looks.threshold`, equals: 0.1, label: 'the threshold given' },
    { path: `${R}.looks.judged`, equals: 1, label: 'the look named judged' },
    rule(R, 'looks', false),
  ] },
  { scenario: 'ERROR: a kept-look threshold of 0 (the look store would read it as 0.05)', toolName: 'build_environment', arguments: { action: 'audit_toon_look', lookThreshold: 0, ...VIEW }, expected: 'error' },
  { scenario: 'COMPILE: keepLook false keeps no look and still judges the kept one', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: `T${ts}`, bands: 3, outlineWidth: 2, keepLook: false, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.look`, exists: false, label: 'no look kept' },
    { path: `${R}.proof.looks.judged`, equals: 1, label: 'the kept look judged' },
    { path: `${R}.proof.rules.looks.checked`, equals: true, label: 'its looks rule checked' },
  ] },
  { scenario: 'AUDIT: held to a stricter outline bar (95% of silhouettes, 85% on true contours, folds from 30 degrees)', toolName: 'build_environment', arguments: { action: 'audit_toon_look', looks: false, minRecall: 0.95, minPrecision: 0.85, creaseDegrees: 30, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.rules.outlines.detail`, includes: '(95% needed)', label: 'the recall bar given' },
    { path: `${R}.rules.outlines.detail`, includes: '(85% needed)', label: 'the precision bar given' },
    { path: `${R}.outline.recall`, gte: 0.9, label: 'silhouettes do not depend on the fold angle' },
    { path: `${R}.outline.precision`, gte: 0.8, label: 'more folds count as true contours at 30 degrees, never fewer' },
  ] },
  { scenario: 'AUDIT: no three bands can each hold half the frame; a looser flatness bar still holds', toolName: 'build_environment', arguments: { action: 'audit_toon_look', looks: false, minBandShare: 0.5, flatness: 0.5, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    rule(R, 'bands', true),
    { path: `${R}.rules.bands.detail`, includes: 'holds', label: 'the thin band named' },
    rule(R, 'flatness', false),
    { path: `${R}.rules.flatness.detail`, includes: 'at most 50%', label: 'against the bar given' },
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
  ] },
  { scenario: 'Setup: a ball put in the view', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Sphere', actorName: `ToonIntruder_${ts}`, location: { x: -300, y: -50, z: 150 }, scale: [1.2, 1.2, 1.2] }, expected: 'success' },
  { scenario: 'AUDIT: the kept look catches the ball', toolName: 'build_environment', arguments: { action: 'audit_toon_look', ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    rule(R, 'looks', true),
    { path: `${R}.rules.looks.detail`, includes: 'ToonIntruder', label: 'placed on the ball' },
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
  ] },
  { scenario: 'Setup: the ball taken out', toolName: 'control_actor', arguments: { action: 'delete', actorName: `ToonIntruder_${ts}` }, expected: 'success' },
  { scenario: 'Setup: the look\'s volume blended out by hand', toolName: 'inspect', arguments: { action: 'set_property', actorName: '${captured:toonVolume}', propertyName: 'BlendWeight', value: 0 }, expected: 'success' },
  { scenario: 'AUDIT: a look not drawn fails material, flatness and outlines', toolName: 'build_environment', arguments: { action: 'audit_toon_look', looks: false, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    rule(R, 'material', true), rule(R, 'flatness', true), rule(R, 'outlines', true),
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
  ] },
  { scenario: 'Setup: blended back in', toolName: 'inspect', arguments: { action: 'set_property', actorName: '${captured:toonVolume}', propertyName: 'BlendWeight', value: 1 }, expected: 'success' },
  { scenario: 'Setup: the look\'s volume switched off by hand', toolName: 'inspect', arguments: { action: 'set_property', actorName: '${captured:toonVolume}', propertyName: 'bEnabled', value: false }, expected: 'success' },
  { scenario: 'COMPILE: on the volume switched off, solved from the probe all the same; its proof fails material', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: `T${ts}`, bands: 3, outlineWidth: 2, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.bands.levels`, length: 3, label: 'three levels' },
    rule(`${R}.proof`, 'bands', false),
    rule(`${R}.proof`, 'material', true),
    { path: `${R}.proof.rules.material.detail`, includes: 'disabled', label: 'the volume named switched off' },
  ] },
  { scenario: 'Setup: switched back on', toolName: 'inspect', arguments: { action: 'set_property', actorName: '${captured:toonVolume}', propertyName: 'bEnabled', value: true }, expected: 'success' },
  { scenario: 'COMPILE: silhouettes only, no crease outlines, folds counted from 60 degrees', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: `T${ts}`, bands: 3, outlineWidth: 2, normalEdges: false, depthEdges: true, creaseDegrees: 60, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.edges.depthFromOtsu`, equals: true, label: 'silhouettes from Otsu' },
    { path: `${R}.edges.normalFromCrease`, equals: false, label: 'no crease outline' },
    { path: `${R}.edges.creaseDegrees`, equals: 60, label: 'the fold angle given' },
    { path: `${R}.proof.rules.outlines.checked`, equals: true, label: 'its outline judged' },
  ] },
  { scenario: 'COMPILE: crease outlines only', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: `T${ts}`, bands: 3, outlineWidth: 2, depthEdges: false, normalEdges: true, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.edges.depthFromOtsu`, equals: false, label: 'no silhouette outline' },
    { path: `${R}.edges.normalFromCrease`, equals: true, label: 'creases from 40 degrees' },
  ] },
  { scenario: 'COMPILE: thresholds that draw no outline fail outlines', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: `T${ts}`, bands: 2, outlineWidth: 2, depthThreshold: 1000, normalThreshold: 2, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.edges.depthFromOtsu`, equals: false, label: 'threshold as given' },
    rule(`${R}.proof`, 'outlines', true),
    { path: `${R}.proof.outline.recall`, lte: 0.1, label: 'no silhouette outlined' },
  ] },
  { scenario: 'COMPILE: four bands, no outline, under a new name', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: `T${ts}b`, bands: 4, outlineWidth: 0, softness: 0.05, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.proof.instance`, includes: `MI_Toon_T${ts}b.`, label: 'the new look judged: the earlier one taken off the volume' },
    { path: `${R}.bands.levels`, length: 4, label: 'four levels' },
    { path: `${R}.proof.rules.outlines.checked`, equals: false, label: 'no outline to judge' },
    rule(`${R}.proof`, 'flatness', false),
  ] },
  { scenario: 'COMPILE: kept as an HDR look 256 px wide, and as a Play test held 2 s', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: `T${ts}b`, bands: 4, outlineWidth: 0, softness: 0.05, keepLook: `ToonHdr_${ts}`, lookWidth: 256, lookSource: 'hdr', keepPlayTest: true, playTestHoldSeconds: 2, ...VIEW }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'toonTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.look.name`, equals: `ToonHdr_${ts}`, label: 'kept under the name given' },
    { path: `${R}.look.kept`, equals: true, label: 'kept' },
    { path: `${R}.look.width`, equals: 256, label: 'at the width given' },
    { path: `${R}.playTest.kept`, equals: true, label: 'kept as a Play test' },
    { path: `${R}.playTest.holdSeconds`, equals: 2, label: 'held 2 s, as playTestHoldSeconds asks' },
  ] },
  { scenario: 'Setup: an instance of another material where a toon look would be kept', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: `MI_Toon_${TAKEN}`, parentMaterial: '/Engine/BasicShapes/BasicShapeMaterial', savePath: TOON }, expected: 'success' },
  { scenario: 'ERROR: a look name another material\'s instance holds', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: TAKEN, ...VIEW }, expected: 'error|ASSET_EXISTS', timeoutMs: 600000 },
  { scenario: 'AUDIT: the refused compile left the look on the volume as it was', toolName: 'build_environment', arguments: { action: 'audit_toon_look', looks: false, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.instance`, includes: `MI_Toon_T${ts}b.`, label: 'the earlier look still drawn' },
  ] },
  { scenario: 'ERROR: a kept look 32 px wide', toolName: 'build_environment', arguments: { action: 'compile_toon_look', keepLook: true, lookWidth: 32, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: a Play test held 0.1 s', toolName: 'build_environment', arguments: { action: 'compile_toon_look', keepPlayTest: true, playTestHoldSeconds: 0.1, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: a field of view of 200 degrees', toolName: 'build_environment', arguments: { action: 'compile_toon_look', ...VIEW, fieldOfView: 200 }, expected: 'error' },
  { scenario: 'ERROR: two and a half bands', toolName: 'build_environment', arguments: { action: 'compile_toon_look', bands: 2.5, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: seven bands', toolName: 'build_environment', arguments: { action: 'compile_toon_look', bands: 7, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: a name with a space', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: 'bad name', ...VIEW }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a depth threshold below 0', toolName: 'build_environment', arguments: { action: 'compile_toon_look', depthThreshold: -1, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: a normal threshold above 2', toolName: 'build_environment', arguments: { action: 'compile_toon_look', normalThreshold: 2.5, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: an audit recall bar above 1', toolName: 'build_environment', arguments: { action: 'audit_toon_look', minRecall: 1.5, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: half a view', toolName: 'build_environment', arguments: { action: 'compile_toon_look', viewLocation: [0, 0, 100] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a two-channel outline colour', toolName: 'build_environment', arguments: { action: 'compile_toon_look', outlineColor: [0, 0], ...VIEW }, expected: 'error' },
  { scenario: 'Cleanup: the kept Play test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:toonTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the toon look kept', toolName: 'inspect', arguments: { action: 'delete_look', name: `Toon_T${ts}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the HDR look kept', toolName: 'inspect', arguments: { action: 'delete_look', name: `ToonHdr_${ts}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR, `${TOON}/MI_Toon_T${ts}`, `${TOON}/MI_Toon_T${ts}b`, `${TOON}/MI_Toon_${TAKEN}`], force: true }, expected: 'success|not found' },
];

runToolTests('compile-toon-look', testCases);

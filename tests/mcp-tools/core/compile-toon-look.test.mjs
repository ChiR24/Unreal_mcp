#!/usr/bin/env node
// build_environment compile_toon_look and audit_toon_look: an empty level with a floor, a block and a ball, lit as noon,
// drawn as a three-band toon look with 2 px outlines (bands and edge thresholds solved from the view, proved against the
// stencil ground truth), kept as a look and judged again with FLIP; a ball put in view is caught by it. The volume
// blended out by hand fails the audit, and thresholds that draw no outline fail outlines. Stricter outline bars and a
// band share no three bands can meet are judged against the bars given; silhouette-only and crease-only outlines are
// compiled; a look compiled under a new name takes the earlier one off the volume and is the one judged. A view of only
// sky is refused and leaves nothing behind. Bad requests, thresholds out of range among them, are refused. Needs
// an editor that renders. (tests/mcp-tools/core/compile-toon-look.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Toon_${ts}`;
const R = 'structuredContent.result';
const VIEW = { viewLocation: [-700, -250, 300], viewRotation: [-18, 18, 0], fieldOfView: 70 };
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
  { scenario: 'ERROR: seven bands', toolName: 'build_environment', arguments: { action: 'compile_toon_look', bands: 7, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: a name with a space', toolName: 'build_environment', arguments: { action: 'compile_toon_look', name: 'bad name', ...VIEW }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a depth threshold below 0', toolName: 'build_environment', arguments: { action: 'compile_toon_look', depthThreshold: -1, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: a normal threshold above 2', toolName: 'build_environment', arguments: { action: 'compile_toon_look', normalThreshold: 2.5, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: an audit recall bar above 1', toolName: 'build_environment', arguments: { action: 'audit_toon_look', minRecall: 1.5, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: half a view', toolName: 'build_environment', arguments: { action: 'compile_toon_look', viewLocation: [0, 0, 100] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a two-channel outline colour', toolName: 'build_environment', arguments: { action: 'compile_toon_look', outlineColor: [0, 0], ...VIEW }, expected: 'error' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR, `/Game/EngineWire/Toon/MI_Toon_T${ts}`, `/Game/EngineWire/Toon/MI_Toon_T${ts}b`] }, expected: 'success|not found' },
];

runToolTests('compile-toon-look', testCases);

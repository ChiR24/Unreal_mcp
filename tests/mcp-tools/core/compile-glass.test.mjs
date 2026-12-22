#!/usr/bin/env node
// build_environment compile_glass and audit_glass: an empty level with a floor and a glass ball, lit as noon. A BK7 ball
// is compiled (Sellmeier indices, photon-traced caustics drawn by three light-function lights) and proved against the
// frame: the drawn caustic follows the trace in shape and flux, the glass leaves no sun behind it. Kept as a look, it
// audits clean; the sun turned fails aim; an amber SF11 ball recompiled for the new sun absorbs blue and bends it more;
// a finer caustic (512 texels, 800k photons, 32 neighbours) proves against bars of its own; a board over the ball puts it
// in shade (refused, naming the board), moved half aside it shades half the ball, whose caustic is traced and drawn from
// the sunlit half alone and still proves; the glass's material swapped
// by hand fails material. An audit held to a product-shot bar reports against the bars given. The first compile and audit
// name no glass: the ball's label names it; its assets go in a folder of the level's own, and its look is kept 384 wide.
// A hidden sun throws no caustic, a second ball cannot take the first ball's glass name, and bad requests (a view half
// given, too many photons) are refused before anything is written. The kept look and the level's glass folder are deleted
// at the end. Needs an editor that renders.
// (tests/mcp-tools/core/compile-glass.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Glass_${ts}`;
const R = 'structuredContent.result';
const BALL = `GlassBall_${ts}`;
const NAME = BALL; // the glass's name when none is given: its actor's label
const BOARD = `GlassBoard_${ts}`;
const BALL2 = `GlassBallTwo_${ts}`;
const GLASS_DIR = `/Game/EngineWire/Glass/Game/MCPTest/Glass_${ts}`; // the glass's assets: under the level's map path
const VIEW = { viewLocation: [-450, 0, 380], viewRotation: [-40, 0, 0], fieldOfView: 70 };
const rule = (prefix, name, failed) => ({ path: `${prefix}.rules.${name}.failed`, equals: failed, label: `${name} ${failed ? 'fails' : 'holds'}` });
const drawnAsTraced = (prefix) => [
  { path: `${prefix}.frame.correlation`, gte: 0.9, label: 'drawn caustic shaped as traced' },
  ...[0, 1, 2].map((c) => ({ path: `${prefix}.frame.fluxRatio.${c}`, gte: 0.9, lte: 1.1, label: `channel ${c} flux within 10% of the trace` })),
  { path: `${prefix}.frame.k.1`, gte: 0.8, lte: 1.2, label: 'the frame calibrated by the sun near its own irradiance (a rough-diffuse ground reads off Lambert by the view)' },
  { path: `${prefix}.frame.shadowLeft`, lte: 0.02, label: 'no sun drawn behind the glass' },
];

const testCases = [
  { scenario: 'Setup: an empty level', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Glass_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Plane', actorName: `GlassFloor_${ts}`, location: { x: 0, y: 0, z: 0 }, scale: [40, 40, 1] }, expected: 'success' },
  { scenario: 'Setup: a ball', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Sphere', actorName: BALL, location: { x: 0, y: 0, z: 110 }, scale: [1, 1, 1] }, expected: 'success' },
  { scenario: 'ERROR: no sun yet', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, name: NAME, photons: 20000, ...VIEW }, expected: 'error|NO_SUN' },
  { scenario: 'Setup: lit as noon', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'noon', latitude: 40, date: '2026-06-21', ...VIEW }, expected: 'success', timeoutMs: 600000 },
  { scenario: 'ERROR: no glass compiled yet', toolName: 'build_environment', arguments: { action: 'audit_glass', actor: BALL, name: NAME, ...VIEW }, expected: 'error|GLASS_NOT_FOUND' },
  { scenario: 'COMPILE: a BK7 ball, kept as a look 384 wide', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, glass: 'bk7', photons: 200000, keepLook: true, lookWidth: 384, lookSource: 'ldr', ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.instance`, includes: `MI_Glass_${NAME}.`, label: 'named after the ball\'s label' },
    { path: `${R}.instance`, includes: `${GLASS_DIR}/`, label: 'in the level\'s own glass folder' },
    { path: `${R}.undo.undoable`, equals: true, label: 'the level\'s changes are one undo step (the assets saved before it)' },
    { path: `${R}.caustics.reflected.1`, gte: 0, lte: 0.1, label: 'little of the light its outside reflects lands, reported apart from the light through it' },
    { path: `${R}.caustics.indexD`, gte: 1.5167, lte: 1.5169, label: 'N-BK7 n_d 1.5168' },
    { path: `${R}.caustics.abbe`, gte: 64.0, lte: 64.3, label: 'N-BK7 Abbe 64.17' },
    { path: `${R}.caustics.transmitted.1`, gte: 0.8, lte: 0.95, label: 'most light through, Fresnel losses at two surfaces' },
    { path: `${R}.caustics.outsideGrid.1`, lte: 0.05, label: 'nearly all the light on the grid' },
    { path: `${R}.caustics.peakShare.1`, gte: 3, label: 'the ball focuses the sun' },
    { path: `${R}.caustics.receivers`, length: 1, label: 'the floor receives the caustic' },
    { path: `${R}.lights`, length: 3, label: 'three caustic lights' },
    { path: `${R}.transmittance.2`, equals: 1, label: 'clear glass passes blue' },
    { path: `${R}.look.kept`, equals: true, label: 'the frame kept' },
    { path: `${R}.look.width`, equals: 384, label: 'at the width asked' },
    rule(`${R}.proof`, 'material', false), rule(`${R}.proof`, 'channels', false), rule(`${R}.proof`, 'aim', false),
    rule(`${R}.proof`, 'shadow', false), rule(`${R}.proof`, 'caustics', false),
    ...drawnAsTraced(`${R}.proof`),
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'AUDIT: the glass holds and draws as kept', toolName: 'build_environment', arguments: { action: 'audit_glass', actor: BALL, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.looks.judged`, equals: 1, label: 'its kept frame judged' },
    rule(R, 'looks', false), rule(R, 'aim', false), rule(R, 'caustics', false),
    ...drawnAsTraced(R),
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'AUDIT: held to a product-shot bar (correlation 0.95, flux within 5%, 1% of the sun left behind the glass)', toolName: 'build_environment', arguments: { action: 'audit_glass', actor: BALL, name: NAME, looks: false, minCorrelation: 0.95, fluxTolerance: 0.05, maxShadowLeft: 0.01, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.rules.caustics.detail`, includes: '(0.95 needed)', label: 'the correlation bar given' },
    { path: `${R}.rules.caustics.detail`, includes: '(within 5%)', label: 'the flux bar given' },
    { path: `${R}.rules.shadow.detail`, includes: '(1% allowed)', label: 'the shadow bar given' },
    ...drawnAsTraced(R),
  ] },
  { scenario: 'Setup: the sun and the moon hidden', toolName: 'control_actor', arguments: { action: 'set_visibility', actorNames: ['MoodSun', 'MoodMoon'], visible: false }, expected: 'success' },
  { scenario: 'ERROR: a hidden sun throws no caustic', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, name: NAME, photons: 20000, looks: false, ...VIEW }, expected: 'error|NO_SUN' },
  { scenario: 'Setup: the sun and the moon shown again', toolName: 'control_actor', arguments: { action: 'set_visibility', actorNames: ['MoodSun', 'MoodMoon'], visible: true }, expected: 'success' },
  { scenario: 'Setup: a second ball, out of view', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Sphere', actorName: BALL2, location: { x: 0, y: 2500, z: 110 }, scale: [1, 1, 1] }, expected: 'success' },
  { scenario: 'ERROR: the second ball given the first ball\'s glass name', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL2, name: NAME, photons: 20000, looks: false, ...VIEW }, expected: 'error|NAME_TAKEN' },
  { scenario: 'Cleanup: the second ball', toolName: 'control_actor', arguments: { action: 'delete', actorName: BALL2 }, expected: 'success' },
  { scenario: 'Setup: the sun turned', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: 'MoodSun', rotation: { pitch: -55, yaw: 150, roll: 0 } }, expected: 'success' },
  { scenario: 'AUDIT: a turned sun fails aim', toolName: 'build_environment', arguments: { action: 'audit_glass', actor: BALL, name: NAME, looks: false, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    rule(R, 'aim', true),
    { path: `${R}.rules.aim.detail`, includes: 'compile it again', label: 'says to compile again' },
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
  ] },
  { scenario: 'COMPILE: an amber SF11 ball for the new sun', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, name: NAME, glass: 'sf11', tint: [0.95, 0.8, 0.35], thicknessCm: 100, photons: 200000, looks: false, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.caustics.indexD`, gte: 1.784, lte: 1.786, label: 'N-SF11 n_d 1.7847' },
    { path: `${R}.caustics.abbe`, gte: 25.5, lte: 25.9, label: 'N-SF11 Abbe 25.68' },
    { path: `${R}.caustics.indexRgb.2`, gte: 1.795, label: 'blue bends most' },
    { path: `${R}.transmittance.2`, lte: 0.6, label: 'amber glass absorbs blue' },
    { path: `${R}.transmittance.0`, gte: 0.9, label: 'and passes red' },
    rule(`${R}.proof`, 'aim', false), rule(`${R}.proof`, 'caustics', false), rule(`${R}.proof`, 'shadow', false),
    ...drawnAsTraced(`${R}.proof`),
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'COMPILE: the SF11 ball again, a finer 512-texel caustic from 800k photons over 32 neighbours', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, name: NAME, glass: 'sf11', tint: [0.95, 0.8, 0.35], thicknessCm: 100, photons: 800000, texels: 512, neighbours: 32, minCorrelation: 0.85, fluxTolerance: 0.15, maxShadowLeft: 0.05, looks: false, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.caustics.texels`, equals: 512, label: 'the caustic texture at 512' },
    { path: `${R}.caustics.neighbours`, equals: 32, label: 'its density over 32 neighbours' },
    { path: `${R}.proof.rules.caustics.detail`, includes: '(0.85 needed)', label: 'proved against the bar given' },
    { path: `${R}.proof.rules.caustics.detail`, includes: '(within 15%)', label: 'and the flux bar' },
    { path: `${R}.proof.rules.shadow.detail`, includes: '(5% allowed)', label: 'and the shadow bar' },
    rule(`${R}.proof`, 'caustics', false), rule(`${R}.proof`, 'shadow', false),
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
  ] },
  // The sun turned above travels (-0.497, 0.287, -0.819): 300 cm back along it from the ball's centre is (149, -86, 356).
  { scenario: 'Setup: a board over the ball, across its way to the sun', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: BOARD, location: { x: 149, y: -86, z: 356 }, scale: [3, 3, 0.05] }, expected: 'success' },
  { scenario: 'ERROR: the ball in the board\'s shade throws no caustic', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, name: NAME, glass: 'sf11', tint: [0.95, 0.8, 0.35], thicknessCm: 100, photons: 20000, looks: false, ...VIEW }, expected: 'error|GLASS_IN_SHADE' },
  { scenario: 'Setup: the board moved aside, its edge across the middle of the ball\'s way to the sun', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: BOARD, location: { x: 299, y: -86, z: 356 } }, expected: 'success' },
  { scenario: 'COMPILE: half the ball in the board\'s shade, its caustic from the sunlit half alone', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, name: NAME, glass: 'sf11', tint: [0.95, 0.8, 0.35], thicknessCm: 100, photons: 200000, looks: false, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.caustics.shaded`, gte: 20000, label: 'photons stopped by the board' },
    { path: `${R}.caustics.onGlass`, gte: 20000, label: 'and photons through the sunlit half' },
    { path: `${R}.caustics.shadedBy.0.actor`, equals: BOARD, label: 'the board casts the shade' },
    { path: 'structuredContent.message', includes: `in the shade of ${BOARD}`, label: 'the reply says so' },
    // The board's shade is in the trace: off the caustic lights' channel it neither takes their light nor shadows the
    // light through the ball a second time where it lands in the board's shadow.
    { path: `${R}.caustics.receivers`, notIncludes: `${BOARD}.StaticMeshComponent0`, label: 'the board takes no caustic' },
    { path: `${R}.caustics.undrawn.1`, gte: 0, label: 'light the lights cannot draw where it landed is reported' },
    { path: `${R}.proof.shade.0.actor`, equals: BOARD, label: 'the proof finds the board shading the ball' },
    { path: `${R}.proof.shade.0.onCausticChannel`, equals: false, label: 'off the caustic channel' },
    rule(`${R}.proof`, 'shade', false), rule(`${R}.proof`, 'caustics', false),
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'Setup: the board put on the caustic lights\' channel by hand', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: BOARD, componentName: 'StaticMeshComponent0', propertyName: 'LightingChannels.bChannel1', value: true }, expected: 'success' },
  { scenario: 'AUDIT: the board on channel 1 would shadow the light through the ball a second time', toolName: 'build_environment', arguments: { action: 'audit_glass', actor: BALL, name: NAME, looks: false, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    rule(R, 'shade', true),
    { path: `${R}.shade.0.onCausticChannel`, equals: true, label: 'the board is on the caustic channel' },
    { path: `${R}.rules.shade.detail`, includes: BOARD, label: 'names the board' },
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
  ] },
  { scenario: 'COMPILE: again, the board taken off the caustic channel', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, name: NAME, glass: 'sf11', tint: [0.95, 0.8, 0.35], thicknessCm: 100, photons: 200000, looks: false, ...VIEW }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.caustics.offCausticChannel`, includes: `${BOARD}.StaticMeshComponent0`, label: 'the board is taken off channel 1' },
    rule(`${R}.proof`, 'shade', false), rule(`${R}.proof`, 'caustics', false),
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'Setup: the glass material swapped by hand', toolName: 'control_actor', arguments: { action: 'set_material', actorName: BALL, materialPath: '/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial' }, expected: 'success' },
  { scenario: 'AUDIT: a ball no longer glass fails material', toolName: 'build_environment', arguments: { action: 'audit_glass', actor: BALL, name: NAME, looks: false, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    rule(R, 'material', true),
    { path: `${R}.rules.material.detail`, includes: 'BasicShapeMaterial', label: 'names the material' },
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
  ] },
  { scenario: 'ERROR: no actor', toolName: 'build_environment', arguments: { action: 'compile_glass', ...VIEW }, expected: 'error|MISSING_REQUIRED_PARAMETER' },
  { scenario: 'ERROR: an actor not in the level', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: `Nobody_${ts}`, ...VIEW }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: an unknown glass', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, glass: 'unobtainium', ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: too few photons', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, photons: 10, ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: a tint above 1', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, tint: [1.2, 1, 1], ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: a name with a space', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, name: 'bad name', ...VIEW }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a view location without its rotation', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, viewLocation: [-450, 0, 380] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: more photons than the most (1000000)', toolName: 'build_environment', arguments: { action: 'compile_glass', actor: BALL, photons: 2000000, ...VIEW }, expected: 'error' },
  { scenario: 'Cleanup: the board', toolName: 'control_actor', arguments: { action: 'delete', actorName: BOARD }, expected: 'success|not found' },
  { scenario: 'Cleanup: the kept look, so later audits of a level do not judge it', toolName: 'inspect', arguments: { action: 'delete_look', name: `Glass_${NAME}` }, expected: 'success' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR, GLASS_DIR], force: true }, expected: 'success|not found' },
];

runToolTests('compile-glass', testCases);

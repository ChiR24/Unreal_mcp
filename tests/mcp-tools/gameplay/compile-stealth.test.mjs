#!/usr/bin/env node
// manage_ai compile_stealth and audit_stealth: a guard compiled from one Blueprint and placed twice, one patrolling a
// line across the room and one standing and scanning, with crates for cover. The compiled step, patrol and sight are
// held to their model; with a start and a goal the audit finds a crouching route out of both guards' sight, replays it
// at 10 Hz without a guard growing suspicious, and has the upright walk straight across caught. A start in a guard's
// view cannot be sneaked from; under a roof the guards see no one in the dark but hear the careless walker and
// grow suspicious, never alerted, by sound alone; the placed guards kept as a Play test hold in the running game (and a guard moved off its
// post fails it), a retune through every value still proves, and bad requests are refused. Out of a hut with a roof a player can walk
// on, the hidden route leaves by its door and goes round, never through a wall over the roof.
// (tests/mcp-tools/gameplay/compile-stealth.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Stealth_${ts}`;
const GUARD = `${DIR}/BP_Guard`;
const TUNED = `${DIR}/BP_Tuned`;
const PLAIN = `${DIR}/BP_Plain`;
const FRESH = `${DIR}/BP_Fresh`;
const TAG = `MCP_Stealth_${ts}`;
const BOUNDS = `MCP_StealthNav_${ts}`;
const BOUNDS_HUT = `MCP_StealthNavHut_${ts}`;
const STANDING = `MCP_GuardB_${ts}`;
const SUN = `MCP_StealthSun_${ts}`;
const ROOF = `MCP_StealthRoof_${ts}`;
const SUN_SPAWN = { scenario: 'Setup: a sun', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.DirectionalLight', actorName: SUN, location: { x: -260000, y: 0, z: 2800 }, rotation: { pitch: -60, yaw: 30, roll: 0 }, tags: [`MCP_Stealth_${ts}`] }, expected: 'success' };
const O = { x: -260000, y: 0, z: 2000 };
const at = (dx, dy, dz = 0) => [O.x + dx, O.y + dy, O.z + dz];
const loc = (dx, dy, dz = 0) => ({ x: O.x + dx, y: O.y + dy, z: O.z + dz });
const crate = (i, x, y, sx, sy) => ({ actorName: `MCP_StealthCrate${i}_${ts}`, location: loc(x, y, 75), scale: [sx, sy, 1.5] });
const START = at(-2500, 0);
const GOAL = at(2500, 0);
const PROVED = [
  { path: 'structuredContent.result.proof.rules.wiring.failed', equals: 0, label: 'the functions, dispatcher and timer are there' },
  { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint agrees with its model' },
  { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'the level put back' },
  { path: 'structuredContent.result.proof.steps', gte: 4000, label: 'steps held to the model' },
];

const testCases = [
  // A level of its own, saved and without World Partition: a kept Play test opens it again, and every guard is in play.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Stealth_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: the guard', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: GUARD, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a second guard', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: TUNED, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a guard never compiled', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: FRESH, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: an actor that is no pawn', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  SUN_SPAWN,
  // A lamp, a spot light and two rect lights in the four corners, away from the walks: the light the guards see by takes every kind.
  { scenario: 'Setup: a lamp, a spot light and two panels', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { tags: [TAG] }, actors: [
    { classPath: '/Script/Engine.PointLight', actorName: `MCP_StealthLamp_${ts}`, location: loc(-2600, 2600, 250) },
    { classPath: '/Script/Engine.SpotLight', actorName: `MCP_StealthSpot_${ts}`, location: loc(2600, -2600, 400), rotation: { pitch: -90, yaw: 0, roll: 0 } },
    { classPath: '/Script/Engine.RectLight', actorName: `MCP_StealthPanel_${ts}`, location: loc(-2600, -2600, 300), rotation: { pitch: -50, yaw: 45, roll: 0 } },
    { classPath: '/Script/Engine.RectLight', actorName: `MCP_StealthDoors_${ts}`, location: loc(2600, 2600, 300), rotation: { pitch: -40, yaw: -135, roll: 0 } },
  ] }, expected: 'success' },
  // One panel wide in candelas, the other in its default units behind barn doors half shut: both of the rect's sums.
  { scenario: 'Setup: a wide panel in candelas', toolName: 'control_actor', arguments: { action: 'set_component_properties', actorName: `MCP_StealthPanel_${ts}`, componentName: 'LightComponent0', properties: { SourceWidth: 240, SourceHeight: 90, IntensityUnits: 'Candelas', Intensity: 400, AttenuationRadius: 1600 } }, expected: 'success' },
  { scenario: 'Setup: barn doors on the other', toolName: 'control_actor', arguments: { action: 'set_component_properties', actorName: `MCP_StealthDoors_${ts}`, componentName: 'LightComponent0', properties: { BarnDoorAngle: 40, BarnDoorLength: 35, SourceWidth: 120, SourceHeight: 120, AttenuationRadius: 1400 } }, expected: 'success' },
  { scenario: 'Setup: a floor and six crates', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: `MCP_StealthFloor_${ts}`, location: loc(0, 0, -50), scale: [60, 60, 1] },
    crate(0, -1000, 600, 2, 2), crate(1, -500, -800, 2, 2), crate(2, 800, 500, 2, 2), crate(3, 1200, -600, 2, 2), crate(4, -1500, -200, 1, 3), crate(5, 300, 0, 1, 2),
  ] }, expected: 'success' },
  // The floor is gravel to game code: a physical material of surface type 3, which the footsteps on it are judged by.
  { scenario: 'Setup: a gravel physical material', toolName: 'animation_physics', arguments: { action: 'create_physical_material', name: `PM_Gravel_${ts}`, path: DIR, surfaceType: 'SurfaceType3' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.surfaceType', equals: 'SurfaceType3', label: 'of surface type 3' }] },
  { scenario: 'ERROR: a surface type the engine has not got', toolName: 'animation_physics', arguments: { action: 'create_physical_material', name: `PM_Gravel_${ts}`, path: DIR, surfaceType: 'SurfaceType63' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Setup: the floor made of it', toolName: 'control_actor', arguments: { action: 'edit_component', edit: 'set_properties', actorName: `MCP_StealthFloor_${ts}`, componentName: 'StaticMeshComponent0', properties: { PhysMaterialOverride: `${DIR}/PM_Gravel_${ts}` } }, expected: 'success' },
  // Three baffles south of the patrol, taller than a raised noise: a sound behind them comes through each.
  { scenario: 'Setup: three baffles', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: `MCP_StealthBaffle0_${ts}`, location: loc(0, -1900, 250), scale: [8, 0.2, 5] }, { actorName: `MCP_StealthBaffle1_${ts}`, location: loc(0, -2100, 250), scale: [8, 0.2, 5] },
    { actorName: `MCP_StealthBaffle2_${ts}`, location: loc(0, -2300, 250), scale: [8, 0.2, 5] },
  ] }, expected: 'success' },
  // The last baffle is one actor with a second slab 2 m beyond it: a sound through both crosses it twice.
  { scenario: 'Setup: a second slab on the last baffle', toolName: 'control_actor', arguments: { action: 'add_component', actorName: `MCP_StealthBaffle2_${ts}`, componentType: 'StaticMeshComponent', componentName: 'Slab', meshPath: '/Engine/BasicShapes/Cube.Cube', properties: { RelativeLocation: { x: 0, y: -1000, z: 0 } } }, expected: 'success' },
  { scenario: 'Setup: nav mesh bounds over the floor', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: BOUNDS, location: loc(0, 0), extent: { x: 3200, y: 3200, z: 600 } }, expected: 'success' },
  { scenario: 'Setup: build the nav mesh', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'COMPILE: a patrolling guard, proved on a probe', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: GUARD, route: [at(0, -1500), at(0, 1500)], farRange: 2500, gain: 80, surfaceLoudness: { SurfaceType3: 9 } }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.routePoints', equals: 2, label: 'its route' },
    { path: 'structuredContent.result.groundOffset', equals: 88, label: 'standing on its capsule' },
  ] },
  { scenario: 'Setup: place it on its route and once standing', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: GUARD, tags: [TAG] }, actors: [
    { actorName: `MCP_GuardA_${ts}`, location: loc(0, -1500, 90) },
    { actorName: STANDING, location: loc(1500, 2500, 90), rotation: { pitch: 0, yaw: 180, roll: 0 } },
  ] }, expected: 'success' },
  { scenario: 'Setup: the standing guard has no route', toolName: 'inspect', arguments: { action: 'set_property', actorName: STANDING, propertyName: 'StealthRoute', value: '()' }, expected: 'success' },
  { scenario: 'AUDIT: sneakable, and walking straight across is caught', toolName: 'manage_ai', arguments: { action: 'audit_stealth', budgetSeconds: 10, blueprintPath: GUARD, start: START, goal: GOAL }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.guards', equals: 2, label: 'both placed guards' },
    { path: 'structuredContent.result.rules.conformance.failed', equals: 0, label: 'each placed guard agrees with its model' },
    { path: 'structuredContent.result.hiddenRoute.found', equals: true, label: 'a hidden route' },
    { path: 'structuredContent.result.hiddenRoute.peakAlertness', equals: 0, label: 'no guard stirs on it' },
    { path: 'structuredContent.result.carelessWalk.caught', equals: true, label: 'the careless walk is caught' },
  ] },
  { scenario: 'AUDIT: a start in the standing guard\'s view cannot be sneaked from', toolName: 'manage_ai', arguments: { action: 'audit_stealth', blueprintPath: GUARD, start: at(700, 2500), goal: GOAL }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.sneak.failed', equals: 1, label: 'no hidden route' },
    { path: 'structuredContent.result.rules.conformance.failed', equals: 0, label: 'the guards still agree with their model' },
  ] },
  { scenario: 'AUDIT: a short hidden trip, the challenge waived', toolName: 'manage_ai', arguments: { action: 'audit_stealth', blueprintPath: GUARD, start: at(-2600, -2600), goal: at(-2300, -2600), sneakSpeed: 250, walkSpeed: 500, standHeight: 90, crouchHeight: 45, cell: 60, horizon: 30, requireChallenge: false }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.hiddenRoute.cell', equals: 60, label: 'the cell asked' },
  ] },
  // Light and sound: in the dark the walker is unseen but heard.
  // A roof over the room shadows every sun in the level (the level's own included); the lamps stay under it.
  { scenario: 'Setup: a roof', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: ROOF, location: loc(0, 0, 700), scale: [70, 70, 1], tags: [TAG] }, expected: 'success' },
  // Two lights a Blueprint cannot read all of: the lamp shaped by an IES profile, the panel by a source texture.
  { scenario: 'Setup: an IES profile on the lamp', toolName: 'control_actor', arguments: { action: 'set_component_properties', actorName: `MCP_StealthLamp_${ts}`, componentName: 'LightComponent0', properties: { IESTexture: '/Engine/EngineLightProfiles/90Degree_IES.90Degree_IES' } }, expected: 'success' },
  { scenario: 'Setup: a source texture on the panel', toolName: 'control_actor', arguments: { action: 'set_component_properties', actorName: `MCP_StealthPanel_${ts}`, componentName: 'LightComponent0', properties: { SourceTexture: '/Engine/EngineResources/DefaultTexture.DefaultTexture' } }, expected: 'success' },
  { scenario: 'AUDIT: in the dark the careless walk is heard, not seen', toolName: 'manage_ai', arguments: { action: 'audit_stealth', blueprintPath: GUARD, start: START, goal: GOAL }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.lights', gte: 4, label: 'the lamp, the spot light and the panels' },
    { path: 'structuredContent.result.unreadLights', length: 2, label: 'the IES lamp and the textured panel named as unread' },
    { path: 'structuredContent.result.unreadLights.0.why', includes: 'IES', label: 'the lamp for its profile' },
    { path: 'structuredContent.result.footstepSurfaces', includes: 'SurfaceType3', label: 'footsteps judged on the gravel floor' },
    { path: 'structuredContent.result.wallsHeardThrough', gte: 4, label: 'a noise judged through all three baffles, the last one crossed twice' },
    { path: 'structuredContent.result.rules.conformance.failed', equals: 0, label: 'sight in the dark and hearing agree with the model' },
    { path: 'structuredContent.result.carelessWalk.caught', equals: false, label: 'never seen in the dark' },
    { path: 'structuredContent.result.carelessWalk.heardAt', gte: 0, label: 'but heard' },
    { path: 'structuredContent.result.carelessWalk.suspectedAt', gte: 0, label: 'and suspected' },
    { path: 'structuredContent.result.carelessWalk.peakAlertness', lte: 70, label: 'by sound alone no further than its cap' },
    { path: 'structuredContent.result.rules.challenge.failed', equals: 1, label: 'so the section is no challenge in the dark' },
  ] },
  { scenario: 'Setup: the roof off', toolName: 'control_actor', arguments: { action: 'delete', actorName: ROOF }, expected: 'success' },
  // Kept as a Play test: what the model says each placed guard shows in the running game, judged there.
  { scenario: 'COMPILE: again, the placed guards kept as a Play test', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: GUARD, route: [at(0, -1500), at(0, 1500)], farRange: 2500, gain: 80, surfaceLoudness: { SurfaceType3: 9 }, keepPlayTest: true, playTestHoldSeconds: 5 }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'stealthTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'kept' },
    { path: 'structuredContent.result.playTest.holdSeconds', equals: 5, label: 'held 5 s, as playTestHoldSeconds asks' },
    { path: 'structuredContent.result.playTest.expect', length: 12, label: 'six facts of each guard' },
    { path: 'structuredContent.result.playTest.automationTest', includes: 'EngineWire.Generated.', label: 'also an Automation test' },
  ] },
  { scenario: 'RUN: both guards hold their model in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:stealthTest}'], holdSeconds: 4 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.results.0.assertions.0.samples', gte: 8, label: 'judged at several game times' },
  ] },
  { scenario: 'Setup: the standing guard moved off its post', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: STANDING, location: loc(1500, 3300, 90) }, expected: 'success' },
  { scenario: 'RUN: the kept test catches the moved guard', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:stealthTest}'], holdSeconds: 2 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.results.0.message', includes: STANDING, label: 'on the moved guard' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:stealthTest}' }, expected: 'success' },
  { scenario: 'COMPILE: retuned through every value, proved', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: TUNED, lightAware: true, darkLux: 0.2, litLux: 20, darkFactor: 0.1, ambientLux: 0.05, lightSamples: 5, bodySpan: 0.7, hearing: true, stepLoudness: 64, stepSpeed: 650, quietSpeed: 20, crouchLoudness: -18, surfaceLoudness: { Default: 4, SurfaceType3: -6 }, hearThreshold: 28, hearSpan: 12, wallLoss: 25, hearGain: 30, hearCap: 60, strideLength: 60, eyeHeight: 65, nearRange: 500, farRange: 1800, focusAngle: 25, peripheralAngle: 60, peripheralFactor: 0.4, crouchFactor: 0.6, gain: 50, decay: 10, forgetSeconds: 3, suspiciousAt: 25, alertAt: 90, calmAt: 40, route: [at(-1000, -1000), at(1000, -1000), at(1000, 1000)], patrolSpeed: 120, waitSeconds: 1.5, scanAngle: 30, scanPeriod: 3, phase: 4, start: START, goal: GOAL, sneakSpeed: 280, walkSpeed: 550, standHeight: 88, crouchHeight: 40, cell: 50, horizon: 60, requireChallenge: false }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.routePoints', equals: 3, label: 'a three-point loop' },
  ] },
  { scenario: 'ERROR: an actor that is no pawn', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: PLAIN }, expected: 'error|NOT_A_PAWN_BLUEPRINT' },
  { scenario: 'ERROR: the near range past the far one', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: FRESH, nearRange: 3000, farRange: 1000 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: sound alone past the alarm', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: FRESH, hearCap: 120 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a surface the project has not got', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: FRESH, surfaceLoudness: { NoSuchSurface: 3 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a part of a light sample', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: FRESH, lightSamples: 2.5 }, expected: 'error' },
  { scenario: 'ERROR: the dark brighter than the lit', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: FRESH, darkLux: 50, litLux: 10 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a route leg of no length', toolName: 'manage_ai', arguments: { action: 'compile_stealth', blueprintPath: FRESH, route: [at(0, 0), at(0, 0)] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a guard never compiled', toolName: 'manage_ai', arguments: { action: 'audit_stealth', blueprintPath: FRESH }, expected: 'error|NOT_COMPILED' },
  { scenario: 'ERROR: a start not in the level', toolName: 'manage_ai', arguments: { action: 'audit_stealth', blueprintPath: GUARD, start: `MCP_NoSuchStart_${ts}`, goal: GOAL }, expected: 'error|ACTOR_NOT_FOUND' },
  // A hut 80 m east, out of both guards' range: walls 2.8 m high, a 1.2 m door on its south side, and a roof slab on top
  // that the nav mesh covers too. From inside to just north of the hut the walk is out of the door and round it.
  { scenario: 'Setup: a yard and a hut with a walkable roof', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: `MCP_StealthYard_${ts}`, location: loc(8000, 0, -50), scale: [12, 12, 1] },
    { actorName: `MCP_StealthHutW_${ts}`, location: loc(7690, 0, 140), scale: [0.2, 4.4, 2.8] }, { actorName: `MCP_StealthHutE_${ts}`, location: loc(8310, 0, 140), scale: [0.2, 4.4, 2.8] },
    { actorName: `MCP_StealthHutN_${ts}`, location: loc(8000, 210, 140), scale: [6.4, 0.2, 2.8] },
    { actorName: `MCP_StealthHutS0_${ts}`, location: loc(7915, -210, 140), scale: [4.7, 0.2, 2.8] }, { actorName: `MCP_StealthHutS1_${ts}`, location: loc(8295, -210, 140), scale: [0.5, 0.2, 2.8] },
    { actorName: `MCP_StealthHutRoof_${ts}`, location: loc(8000, 0, 290), scale: [6.6, 4.6, 0.2] },
  ] }, expected: 'success' },
  { scenario: 'Setup: nav mesh bounds over the yard, the roof inside', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: BOUNDS_HUT, location: loc(8000, 0), extent: { x: 700, y: 700, z: 600 } }, expected: 'success' },
  { scenario: 'Setup: build the nav mesh again', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'AUDIT: out of the hut by its door, not over its roof', toolName: 'manage_ai', arguments: { action: 'audit_stealth', blueprintPath: GUARD, start: at(7800, 0), goal: at(7800, 400), requireChallenge: false }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.hiddenRoute.cell', equals: 50, label: 'on 50 cm cells, no wider than the passage the door leaves' },
    { path: 'structuredContent.result.hiddenRoute.found', equals: true, label: 'a route out' },
    { path: 'structuredContent.result.hiddenRoute.length', gte: 1500, label: 'out of the door and round the hut (through the north wall it is 4 m)' },
  ] },
  { scenario: 'Cleanup: the scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success|not found' },
  { scenario: 'Cleanup: the nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: BOUNDS }, expected: 'success|not found' },
  { scenario: 'Cleanup: the yard\'s nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: BOUNDS_HUT }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-stealth', testCases);

#!/usr/bin/env node
// manage_blueprint compile_diegetic_hud and audit_diegetic_hud: a name plate shown over an actor, sized for its text to
// be read at a distance, for the player camera's defaults and for a character's own camera; a prompt with text on
// nothing fails backed; an instance with its plate inside a wall fails clear; a name tag drawn on the screen keeps its
// text's size by the DPI scale, is refused when that is too small or when it is asked to turn, and is shown in Play; a plate that would have to be too wide,
// a HUD never written, a widget that is not there and a Blueprint that is no actor are refused.
// (tests/mcp-tools/core/compile-diegetic-hud.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/DiegeticHud_${ts}`;
const GRUNT = `${DIR}/BP_Grunt`;
const HERO = `${DIR}/BP_Hero`;
const PLATE = `${DIR}/WBP_Plate`;
const BARE = `${DIR}/WBP_Bare`;
const TAG = `MCP_Diegetic_${ts}`;
const O = { x: 320000, y: 0, z: 2000 };
const R = 'structuredContent.result';
const clean = (prefix, rule) => ({ path: `${prefix}.rules.${rule}.failed`, equals: 0, label: `${rule} holds` });

const testCases = [
  // A level of its own, saved and without World Partition: a kept Play test opens it again, and all of it is in play.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Diegetic_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  // The engine's own game mode, whatever the project's default is: a game's mode may put its player elsewhere.
  { scenario: 'Setup: the level plays the engine\'s game mode', toolName: 'manage_level', arguments: { action: 'set_world_settings', gameMode: '/Script/Engine.GameModeBase' }, expected: 'success' },
  { scenario: 'Setup: an actor', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: GRUNT, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a character with a camera', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: HERO, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: its camera', toolName: 'manage_blueprint', arguments: { action: 'add_component', blueprintPath: HERO, componentClass: '/Script/Engine.CameraComponent', componentName: 'Eyes' }, expected: 'success|already exists' },
  { scenario: 'Setup: a plate widget', toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', widgetPath: PLATE }, expected: 'success' },
  { scenario: 'Setup: a bare prompt widget', toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', widgetPath: BARE }, expected: 'success' },
  { scenario: 'Setup: the plate, a name and rank on a dark panel', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: PLATE, tree: {
    type: 'Border', name: 'Plate', color: [0.05, 0.05, 0.07, 1], padding: [12, 6, 12, 6], slot: { anchors: [0, 0, 0, 0], position: [0, 0], autoSize: true },
    children: [{ type: 'VerticalBox', name: 'Rows', children: [
      { type: 'TextBlock', name: 'Name', text: 'Grunt Captain', fontSize: 20, color: [1, 1, 1, 1] },
      { type: 'TextBlock', name: 'Rank', text: 'Elite', fontSize: 14, color: [0.8, 0.8, 0.8, 1] },
    ] }],
  } }, expected: 'success' },
  { scenario: 'Setup: the prompt, text on nothing', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: BARE, tree: {
    type: 'TextBlock', name: 'Floating', text: 'Press E', fontSize: 24, color: [1, 1, 1, 1], slot: { anchors: [0, 0, 0, 0], position: [0, 0], autoSize: true },
  } }, expected: 'success' },
  { scenario: 'ERROR: no HUD yet', toolName: 'manage_blueprint', arguments: { action: 'audit_diegetic_hud', blueprintPath: GRUNT, componentName: 'NamePlate' }, expected: 'error|NOT_COMPILED' },
  { scenario: 'COMPILE: a name plate read to 12 m', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, componentName: 'NamePlate', readDistance: 1200 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    { path: `${R}.smallestText`, equals: 'Rank', label: 'the smallest text sets it' },
    { path: `${R}.legible.1.pixelsAtReadDistance`, gte: 18, label: '18 px at 12 m on the small screen' },
    { path: `${R}.legible.1.legibleTo`, gte: 1200, label: 'legible to the read distance' },
    { path: `${R}.fadeDistance`, equals: 1500, label: 'gone by 15 m' },
    { path: `${R}.facing`, equals: 'camera_yaw', label: 'turns to the camera' },
    clean(`${R}.proof`, 'wiring'), clean(`${R}.proof`, 'fits'), clean(`${R}.proof`, 'backed'),
  ] },
  { scenario: 'COMPILE: sized for the character\'s own camera', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, componentName: 'HeroPlate', readDistance: 1200, cameraBlueprintPath: HERO, offset: [0, 0, 260], facing: 'camera', fadeBand: 0.5, minTextPixels: 16, maxWidth: 800, resolutions: ['2560x1440'] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    { path: `${R}.cameraAspectRatio`, approximately: 1.7778, tolerance: 0.001, label: 'the camera component\'s aspect' },
    { path: `${R}.fieldOfView`, equals: 90, label: 'its field of view' },
    { path: `${R}.fadeDistance`, equals: 1800, label: 'the fade band' },
    { path: `${R}.facing`, equals: 'camera', label: 'turned fully' },
  ] },
  { scenario: 'COMPILE: its draw size, field of view and aspect given', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, componentName: 'WidePlate', readDistance: 900, drawSize: [260, 90], fieldOfView: 70, cameraAspectRatio: 2.3333 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    { path: `${R}.drawSize.0`, equals: 260, label: 'its draw size' },
    { path: `${R}.fieldOfView`, equals: 70, label: 'its field of view' },
    { path: `${R}.cameraAspectRatio`, approximately: 2.3333, tolerance: 0.0001, label: 'its aspect' },
  ] },
  { scenario: 'COMPILE: a fixed prompt whose text stands on the world', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: BARE, componentName: 'Prompt', facing: 'fixed', rotation: [0, 180, 0], offset: [60, 0, 80], readDistance: 600, minTextPixels: 24 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.proof.rules.backed.failed`, equals: 1, label: 'the floating text' },
    clean(`${R}.proof`, 'legible'),
  ] },
  // On the screen: the tag keeps its size at any distance, its text its points times the project's DPI scale (2/3 at 720p).
  { scenario: 'COMPILE: a name tag drawn on the screen over the actor', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, componentName: 'ScreenTag', space: 'screen', offset: [0, 0, 140], readDistance: 2500, minTextPixels: 12 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    { path: `${R}.space`, equals: 'screen', label: 'on the screen' },
    { path: `${R}.scale`, equals: 1, label: 'never scaled' },
    { path: `${R}.legible.0.pixelsAtReadDistance`, approximately: 18.67, tolerance: 0.05, label: '14 pt is 18.67 px at 1080p' },
    { path: `${R}.legible.1.pixelsAtReadDistance`, approximately: 12.44, tolerance: 0.05, label: 'and 12.44 px at 720p' },
    { path: `${R}.fadeDistance`, equals: 3125, label: 'gone by 31 m' },
    clean(`${R}.proof`, 'wiring'), clean(`${R}.proof`, 'fits'), clean(`${R}.proof`, 'legible'), clean(`${R}.proof`, 'backed'),
  ] },
  { scenario: 'ERROR: on the screen 14 pt is under 16 px at 720p', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, componentName: 'ScreenTag', space: 'screen', minTextPixels: 16 }, expected: 'error|TEXT_TOO_SMALL', assertions: [
    { path: 'structuredContent.message', includes: 'Rank (14 pt) is 12.4 px on a 1280x720 screen', label: 'names the text and the screen' },
    { path: 'structuredContent.message', includes: 'at least 19 pt', label: 'and the size that reads' },
  ] },
  { scenario: 'ERROR: a screen tag is not turned', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, componentName: 'ScreenTag', space: 'screen', facing: 'camera' }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'facing turns or sizes a panel in the world', label: 'says why' },
  ] },
  { scenario: 'Setup: a wall', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `MCP_DgWall_${ts}`, location: { x: O.x, y: O.y, z: O.z + 120 }, scale: { x: 0.2, y: 3, z: 3 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: a grunt against it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: GRUNT, actorName: `MCP_DgGrunt_${ts}`, location: { x: O.x + 40, y: O.y, z: O.z }, tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: a grunt in the open', toolName: 'control_actor', arguments: { action: 'spawn', classPath: GRUNT, actorName: `MCP_DgGruntClear_${ts}`, location: { x: O.x + 3000, y: O.y, z: O.z }, tags: [TAG] }, expected: 'success' },
  { scenario: 'AUDIT: the plate in the wall fails clear', toolName: 'manage_blueprint', arguments: { action: 'audit_diegetic_hud', blueprintPath: GRUNT, componentName: 'NamePlate' }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.placed`, equals: 2, label: 'both grunts' },
    { path: `${R}.rules.clear.failed`, equals: 1, label: 'the one at the wall' },
    clean(R, 'legible'),
  ] },
  { scenario: 'AUDIT: the screen tag is inside nothing, the grunt at the wall too', toolName: 'manage_blueprint', arguments: { action: 'audit_diegetic_hud', blueprintPath: GRUNT, componentName: 'ScreenTag' }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
    { path: `${R}.space`, equals: 'screen', label: 'on the screen' },
    { path: `${R}.placed`, equals: 2, label: 'both grunts' },
    clean(R, 'clear'),
  ] },
  // Kept as a Play test: from the player at the level's one Player Start, the grunt 5 m off shows its plate and the one
  // 25 m off, past its fade, does not.
  { scenario: 'Setup: the player starts 5 m from the grunt in the open', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: `MCP_DgStart_${ts}`, location: { x: O.x + 2500, y: O.y, z: O.z + 100 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'COMPILE: again, the placed plates kept as a Play test', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, componentName: 'NamePlate', readDistance: 1200, keepPlayTest: true, playTestHoldSeconds: 3 }, expected: 'success', timeoutMs: 120000, captureResult: { key: 'plateTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.playTest.kept`, equals: true, label: 'kept' },
    { path: `${R}.playTest.holdSeconds`, equals: 3, label: 'held 3 s, as playTestHoldSeconds asks' },
    { path: `${R}.playTest.expect`, length: 2, label: 'one for each grunt' },
  ] },
  { scenario: 'RUN: shown near, hidden far, in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:plateTest}'], holdSeconds: 2 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Setup: the near grunt read only to 1 m', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_DgGruntClear_${ts}`, propertyName: 'NamePlateReadDistance', value: 100 }, expected: 'success' },
  { scenario: 'Setup: and gone by 2 m', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_DgGruntClear_${ts}`, propertyName: 'NamePlateFadeDistance', value: 200 }, expected: 'success' },
  { scenario: 'RUN: the kept test catches its plate hidden', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:plateTest}'], holdSeconds: 2 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.results.0.message`, includes: `MCP_DgGruntClear_${ts}.NamePlate.bVisible`, label: 'on that plate' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:plateTest}' }, expected: 'success' },
  // The screen tag of the grunt 5 m off is shown in the running game (the one by the wall, 24.6 m off, is within the
  // camera's margin of its 25 m read distance and left unjudged).
  { scenario: 'COMPILE: the screen tag kept as a Play test', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, componentName: 'ScreenTag', space: 'screen', offset: [0, 0, 140], readDistance: 2500, minTextPixels: 12, keepPlayTest: true }, expected: 'success', timeoutMs: 120000, captureResult: { key: 'tagTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.playTest.expect`, length: 1, label: 'the grunt in the open' },
  ] },
  { scenario: 'RUN: the screen tag is shown in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:tagTest}'], holdSeconds: 2 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Cleanup: the screen tag test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:tagTest}' }, expected: 'success' },
  { scenario: 'ERROR: too wide to read from 400 m', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, componentName: 'FarPlate', readDistance: 40000 }, expected: 'error|PANEL_TOO_LARGE' },
  { scenario: 'ERROR: a widget that is not there', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: `${DIR}/WBP_None` }, expected: 'error|NOT_FOUND' },
  { scenario: 'ERROR: a camera Blueprint with no camera', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: GRUNT, widgetPath: PLATE, cameraBlueprintPath: GRUNT }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a Blueprint that is no actor', toolName: 'manage_blueprint', arguments: { action: 'compile_diegetic_hud', blueprintPath: PLATE, widgetPath: PLATE }, expected: 'error|NOT_AN_ACTOR_BLUEPRINT' },
  { scenario: 'Cleanup: the scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-diegetic-hud', testCases);

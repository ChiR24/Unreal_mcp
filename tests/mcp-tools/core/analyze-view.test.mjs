#!/usr/bin/env node
// inspect analyze_view: the level viewport's picture judged in numbers. A cube in front of a wall on a floor, far from
// everything else, the camera placed to frame it. The setup spawns through spawn, not the folded spawn_batch, whose
// twin case would stand a second cube inside the first.

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPAnalyzeTag_${ts}`;
const SUBJECT = `MCP_AnalyzeCube_${ts}`;
const CAMERA = { location: { x: 39400, y: 40000, z: 160 }, rotation: { pitch: -5, yaw: 0, roll: 0 } };
const CAMERA_ACTOR = `MCP_AnalyzeCamera_${ts}`;

const testCases = [
  // A level of the suite's own, lit by a sun, a sky and a sky light: the Open World template's landscape streams in or out
  // with the view, and what an earlier suite left in the level could stand in the shot. The blank level first, so the
  // template's unsaved changes are dropped; the lit level is then created from a saved one.
  { scenario: 'Setup: a blank level of its own', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `AnalyzeView_${ts}`, levelPath: '/Game/MCPTest/Levels', useWorldPartition: false, discardUnsaved: true }, expected: 'success' },
  { scenario: 'Setup: a lit level of its own', toolName: 'build_environment', arguments: { action: 'create_lighting_enabled_level', path: '/Game/MCPTest/Levels', levelName: `AnalyzeViewLit_${ts}` }, expected: 'success' },
  // The level's sun turned to light the cube from behind and to the side, so the camera sees a sunlit and a shadowed side.
  { scenario: 'Setup: the sun turned for a key and a fill side', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: 'Sun', rotation: { pitch: -40, yaw: 150, roll: 0 } }, expected: 'success' },
  { scenario: 'Setup: a cube before a wall', toolName: 'control_actor', arguments: { action: 'spawn', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: `MCP_AnalyzeFloor_${ts}`, location: { x: 40000, y: 40000, z: 0 }, scale: [20, 20, 0.2] },
    { actorName: `MCP_AnalyzeWall_${ts}`, location: { x: 40600, y: 40000, z: 500 }, scale: [0.2, 20, 10] },
    { actorName: SUBJECT, location: { x: 40000, y: 40000, z: 60 } },
  ] }, expected: 'success' },
  // A red cube before a grey wall on a grey floor: the colour contrast that draws the eye, in any lighting.
  { scenario: 'Setup: the cube painted red', toolName: 'control_actor', arguments: { action: 'set_material', actorName: SUBJECT, color: '#c62828' }, expected: 'success' },
  { scenario: 'READ: the eye goes to the cube', toolName: 'inspect', arguments: { action: 'analyze_view', subject: SUBJECT, aspects: ['saliency'], ...CAMERA, fov: 90 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.saliency.subject.rank', equals: 1, label: 'the cube draws the most attention' },
    { path: 'structuredContent.result.saliency.top', minLength: 1, label: 'actors ranked by attention' },
  ] },
  { scenario: 'READ: palette and light of the same view', toolName: 'inspect', arguments: { action: 'analyze_view', subject: SUBJECT, aspects: ['palette', 'light'] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.palette.colors', minLength: 1, label: 'a palette' },
    { path: 'structuredContent.result.light.subject.keyFill', gte: 0, label: 'its sunlit side brighter than its shadowed side' },
    { path: 'structuredContent.result.light.histogram', length: 8, label: 'eight lightness bins' },
  ] },
  // Composition: the camera turned away misses the cube, so nothing about its placement is judged; turned back, it is.
  { scenario: 'READ: composition with the cube behind the camera', toolName: 'inspect', arguments: { action: 'analyze_view', subject: SUBJECT, aspects: ['composition'], location: CAMERA.location, rotation: { pitch: -5, yaw: 180, roll: 0 } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.composition.score', equals: 0, label: 'a shot that misses its subject scores 0' },
    { path: 'structuredContent.result.composition.proportion', exists: false, label: 'no placement judged' },
    { path: 'structuredContent.result.composition.notes', minLength: 1, label: 'a note says the subject is out of view' },
  ] },
  { scenario: 'READ: composition of the cube before the wall', toolName: 'inspect', arguments: { action: 'analyze_view', subject: SUBJECT, aspects: ['composition'], ...CAMERA }, expected: 'success', assertions: [
    { path: 'structuredContent.result.composition.subject', equals: SUBJECT, label: 'the cube is judged' },
    { path: 'structuredContent.result.composition.proportion.placement', exists: true, label: 'where it sits' },
    { path: 'structuredContent.result.composition.depth.layers', gte: 2, label: 'the floor before it and the wall behind it' },
    { path: 'structuredContent.result.composition.silhouette.reads', exists: true, label: 'how its outline reads' },
    { path: 'structuredContent.result.composition.score', gte: 1, label: 'a score' },
  ] },
  // A shot's own camera: the view through a camera actor standing where the case above put the viewport.
  { scenario: 'Setup: a camera actor at that view', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.CameraActor', actorName: CAMERA_ACTOR, ...CAMERA, tags: [TAG] }, expected: 'success' },
  { scenario: 'READ: through the camera actor, the eye still goes to the cube', toolName: 'inspect', arguments: { action: 'analyze_view', subject: SUBJECT, aspects: ['saliency'], camera: CAMERA_ACTOR }, expected: 'success', assertions: [
    { path: 'structuredContent.result.saliency.subject.rank', equals: 1, label: 'the cube draws the most attention in the shot' },
  ] },
  { scenario: 'READ: describe_view through the camera actor', toolName: 'inspect', arguments: { action: 'describe_view', camera: CAMERA_ACTOR }, expected: 'success' },
  { scenario: 'READ: audit_materials through the camera actor', toolName: 'inspect', arguments: { action: 'audit_materials', checks: ['pbr'], camera: CAMERA_ACTOR }, expected: 'success' },
  { scenario: 'ERROR: a camera actor and a location at once', toolName: 'inspect', arguments: { action: 'analyze_view', camera: CAMERA_ACTOR, location: CAMERA.location }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'READ: shader cost of the view, the view mode put back', toolName: 'inspect', arguments: { action: 'analyze_view', aspects: ['cost'] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.cost.high', gte: 0, label: 'a share at high cost' },
  ] },
  { scenario: 'Setup: the cube drawn with an unlit material', toolName: 'control_actor', arguments: { action: 'set_material', actorName: SUBJECT, materialPath: '/Engine/EngineDebugMaterials/LevelColorationUnlitMaterial' }, expected: 'success' },
  { scenario: 'READ: no light shades an unlit subject, so it has no key or fill side', toolName: 'inspect', arguments: { action: 'analyze_view', subject: SUBJECT, aspects: ['light'] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.light.subject.keyFillNote', exists: true, label: 'a note instead of a ratio' },
    { path: 'structuredContent.result.light.subject.keyFill', exists: false, label: 'no ratio read off its meaningless normals' },
  ] },
  { scenario: 'ERROR: an unknown aspect', toolName: 'inspect', arguments: { action: 'analyze_view', aspects: ['beauty'] }, expected: 'error' },
  { scenario: 'ERROR: an unknown subject', toolName: 'inspect', arguments: { action: 'analyze_view', subject: `MCP_NoSuchActor_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'DELETE: the red colour instance', toolName: 'manage_asset', arguments: { action: 'delete', paths: ['/Game/Materials/Colors/MI_Color_C62828'], force: true }, expected: 'success|not found' },
];

runToolTests('analyze-view', testCases, {});

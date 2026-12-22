#!/usr/bin/env node
// manage_sequence compile_camera_path and audit_camera_path: two posts walking side by side, held by one camera with no
// cut whose route runs in toric space round a pillar standing where the calm route would go, proved frame by frame by
// the model checker with the walkers' timing drifting; then seeded unsafe fixtures (generate_scenario drops a crate
// between the camera and the walkers) that the audit must catch with the shortest failing play, and that passes once
// any hiding is allowed. A steadier camera (15 deg/s, 2 degrees of roll, half-second keys, 10% hidden) is planned too,
// as are the first three seconds alone (seconds), and the left of the line only with the screen points swapped (with the
// hero framed left it is refused). A flight flown again through another lens is undone in one step, lens and all, and a
// camera that is one of the subjects is refused. A wall the sequence moves into the shot is judged where it plays, and
// a drawn dynamic mesh with no collision is measured. A cable laid on a spline across the walkers' way with no collision
// is drawn but not read, and a pillar the sequence hides and shows is not played: both leave the proof inconclusive,
// named in why.
// (tests/mcp-tools/utility/compile-camera-path.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const R = 'structuredContent.result';
const TAG = `MCPPathTag_${ts}`;
const HERO = `MCP_PathHero_${ts}`;
const RIVAL = `MCP_PathRival_${ts}`;
const FLOOR = `MCP_PathFloor_${ts}`;
const PILLAR = `MCP_PathPillar_${ts}`;
const CAM = `MCP_PathCam_${ts}`;
const WALL = `MCP_PathWall_${ts}`;
const SHELL = `MCP_PathShell_${ts}`;
const CABLE = `MCP_PathCable_${ts}`;
const FOLDER = '/Game/MCPTest/AuthoringAssets';
const SEQ_NAME = `SEQ_Path_${ts}`;
const SEQ = `${FOLDER}/${SEQ_NAME}`;
const X = 90000, Y = 90000;
const WALKERS = [HERO, RIVAL];
const WALL_AWAY = { x: X + 150, y: Y + 20000, z: 80 };
const WALL_PLAYED = { x: X + 150, y: Y + 345, z: 80 };
const CRATES = {
  name: `McpPathCrates_${ts}`,
  region: { min: { x: X + 120, y: Y + 330, z: 0 }, max: { x: X + 180, y: Y + 360, z: 300 } },
  objects: [{ id: 'crate', mesh: '/Engine/BasicShapes/Cube', count: [1, 1], yaw: [0, 0], scale: [1.6, 1.6], tags: [TAG] }],
  require: [],
};

const testCases = [
  { scenario: 'Camera path unit test', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.Sequence.CameraPath', maxTests: 5, timeoutSeconds: 120 }, expected: 'success', assertions: [
    { path: `${R}.tests`, minLength: 1, label: 'ran' },
    { path: `${R}.allPassed`, equals: true, label: 'passed' },
  ] },
  { scenario: 'Setup: a floor, two walkers and a pillar', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cylinder', tags: [TAG] }, actors: [
    { actorName: FLOOR, classPath: '/Engine/BasicShapes/Cube', location: { x: X + 150, y: Y + 600, z: -10 }, scale: [60, 60, 0.2] },
    { actorName: HERO, location: { x: X, y: Y, z: 100 }, scale: [0.6, 0.6, 1.8] },
    { actorName: RIVAL, location: { x: X + 300, y: Y, z: 100 }, scale: [0.6, 0.6, 1.8] },
    { actorName: PILLAR, classPath: '/Engine/BasicShapes/Cube', location: { x: X + 150, y: Y + 1640, z: 250 }, scale: [2.5, 2.5, 5] },
  ] }, expected: 'success' },
  { scenario: 'Setup: a six-second sequence', toolName: 'manage_sequence', arguments: { action: 'create', name: SEQ_NAME, path: FOLDER, frameRate: 24, durationFrames: 144 }, expected: 'success' },
  { scenario: 'Setup: the walkers bound', toolName: 'manage_sequence', arguments: { action: 'add_actors', path: SEQ, actorNames: WALKERS }, expected: 'success' },
  ...WALKERS.flatMap((name, i) => [0, 144].map((frame) => ({
    scenario: `Setup: ${i ? 'the rival' : 'the hero'} walks six metres (frame ${frame})`, toolName: 'manage_sequence',
    arguments: { action: 'add_keyframe', path: SEQ, actorName: name, property: 'Location', frame, value: { x: X + 300 * i, y: Y + (frame ? 600 : 0), z: 100 } }, expected: 'success',
  }))),
  { scenario: 'ERROR: one subject', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: [HERO] }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: a subject not in the level', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: [HERO, `MCP_NoSuch_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: screen points on top of each other', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, screenA: [0, 0], screenB: [0.05, 0] }, expected: 'error|INVALID_ARGUMENT' },
  // Screen points 1.8 apart through an 18 mm lens see the walkers 61 degrees apart: every such camera is within 3.4 m
  // of one of them, so none keeps 5 m from both.
  { scenario: 'ERROR: wide screen points no camera can hold five metres off', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, screenA: [-0.9, 0], screenB: [0.9, 0], focalLength: 18, clearanceCm: 500, dryRun: true }, expected: 'error|NO_SAFE_PATH' },
  // From the right of the line from the hero to the rival the hero stands left of the rival in the frame, from the left
  // right of it: the left side with the hero framed left only exists upside down, so it is refused up front, and swapping
  // the screen points plans the left side (behind the walkers, away from the pillar).
  { scenario: 'ERROR: the left side with the hero framed left of the rival', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, side: 'left', dryRun: true }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'swap screenA and screenB', label: 'the reply says how to get the left side' },
  ] },
  { scenario: 'READ: the left side with the screen points swapped', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, side: 'left', screenA: [0.333, 0.1], screenB: [-0.333, 0.1], camera: CAM, dryRun: true }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.side`, equals: 'left', label: 'the side asked' },
    { path: `${R}.maxRollDegrees`, lte: 5, label: 'upright' },
    { path: `${R}.dryRun`, equals: true, label: 'nothing written' },
  ] },
  { scenario: 'READ: dryRun plans round the pillar without writing', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, side: 'right', camera: CAM, dryRun: true }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.dryRun`, equals: true, label: 'nothing written' },
    { path: `${R}.minClearanceCm`, gte: 40, label: 'never nearer than the clearance' },
    { path: `${R}.maxOccluded`, lte: 0.25, label: 'neither walker hidden' },
    { path: `${R}.solver.blocked`, gte: 1, label: 'the pillar blocked places' },
    { path: `${R}.solver.clearanceMeshes`, gte: 2, label: 'rendered geometry measured by the spatial core' },
    { path: `${R}.side`, equals: 'right', label: 'the side asked' },
  ] },
  { scenario: 'READ: a steadier camera (turning at most 15 deg/s, rolling at most 2 degrees, keyed every half second, no walker over 10% hidden)', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, side: 'right', camera: CAM, maxTurnDegreesPerSecond: 15, maxRollDegrees: 2, stepSeconds: 0.5, maxOccluded: 0.1, dryRun: true }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.samples`, equals: 13, label: 'six seconds keyed every half second' },
    { path: `${R}.maxRollDegrees`, lte: 2, label: 'never rolled past 2 degrees' },
    { path: `${R}.maxOccluded`, lte: 0.1, label: 'no walker over 10% hidden' },
    { path: `${R}.minClearanceCm`, gte: 40, label: 'never nearer than the clearance' },
  ] },
  { scenario: 'READ: an explicit duration (the first three seconds of six) keyed every half second', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, side: 'right', camera: CAM, seconds: 3, stepSeconds: 0.5, dryRun: true }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.seconds`, equals: 3, label: 'the duration asked, not the sequence\'s six seconds' },
    { path: `${R}.samples`, equals: 7, label: 'three seconds keyed every half second' },
    { path: `${R}.dryRun`, equals: true, label: 'nothing written' },
  ] },
  { scenario: 'COMPILE: one camera, no cut, proved with the walkers drifting', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, side: 'right', camera: CAM, drift: 3 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'the camera as written is safe' },
    { path: `${R}.proof.safe`, equals: true, label: 'no play reaches an unsafe state' },
    { path: `${R}.proof.exhausted`, equals: true, label: 'every (frame, drift) searched' },
    { path: `${R}.proof.states`, gte: 144, label: 'a state per frame and drift' },
    { path: `${R}.framingStray`, lte: 0.1, label: 'the framing holds between keys' },
    { path: `${R}.cameraCut`, equals: true, label: 'one cut to the camera' },
    { path: `${R}.undo.undoable`, equals: true, label: 'one undo step' },
  ] },
  { scenario: 'AUDIT: the written camera is safe', toolName: 'manage_sequence', arguments: { action: 'audit_camera_path', sequencePath: SEQ, camera: CAM, subjects: WALKERS, drift: 3 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'safe', label: 'safe' },
    { path: `${R}.firstFrame`, equals: 0, label: 'from the first frame' },
    { path: `${R}.endFrame`, equals: 144, label: 'to the last' },
  ] },
  // The lens is set in the flight's own undo step: undoing a flight flown again onto the camera gives back its lens.
  { scenario: 'COMPILE: flown again onto the camera through a 50 mm lens', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, side: 'right', camera: CAM, focalLength: 50, drift: 0 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.cameraCut`, equals: true, label: 'one cut to the camera' },
  ] },
  { scenario: 'READ: the camera has the 50 mm lens', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: CAM, componentName: 'CameraComponent', propertyName: 'CurrentFocalLength' }, expected: 'success', assertions: [
    { path: `${R}.data.value`, equals: 50, label: '50 mm' },
  ] },
  { scenario: 'UNDO: undo takes the second flight back', toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success', assertions: [
    { path: `${R}.transaction`, equals: 'Fly Through', label: 'the flight\'s one undo step' },
  ] },
  { scenario: 'READ: and with it the lens', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: CAM, componentName: 'CameraComponent', propertyName: 'CurrentFocalLength' }, expected: 'success', assertions: [
    { path: `${R}.data.value`, equals: 35, label: 'back to 35 mm' },
  ] },
  // The lens holds a focal length to its own range when set: a path planned through one it cannot take is refused.
  { scenario: 'Setup: the camera\'s lens no longer than 40 mm', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: CAM, componentName: 'CameraComponent', propertyName: 'LensSettings.MaxFocalLength', value: 40 }, expected: 'success' },
  { scenario: 'ERROR: a 50 mm path through a lens no longer than 40 mm', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: WALKERS, side: 'right', camera: CAM, focalLength: 50, dryRun: true }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'outside the lens', label: 'the lens range named' },
  ] },
  { scenario: 'ERROR: a camera that is one of the subjects', toolName: 'manage_sequence', arguments: { action: 'compile_camera_path', sequencePath: SEQ, subjects: [HERO, CAM], camera: CAM, dryRun: true }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'one of the subjects', label: 'its own motion would be replaced' },
  ] },
  // A wall the sequence moves: it stands far off in the editor, and the sequence holds it between the camera and the
  // walkers, where the crate below stands. The audit judges it where the sequence has it, not where the editor has it.
  { scenario: 'Setup: a wall far from the path in the editor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: WALL, location: WALL_AWAY, scale: [1.6, 1.6, 1.6], tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: the wall bound to the sequence', toolName: 'manage_sequence', arguments: { action: 'add_actors', path: SEQ, actorNames: [WALL] }, expected: 'success' },
  ...[0, 144].map((frame) => ({
    scenario: `Setup: the sequence holds the wall between the camera and the walkers (frame ${frame})`, toolName: 'manage_sequence',
    arguments: { action: 'add_keyframe', path: SEQ, actorName: WALL, property: 'Location', frame, value: WALL_PLAYED }, expected: 'success',
  })),
  { scenario: 'Setup: the wall back where it stands in the editor', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: WALL, location: WALL_AWAY }, expected: 'success' },
  { scenario: 'AUDIT: the wall the sequence moves into the shot fails it', toolName: 'manage_sequence', arguments: { action: 'audit_camera_path', sequencePath: SEQ, camera: CAM, subjects: WALKERS, drift: 0 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsafe', label: 'unsafe: judged where the sequence has it' },
    { path: `${R}.failure`, exists: true, label: 'the failure named' },
  ] },
  { scenario: 'DELETE: the moving wall', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [WALL] }, expected: 'success' },
  // A dynamic mesh with no collision round the whole scene: drawn, so the camera inside it clips, though no query sees it.
  { scenario: 'Setup: a dynamic mesh box round the scene', toolName: 'manage_geometry', arguments: { action: 'create_box', name: SHELL, dimensions: { x: 8000, y: 8000, z: 2400 }, location: { x: X + 150, y: Y + 600, z: -400 } }, expected: 'success' },
  { scenario: 'Setup: the box collides with nothing', toolName: 'control_actor', arguments: { action: 'set_actor_collision', actorName: SHELL, collisionEnabled: false }, expected: 'success' },
  { scenario: 'AUDIT: a camera inside a drawn dynamic mesh with no collision clips', toolName: 'manage_sequence', arguments: { action: 'audit_camera_path', sequencePath: SEQ, camera: CAM, subjects: WALKERS, drift: 0 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsafe', label: 'unsafe: the dynamic mesh is measured' },
    { path: `${R}.failure.kind`, equals: 'clip', label: 'clipping' },
    { path: `${R}.trace`, length: 1, label: 'from the first frame' },
  ] },
  { scenario: 'DELETE: the box', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [SHELL] }, expected: 'success' },
  // A cable on the floor across the walkers' way, drawn by spline meshes and colliding with nothing: no query sees it and
  // the clearance read takes each mesh as modelled, not as the spline bends it, so the audit cannot call the path safe.
  { scenario: 'Setup: a cable laid on the floor across the walkers\' way', toolName: 'build_environment', arguments: { action: 'create_cable_spline', name: CABLE, location: { x: X - 200, y: Y + 300, z: 6 }, points: [{ position: { x: 0, y: 0, z: 0 } }, { position: { x: 350, y: 0, z: 0 } }, { position: { x: 700, y: 0, z: 0 } }] }, expected: 'success', assertions: [
    { path: `${R}.meshSegments`, equals: 2, label: 'two spans drawn' },
  ] },
  { scenario: 'Setup: the cable collides with nothing', toolName: 'control_actor', arguments: { action: 'set_actor_collision', actorName: CABLE, collisionEnabled: false }, expected: 'success' },
  { scenario: 'AUDIT: a spline-drawn cable with no collision near the path is not measured, so the proof is inconclusive', toolName: 'manage_sequence', arguments: { action: 'audit_camera_path', sequencePath: SEQ, camera: CAM, subjects: WALKERS, drift: 0 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'inconclusive', label: 'inconclusive, not safe' },
    { path: `${R}.why`, includes: CABLE, label: 'why names the cable' },
    { path: `${R}.why`, includes: 'SplineMeshComponent', label: 'and its spline mesh' },
  ] },
  { scenario: 'DELETE: the cable', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [CABLE] }, expected: 'success' },
  { scenario: 'AUDIT: a clearance the floor breaks fails at once', toolName: 'manage_sequence', arguments: { action: 'audit_camera_path', sequencePath: SEQ, camera: CAM, subjects: WALKERS, clearanceCm: 500, drift: 0 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'unsafe', label: 'unsafe' },
    { path: `${R}.failure.kind`, equals: 'clip', label: 'clipping' },
    { path: `${R}.trace`, length: 1, label: 'the shortest failing play is the first frame' },
  ] },
  { scenario: 'FIXTURE: a seeded crate dropped between the camera and the walkers', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', scenario: CRATES, seed: 11, variants: 1 }, expected: 'success', assertions: [
    { path: `${R}.outcome`, equals: 'spawned', label: 'the fixture drawn' },
  ] },
  { scenario: 'AUDIT: the crate hides the walkers, and the shortest failing play says when', toolName: 'manage_sequence', arguments: { action: 'audit_camera_path', sequencePath: SEQ, camera: CAM, subjects: WALKERS, drift: 0 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsafe', label: 'unsafe' },
    { path: `${R}.failure.kind`, equals: 'occluded', label: 'a walker hidden' },
    { path: `${R}.trace.0.frame`, equals: 0, label: 'the play starts at the first frame' },
  ] },
  { scenario: 'AUDIT: told any share of a walker may be hidden, the crate no longer fails it', toolName: 'manage_sequence', arguments: { action: 'audit_camera_path', sequencePath: SEQ, camera: CAM, subjects: WALKERS, drift: 0, maxOccluded: 1 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'safe', label: 'safe: hiding was the only failure' },
  ] },
  { scenario: 'AUDIT: with drift the crate is found no later', toolName: 'manage_sequence', arguments: { action: 'audit_camera_path', sequencePath: SEQ, camera: CAM, subjects: WALKERS, drift: 4 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsafe', label: 'still unsafe' },
    { path: `${R}.failure.kind`, equals: 'occluded', label: 'a walker hidden' },
  ] },
  // The sequence hides the pillar for two seconds and shows it again. The check does not play visibility, so with any
  // hiding allowed (the crate no longer fails it) the play is neither safe nor failing: inconclusive, naming the pillar.
  { scenario: 'Setup: the pillar bound to the sequence', toolName: 'manage_sequence', arguments: { action: 'add_actors', path: SEQ, actorNames: [PILLAR] }, expected: 'success' },
  { scenario: 'Setup: the sequence hides the pillar from frame 48 and shows it again at frame 96', toolName: 'manage_sequence', arguments: { action: 'add_keyframe', path: SEQ, actorName: PILLAR, property: 'Visibility', keys: [{ frame: 0, value: true }, { frame: 48, value: false }, { frame: 96, value: true }] }, expected: 'success' },
  { scenario: 'AUDIT: a pillar the sequence hides and shows near the path is not played, so the proof is inconclusive', toolName: 'manage_sequence', arguments: { action: 'audit_camera_path', sequencePath: SEQ, camera: CAM, subjects: WALKERS, drift: 0, maxOccluded: 1 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'inconclusive', label: 'inconclusive, not safe' },
    { path: `${R}.why`, includes: PILLAR, label: 'why names the pillar' },
    { path: `${R}.why`, includes: 'shows or hides', label: 'as shown or hidden by the sequence' },
  ] },
  { scenario: 'Cleanup: delete the sequence', toolName: 'manage_asset', arguments: { action: 'delete', path: SEQ, force: true }, expected: 'success|not found' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'DELETE: the camera', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [CAM] }, expected: 'success|not found' },
];

runToolTests('compile-camera-path', testCases, {});

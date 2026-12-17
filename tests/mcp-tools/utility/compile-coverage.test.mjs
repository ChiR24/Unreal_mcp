#!/usr/bin/env node
// manage_sequence compile_coverage: a two-person scene covered beat by beat with camera setups placed for it and cut
// between them by CP-SAT, never across the line between the two and never a jump cut; proved by the same continuity
// rules, and again by audit_sequence on the written sequence; then rendered through the Movie Render Graph and read back,
// each cut's frame matched to its own camera. Two posts facing each other, a post shut in a box no camera sees, and a
// twelve-second sequence of this run's own, in a lit level of its own (a sun, a sky atmosphere and a real-time sky
// light) under an afternoon lighting mood (its manual exposure is what the render and the read-back captures draw at).
// Setups priced high keep the edit to one or two; free, each beat gets its own best. A run again replaces the cameras
// of the first, and a camera name another actor answers to is ACTOR_NAME_TAKEN.
// (tests/mcp-tools/utility/compile-coverage.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const R = 'structuredContent.result';
const TAG = `MCPCoverTag_${ts}`;
const HERO = `MCP_CoverHero_${ts}`;
const RIVAL = `MCP_CoverRival_${ts}`;
const SHUT = `MCP_CoverShut_${ts}`;
const BOX = `MCP_CoverBox_${ts}`;
const FOLDER = '/Game/MCPTest/AuthoringAssets';
const SEQ_NAME = `SEQ_Cover_${ts}`;
const SEQ = `${FOLDER}/${SEQ_NAME}`;
const PREFIX = `MCP_Cover_${ts}`;
const TAKEN = `MCP_CoverTaken_${ts}`;
const JOB = `MCP_CoverRender_${ts}`;
const FRAMES_DIR = `Saved/MCPTest/CoverRender_${ts}`;
const FRAMES = `{project_dir}/${FRAMES_DIR}`;
const LEVEL = `/Game/MCPTest/CoverLevel_${ts}`;
const BEATS = [
  { start: 0, end: 3 },
  { start: 3, end: 5, subjects: [RIVAL] },
  { start: 5, end: 7, subjects: [HERO], size: 'close' },
  { start: 7, end: 9, subjects: [RIVAL, HERO] },
  { start: 9, end: 12 },
];
const proved = (prefix) => [
  { path: `${prefix}.proof.beatsCovered`, equals: BEATS.length, label: 'every beat covered' },
  { path: `${prefix}.proof.crossings`, equals: 0, label: 'no cut across the line' },
  { path: `${prefix}.proof.jumps`, equals: 0, label: 'no jump cut' },
  { path: `${prefix}.proof.flips`, equals: 0, label: 'no screen-direction flip' },
  { path: `${prefix}.verdict`, equals: 'pass', label: 'pass' },
];

const testCases = [
  { scenario: 'Coverage set-cover unit test', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.Sequence.Coverage', maxTests: 5, timeoutSeconds: 120 }, expected: 'success', assertions: [
    { path: `${R}.tests`, minLength: 1, label: 'ran' },
    { path: `${R}.allPassed`, equals: true, label: 'passed' },
  ] },
  { scenario: 'Setup: a lit level of its own', toolName: 'build_environment', arguments: { action: 'create_lighting_enabled_level', path: LEVEL, discardUnsaved: true }, expected: 'success' },
  { scenario: 'Setup: two posts facing each other, and a post shut in a box', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cylinder', tags: [TAG] }, actors: [
    { actorName: HERO, location: { x: 70000, y: 69850, z: 100 }, rotation: { pitch: 0, yaw: 90, roll: 0 }, scale: [0.6, 0.6, 1.8] },
    { actorName: RIVAL, location: { x: 70000, y: 70150, z: 100 }, rotation: { pitch: 0, yaw: -90, roll: 0 }, scale: [0.6, 0.6, 1.8] },
    { actorName: SHUT, location: { x: 71500, y: 71500, z: 60 }, scale: [0.4, 0.4, 0.8] },
    { actorName: BOX, classPath: '/Engine/BasicShapes/Cube', location: { x: 71500, y: 71500, z: 160 }, scale: [3, 3, 3] },
  ] }, expected: 'success' },
  // A lighting mood holds the level at a manual exposure (a sun of tens of thousands of lux, about -12 stops): the render
  // draws at it, and the read-back captures must too, so the readback below proves them drawn at the level's exposure.
  { scenario: 'Setup: an afternoon light over the posts, at a manual exposure every view of the level draws at', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'afternoon', latitude: 45, date: '2026-06-21', viewLocation: [69300, 69700, 300], viewRotation: [-12, 25, 0], fieldOfView: 60 }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.exposureBias`, lte: -6, label: 'a manual exposure far from the project default' },
  ] },
  { scenario: 'Setup: a twelve-second sequence', toolName: 'manage_sequence', arguments: { action: 'create', name: SEQ_NAME, path: FOLDER, frameRate: 24, durationFrames: 288 }, expected: 'success' },
  { scenario: 'ERROR: a beat past the playback range', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, RIVAL], beats: [{ start: 10, end: 14 }] }, expected: 'error|INVALID_ARGUMENT' },
  // 0.01 s to 0.03 s lies between the first two frames at 24 fps: it plays no frame of its own to cut to.
  { scenario: 'ERROR: a beat that plays no frame', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, RIVAL], beats: [{ start: 0.01, end: 0.03 }] }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'plays no frame', label: 'the reply says why' },
  ] },
  { scenario: 'ERROR: a beat subject not in the scene', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, RIVAL], beats: [{ start: 0, end: 2, subjects: [SHUT] }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: an unknown subject', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, `MCP_NoSuch_${ts}`], beats: [{ start: 0, end: 2 }] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a subject no camera sees', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [SHUT], beats: [{ start: 0, end: 2 }] }, expected: 'error|NO_COVERAGE' },
  { scenario: 'READ: dryRun plans and proves without writing', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, RIVAL], beats: BEATS, cameraPrefix: PREFIX, dryRun: true }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.dryRun`, equals: true, label: 'nothing written' },
    { path: `${R}.solver.status`, equals: 'optimal', label: 'CP-SAT proved the edit optimal' },
    // The posts hold still, so a shot two beats ask alike is one setup: 30 for the opening two-subject beat, the rival's
    // six wide singles and the fourth beat's two two-shots with the rival first; the rest are shots asked before.
    { path: `${R}.setupsConsidered`, gte: 30, label: 'setups spread round the scene' },
    { path: `${R}.setupsConsidered`, lte: 38, label: 'each distinct shot placed once: the closing beat, posed as the opening one, adds none' },
    { path: `${R}.solver.forbiddenCuts`, gte: 1, label: 'cuts the rules forbid were excluded' },
    { path: `${R}.proof.asWritten`, equals: false, label: 'the plan judged' },
    ...proved(R),
  ] },
  { scenario: 'READ: setups priced as a whole beat\'s framing a hundred times over, the edit keeps to one or two', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, RIVAL], beats: BEATS, cameraPrefix: PREFIX, setupCost: 100, dryRun: true }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.solver.status`, equals: 'optimal', label: 'CP-SAT proved the edit optimal' },
    { path: `${R}.setupsUsed`, lte: 2, label: 'at most two setups' },
    ...proved(R),
  ] },
  { scenario: 'READ: free setups, each beat framed by its best', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, RIVAL], beats: BEATS, cameraPrefix: PREFIX, setupCost: 0, dryRun: true }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.setupsUsed`, gte: 2, label: 'the rival alone and the hero close framed apart' },
    ...proved(R),
  ] },
  { scenario: 'COMPILE: the coverage is written and proved', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, RIVAL], beats: BEATS, cameraPrefix: PREFIX }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.proof.asWritten`, equals: true, label: 'the written cameras judged' },
    { path: `${R}.setupsUsed`, gte: 2, label: 'more than one setup' },
    { path: `${R}.setupsUsed`, lte: BEATS.length, label: 'no more setups than beats' },
    { path: `${R}.cuts`, equals: 2, label: 'cut only where a beat asks for another framing: to the hero close and back' },
    { path: `${R}.shots.0.camera`, includes: PREFIX, label: 'cameras spawned under the prefix' },
    { path: `${R}.undo.undoable`, equals: true, label: 'one undo step' },
    ...proved(R),
  ] },
  { scenario: 'COMPILE: run again, the first run\'s cameras are replaced, not stacked beside the new ones', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, RIVAL], beats: BEATS, cameraPrefix: PREFIX }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.replacedCameras`, minLength: 2, label: 'the earlier cameras went in the same step' },
    { path: `${R}.replacedCameras.0`, includes: PREFIX, label: 'they were this sequence\'s coverage cameras' },
    { path: `${R}.shots.0.camera`, includes: PREFIX, label: 'the new cameras under the same prefix' },
    { path: `${R}.cuts`, equals: 2, label: 'the same edit' },
    { path: `${R}.undo.undoable`, equals: true, label: 'one undo step' },
    ...proved(R),
  ] },
  { scenario: 'Setup: another actor already labelled as a camera the coverage would spawn', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `${TAKEN}_1`, location: { x: 72500, y: 72500, z: 50 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'ERROR: a camera name another actor answers to', toolName: 'manage_sequence', arguments: { action: 'compile_coverage', sequencePath: SEQ, subjects: [HERO, RIVAL], beats: [{ start: 0, end: 3 }], cameraPrefix: TAKEN }, expected: 'error|ACTOR_NAME_TAKEN', timeoutMs: 600000 },
  { scenario: 'AUDIT: audit_sequence finds the written cuts clean', toolName: 'manage_sequence', arguments: { action: 'audit_sequence', sequencePath: SEQ, subjects: [HERO, RIVAL], checks: ['continuity'] }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'clean', label: 'no continuity defect' },
    { path: `${R}.cuts`, minLength: 1, label: 'cuts judged' },
  ] },
  { scenario: 'RENDER: a Movie Render Graph job for the sequence', toolName: 'manage_sequence', arguments: { action: 'create_render_job', sequencePath: SEQ, renderJobName: JOB, renderGraph: true, outputDirectory: FRAMES, outputFormat: 'png', width: 512, height: 288 }, expected: 'success', assertions: [
    { path: `${R}.renderGraph`, includes: '/Game/EngineWire/RenderGraphs/MRG_', label: 'the job renders from a compiled graph' },
  ] },
  { scenario: 'RENDER: the sequence rendered through the graph', toolName: 'manage_sequence', arguments: { action: 'start_render', renderJobName: JOB, onlyJob: true, useCurrentLevel: true, renderTimeoutMs: 1500000 }, expected: 'success', awaitTask: true, timeoutMs: 1600000 },
  { scenario: 'ERROR: the render check without its frames', toolName: 'manage_sequence', arguments: { action: 'audit_sequence', sequencePath: SEQ, checks: ['render'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: frames from a folder that is not there', toolName: 'manage_sequence', arguments: { action: 'audit_sequence', sequencePath: SEQ, checks: ['render'], framesDir: `{project_dir}/Saved/MCPTest/NoSuch_${ts}` }, expected: 'error|FRAMES_NOT_FOUND' },
  { scenario: 'READBACK: each cut renders from its own camera', toolName: 'manage_sequence', arguments: { action: 'audit_sequence', sequencePath: SEQ, checks: ['render'], framesDir: FRAMES }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'clean', label: 'every cut read back' },
    { path: 'structuredContent.message', includes: '3 cut(s) read back from the render', label: 'all three shots compared, the camera that plays twice both times' },
    { path: `${R}.defects`, equals: 0, label: 'no cut reads as another camera or differs' },
    { path: `${R}.renders.0.matched`, equals: true, label: 'the first cut is its own camera' },
    { path: `${R}.renders.0.frames`, length: 3, label: 'three frames of the cut judged' },
  ] },
  { scenario: 'READBACK: at a looser 0.4 mean FLIP every cut still reads back', toolName: 'manage_sequence', arguments: { action: 'audit_sequence', sequencePath: SEQ, checks: ['render'], framesDir: FRAMES, renderFlipThreshold: 0.4 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'clean', label: 'every cut read back' },
    { path: `${R}.renderFlipThreshold`, equals: 0.4, label: 'the threshold given' },
  ] },
  { scenario: 'Setup: the first coverage camera turned away after the render', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: `${PREFIX}_1`, rotation: { pitch: 60, yaw: 0, roll: 0 } }, expected: 'success' },
  { scenario: 'READBACK: a camera moved since the render no longer reads as its cuts', toolName: 'manage_sequence', arguments: { action: 'audit_sequence', sequencePath: SEQ, checks: ['render'], framesDir: FRAMES }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'issues', label: 'the render no longer matches' },
  ] },
  { scenario: 'Cleanup: the render job and its graph', toolName: 'manage_sequence', arguments: { action: 'remove_render_job', renderJobName: JOB }, expected: 'success', assertions: [
    { path: `${R}.deletedRenderGraphs`, length: 1, label: 'the compiled graph went with the job' },
  ] },
  { scenario: 'Cleanup: delete the sequence', toolName: 'manage_asset', arguments: { action: 'delete', path: SEQ, force: true }, expected: 'success|not found' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'DELETE: the coverage cameras', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [1, 2, 3, 4, 5].map((i) => `${PREFIX}_${i}`) }, expected: 'success|not found' },
  { scenario: 'Cleanup: the rendered frames', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: FRAMES_DIR }, expected: 'success' },
  // An open level is never deleted: the engine's entry level opens in its place, the run's leftovers dropped with it.
  { scenario: 'Cleanup: leave the run\'s level', toolName: 'control_editor', arguments: { action: 'open_level', levelPath: '/Engine/Maps/Entry', discardUnsaved: true }, expected: 'success' },
  { scenario: 'Cleanup: the run\'s level', toolName: 'manage_level', arguments: { action: 'delete', levelPath: LEVEL }, expected: 'success' },
];

runToolTests('compile-coverage', testCases, {});

#!/usr/bin/env node
// inspect describe_view saveAs / compareWith (what changed in the picture since a saved frame) and points tolerance.
// A cube in front of a wall on a floor, far from everything else, the camera placed to frame it.

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPViewChangeTag_${ts}`;
const FLOOR = `MCP_ViewChangeFloor_${ts}`;
const SUBJECT = `MCP_ViewChangeCube_${ts}`;
const BEFORE = `before_${ts}`;
// The field of view is pinned too: the viewport keeps whatever an earlier suite left.
const CAMERA = { location: { x: 54400, y: 55000, z: 160 }, rotation: { pitch: -5, yaw: 0, roll: 0 }, fov: 90 };

const testCases = [
  // A level of the suite's own, lit by one sun (turned to give the cube a sunlit and a shadowed side), a sky and a sky
  // light: whatever level was open could hold a second sun competing for the shadows, a streamed landscape or what an
  // earlier suite left. The blank level first drops the open level's unsaved changes; the lit level is made from it.
  { scenario: 'Setup: a blank level of its own', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `ViewChange_${ts}`, levelPath: '/Game/MCPTest/Levels', useWorldPartition: false, discardUnsaved: true }, expected: 'success' },
  { scenario: 'Setup: a lit level of its own', toolName: 'build_environment', arguments: { action: 'create_lighting_enabled_level', path: '/Game/MCPTest/Levels', levelName: `ViewChangeLit_${ts}` }, expected: 'success' },
  { scenario: 'Setup: the sun turned for a sunlit and a shadowed side', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: 'Sun', rotation: { pitch: -40, yaw: 150, roll: 0 } }, expected: 'success' },
  { scenario: 'Setup: a cube before a wall', toolName: 'control_actor', arguments: { action: 'spawn', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: FLOOR, location: { x: 55000, y: 55000, z: 0 }, scale: [20, 20, 0.2] },
    { actorName: `MCP_ViewChangeWall_${ts}`, location: { x: 55600, y: 55000, z: 500 }, scale: [0.2, 20, 10] },
    { actorName: SUBJECT, location: { x: 55000, y: 55000, z: 60 } },
  ] }, expected: 'success' },
  { scenario: 'READ: the frame kept under a name', toolName: 'inspect', arguments: { action: 'describe_view', saveAs: BEFORE, ...CAMERA }, expected: 'success', assertions: [
    { path: 'structuredContent.result.savedAs', equals: BEFORE, label: 'kept under its name' },
  ] },
  { scenario: 'READ: nothing changed, so no region changed', toolName: 'inspect', arguments: { action: 'describe_view', compareWith: BEFORE }, expected: 'success', assertions: [
    { path: 'structuredContent.result.change.regionCount', equals: 0, label: 'the renderer\'s own noise is no change' },
  ] },
  { scenario: 'UPDATE: the cube moved out of the shot', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: SUBJECT, location: { x: 55000, y: 58000, z: 60 } }, expected: 'success' },
  { scenario: 'READ: the change is where the cube was', toolName: 'inspect', arguments: { action: 'describe_view', compareWith: BEFORE }, expected: 'success', assertions: [
    { path: 'structuredContent.result.change.regionCount', gte: 1, label: 'a region changed' },
    // The cube's shadow leaving the floor is a change too, and can be the larger region.
    { path: 'structuredContent.result.change.regions', includesObject: { before: { 0: { name: SUBJECT } } }, label: 'a region where the cube was drawn' },
  ] },
  { scenario: 'ERROR: a comparison from another camera', toolName: 'inspect', arguments: { action: 'describe_view', compareWith: BEFORE, location: { x: 54000, y: 55000, z: 160 } }, expected: 'error|CAMERA_MOVED' },
  { scenario: 'ERROR: a comparison at another field of view', toolName: 'inspect', arguments: { action: 'describe_view', compareWith: BEFORE, fov: 40 }, expected: 'error|CAMERA_MOVED' },
  { scenario: 'ERROR: a name never saved', toolName: 'inspect', arguments: { action: 'describe_view', compareWith: `never_saved_${ts}` }, expected: 'error|VIEW_BASELINE_NOT_FOUND' },
  // Straight down from 30 m, the floor's +Y edge is at 0.667 across: a spot just past it is the void beyond.
  { scenario: 'READ: a spot just past the floor\'s edge is background', toolName: 'inspect', arguments: { action: 'describe_view', location: { x: 55000, y: 55000, z: 3000 }, rotation: { pitch: -90, yaw: 0, roll: 0 }, fov: 90, points: [{ x: 0.669, y: 0.5 }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.points.0.drawn', equals: 'background', label: 'nothing is drawn there' },
  ] },
  { scenario: 'READ: with tolerance it moves onto the floor', toolName: 'inspect', arguments: { action: 'describe_view', points: [{ x: 0.669, y: 0.5 }], tolerance: 16 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.points.0.actorName', equals: FLOOR, label: 'the nearest drawn pixel is the floor' },
    { path: 'structuredContent.result.points.0.snappedTo', exists: true, label: 'and the row says where it moved' },
  ] },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('describe-view-change', testCases, {});

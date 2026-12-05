#!/usr/bin/env node
/**
 * Live Link integration tests: bind_live_link_subject binds a prop to a stand-in actor broadcasting itself as a
 * subject, and verify_live_link finds the prop following it; a binding to a subject nobody sends is caught.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const STAND_IN = `LL_StandIn_${ts}`;
const PROP = `LL_Prop_${ts}`;
const LOOSE = `LL_Loose_${ts}`;
const SUBJECT = `LL_Tracker_${ts}`;

// The broadcasting binding (UE 5.7+); the cases reading what it made are skipped with it where it is absent.
const BROADCAST = 'CREATE: bind_live_link_subject binds the prop to the broadcasting stand-in';
const testCases = [
  // The stand-in's broadcast and the prop's controller tick in the editor only while a level viewport is realtime: an
  // editor in the background (as a test run's is) holds every viewport off realtime, and the editor world then ticks
  // no component, so nothing follows the stand-in. The run lifts the background throttle and turns realtime on.
  { scenario: 'Setup: the editor keeps ticking in the background', toolName: 'control_editor', arguments: { action: 'restore_editor_window', unthrottle: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.throttleOff', equals: true, label: 'background throttling is off' }] },
  { scenario: 'Setup: the level viewport is realtime', toolName: 'control_editor', arguments: { action: 'set_viewport_realtime', realtime: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.realtime', equals: true, label: 'the editor world ticks its components' }] },
  { scenario: 'Setup: a stand-in, a prop and a loose actor', toolName: 'control_actor', arguments: { action: 'spawn', defaults: { classPath: '/Engine/BasicShapes/Cube' }, actors: [
    { actorName: STAND_IN, location: { x: 41000, y: 300, z: 120 } },
    { actorName: PROP, location: { x: 41000, y: -300, z: 0 } },
    { actorName: LOOSE, location: { x: 41000, y: -900, z: 0 } }] }, expected: 'success' },
  { scenario: 'ERROR: bind_live_link_subject on an actor that is not there', toolName: 'manage_sequence', arguments: { action: 'bind_live_link_subject', actorName: `${PROP}_Missing`, subject: SUBJECT }, expected: 'error|NOT_FOUND' },
  { scenario: 'ERROR: bind_live_link_subject with a role that does not exist', toolName: 'manage_sequence', arguments: { action: 'bind_live_link_subject', actorName: PROP, subject: SUBJECT, role: 'Telepathy' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: bind_live_link_subject to a component the actor lacks', toolName: 'manage_sequence', arguments: { action: 'bind_live_link_subject', actorName: PROP, subject: SUBJECT, componentName: 'Nothing' }, expected: 'error|NOT_FOUND' },
  { scenario: BROADCAST, toolName: 'manage_sequence', arguments: {
    action: 'bind_live_link_subject', actorName: PROP, subject: SUBJECT, role: 'Transform', worldTransform: true, updateInEditor: true, broadcastFrom: STAND_IN }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the binding works' },
    { path: 'structuredContent.result.created', equals: true, label: 'a controller component made' },
    { path: 'structuredContent.result.role', equals: 'Transform', label: 'read as a transform' },
    { path: 'structuredContent.result.target', exists: true, label: 'the root drives the prop' },
    { path: 'structuredContent.result.broadcast', exists: true, label: 'the stand-in broadcasts' },
    { path: 'structuredContent.result.rows', includesObject: { subject: SUBJECT, controller: 'LiveLinkTransformController', errorCm: 0 }, label: 'the prop sits where the tracker is' }] },
  { dependsOn: BROADCAST, scenario: 'UPDATE: binding the same subject again reuses the component', toolName: 'manage_sequence', arguments: { action: 'bind_live_link_subject', actorName: PROP, subject: SUBJECT, worldTransform: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.created', equals: false, label: 'the same component' },
    { path: 'structuredContent.result.bindings', equals: 1, label: 'one binding on the prop' }] },
  { scenario: 'CREATE: a binding to a subject nobody sends', toolName: 'manage_sequence', arguments: { action: 'bind_live_link_subject', actorName: LOOSE, subject: `${SUBJECT}_Silent`, role: 'Transform' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'caught at once' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'unknown_subject' }, label: 'no such subject' }] },
  { scenario: 'UPDATE: the stand-in moves', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: STAND_IN, location: [41500, 600, 300], rotation: [0, 90, 0] }, expected: 'success' },
  { dependsOn: BROADCAST, scenario: 'READ: the prop has followed the stand-in in the editor', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: PROP }, expected: 'success', assertions: [
    { path: 'structuredContent.result.location.0', approximately: 41500, tolerance: 1, label: 'moved with the tracker: x' },
    { path: 'structuredContent.result.location.1', approximately: 600, tolerance: 1, label: 'y' },
    { path: 'structuredContent.result.location.2', approximately: 300, tolerance: 1, label: 'z' },
    { path: 'structuredContent.result.rotation.1', approximately: 90, tolerance: 0.5, label: 'and turned with it' }] },
  { dependsOn: BROADCAST, scenario: 'READ: verify_live_link reads the level', toolName: 'manage_sequence', arguments: { action: 'verify_live_link' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'the loose binding is a problem' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'unknown_subject', count: 1 }, label: 'only the loose one' },
    { path: 'structuredContent.result.subjectRows', includesObject: { name: SUBJECT, role: 'Transform', enabled: true, hasData: true }, label: 'the broadcast subject has data' },
    { path: 'structuredContent.result.rows', includesObject: { actor: PROP, subject: SUBJECT, errorCm: 0 }, label: 'the prop still follows' }] },
  { scenario: 'ERROR: verify_live_link with a preset that is not there', toolName: 'manage_sequence', arguments: { action: 'verify_live_link', presetPath: `/Game/MCPTest/LL_${ts}/Nowhere` }, expected: 'error|ASSET_NOT_FOUND' },
  ...[STAND_IN, PROP, LOOSE].map((name) => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
];

runToolTests('live-link', testCases, { absentOn: ['LIVELINK_NOT_BUILT', 'ENGINE_VERSION_UNSUPPORTED', 'BROADCAST_UNAVAILABLE'] });

#!/usr/bin/env node
// control_actor attach childActors and set_component_instances. Two crates are attached to one parent in a call; an
// actor given an instanced static mesh component takes instances in its own space and in world space, then has them
// cleared and replaced, then cleared to none, each count read back; a call with neither transforms nor clear, and an
// actor without such a component, are refused. (tests/mcp-tools/core/actor-instances.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const PARENT = `MCP_AIParent_${ts}`;
const CHILD_A = `MCP_AIChildA_${ts}`;
const CHILD_B = `MCP_AIChildB_${ts}`;
const ROCKS = `MCP_AIRocks_${ts}`;
const R = 'structuredContent.result';
const cube = (actorName, x) => ({ action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName, location: { x, y: -3200, z: 100 } });
const instances = (extra) => ({ action: 'set_component_instances', actorName: ROCKS, componentName: 'Rocks', ...extra });

const testCases = [
  { scenario: 'Setup: the parent', toolName: 'control_actor', arguments: cube(PARENT, 0), expected: 'success' },
  { scenario: 'Setup: the first child', toolName: 'control_actor', arguments: cube(CHILD_A, 200), expected: 'success' },
  { scenario: 'Setup: the second child', toolName: 'control_actor', arguments: cube(CHILD_B, 400), expected: 'success' },

  // === ATTACH MANY ===
  { scenario: 'ACTION: attach two children in one call', toolName: 'control_actor', arguments: { action: 'attach', childActors: [CHILD_A, CHILD_B], parentActor: PARENT }, expected: 'success', assertions: [
    { path: `${R}.attachedActors`, length: 2, label: 'both attached' },
    { path: `${R}.failed`, length: 0, label: 'none left out' },
    { path: 'structuredContent.message', includes: 'Attached 2 of 2', label: 'two of two' },
  ] },
  { scenario: 'ERROR: attach childActor and childActors together', toolName: 'control_actor', arguments: { action: 'attach', childActor: CHILD_A, childActors: [CHILD_B], parentActor: PARENT }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: attach childActors with no parent', toolName: 'control_actor', arguments: { action: 'attach', childActors: [CHILD_A] }, expected: 'error' },

  // === INSTANCES ===
  { scenario: 'Setup: an actor for the instances', toolName: 'control_actor', arguments: cube(ROCKS, 1200), expected: 'success' },
  { scenario: 'Setup: its instanced mesh component', toolName: 'control_actor', arguments: { action: 'add_component', actorName: ROCKS, componentType: '/Script/Engine.InstancedStaticMeshComponent', componentName: 'Rocks', meshPath: '/Engine/BasicShapes/Cube' }, expected: 'success', foldTwin: false },
  { scenario: 'ACTION: set_component_instances adds two in the actor\'s space', toolName: 'control_actor', arguments: instances({ transforms: [{ location: [0, 0, 0] }, { location: [200, 0, 0], rotation: [0, 45, 0], scale: [0.5, 0.5, 0.5] }] }), expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.added`, equals: 2, label: 'two added' },
    { path: `${R}.removed`, equals: 0, label: 'none removed' },
    { path: `${R}.instanceCount`, equals: 2, label: 'two now' },
  ] },
  { scenario: 'ACTION: set_component_instances adds one in world space', toolName: 'control_actor', arguments: instances({ transforms: [{ location: [1200, -3000, 100] }], worldSpace: true }), expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.added`, equals: 1, label: 'one more' },
    { path: `${R}.instanceCount`, equals: 3, label: 'three now' },
  ] },
  { scenario: 'ACTION: set_component_instances clears them and adds one', toolName: 'control_actor', arguments: instances({ clear: true, transforms: [{ location: [0, 0, 50] }] }), expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.removed`, equals: 3, label: 'the three cleared' },
    { path: `${R}.instanceCount`, equals: 1, label: 'one left' },
  ] },
  { scenario: 'ACTION: set_component_instances clears to none', toolName: 'control_actor', arguments: instances({ clear: true }), expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.removed`, equals: 1, label: 'the last one cleared' },
    { path: `${R}.instanceCount`, equals: 0, label: 'none left' },
  ] },
  { scenario: 'ERROR: set_component_instances with neither transforms nor clear', toolName: 'control_actor', arguments: instances({ worldSpace: true }), expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: set_component_instances on an actor without an instanced mesh', toolName: 'control_actor', arguments: { action: 'set_component_instances', actorName: PARENT, transforms: [{ location: [0, 0, 0] }] }, expected: 'error|COMPONENT_NOT_FOUND' },

  { scenario: 'Cleanup: the actors', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [CHILD_A, CHILD_B, PARENT, ROCKS] }, expected: 'success|not found' },
];

runToolTests('actor-instances', testCases);

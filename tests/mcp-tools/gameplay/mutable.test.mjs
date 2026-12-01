#!/usr/bin/env node
/**
 * Mutable integration tests: make_customizable_object builds a customizable object on the engine's skeletal cube,
 * compiles it and generates every look; verify_customizable_object sweeps it again against budgets, and finds a look
 * that changes nothing.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MutableTest_${ts}`;
const CUBE = '/Engine/EngineMeshes/SkeletalCube';
const PLAIN = '/Engine/BasicShapes/BasicShapeMaterial';
const GRID = '/Engine/EngineMaterials/WorldGridMaterial';
const R = 'structuredContent.result';

const testCases = [
  { scenario: 'CREATE: make_customizable_object with two looks', toolName: 'animation_physics', arguments: { action: 'make_customizable_object', meshPath: CUBE, objectPath: `${DIR}/CO_Cube`, looks: [{ name: 'Plain', material: PLAIN }, { name: 'Grid', material: GRID }] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'compiles and every look generates' },
    { path: `${R}.objectPath`, equals: `${DIR}/CO_Cube.CO_Cube`, label: 'at the asked path' },
    { path: `${R}.choices`, includesObject: { parameter: 'Look', type: 'enum', default: 'Plain' }, label: 'the look parameter' },
    { path: `${R}.instances`, equals: 2, label: 'one instance per look' },
    { path: `${R}.rows`, includesObject: { instance: 'Look=Grid', result: 'Success', triangles: 12, bones: 2 }, label: 'the grid look generates the cube' },
    { path: `${R}.rows.1.look`, includes: 'WorldGridMaterial', label: 'drawn with the grid material' },
    { path: `${R}.notes`, includesObject: { check: 'unswept' }, label: 'the mesh parameter is left at its default' },
    { path: `${R}.saved`, equals: true, label: 'saved' }] },
  { scenario: 'CREATE: make_customizable_object without looks keeps the mesh\'s material', toolName: 'animation_physics', arguments: { action: 'make_customizable_object', meshPath: CUBE, objectPath: `${DIR}/CO_Bare`, componentName: 'Torso', meshParameter: 'TorsoMesh' }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.instances`, equals: 1, label: 'only the default' },
    { path: `${R}.rows.0.look`, includes: 'Torso:', label: 'the named component' },
    { path: `${R}.notes.0.at.0`, equals: 'TorsoMesh', label: 'the named mesh parameter left unswept' }] },
  { scenario: 'CREATE: a second object at a taken path gets a unique name', toolName: 'animation_physics', arguments: { action: 'make_customizable_object', meshPath: CUBE, objectPath: `${DIR}/CO_Bare` }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.objectPath`, includes: 'CO_Bare1', label: 'a unique name' }] },
  { scenario: 'VERIFY: two looks with one material leave a dead option', toolName: 'animation_physics', arguments: { action: 'make_customizable_object', meshPath: CUBE, objectPath: `${DIR}/CO_Same`, lookParameter: 'Skin', looks: [{ name: 'A', material: PLAIN }, { name: 'B', material: PLAIN }, { name: 'C', material: GRID }] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.problems`, includesObject: { check: 'dead_option', count: 1 }, label: 'Skin=B changes nothing' },
    { path: `${R}.instances`, equals: 3, label: 'every option generated' }] },
  { scenario: 'VERIFY: verify_customizable_object reads the saved object back', toolName: 'animation_physics', arguments: { action: 'verify_customizable_object', objectPath: `${DIR}/CO_Cube` }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'still ok' },
    { path: `${R}.instances`, equals: 2, label: 'both looks' }] },
  { scenario: 'VERIFY: a triangle budget under the cube\'s finds every look over it', toolName: 'animation_physics', arguments: { action: 'verify_customizable_object', objectPath: `${DIR}/CO_Cube`, maxTriangles: 6, maxMaterials: 1 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.problems`, includesObject: { check: 'over_budget', count: 2 }, label: 'both looks over budget' }] },
  { scenario: 'VERIFY: maxInstances 1 generates only the default', toolName: 'animation_physics', arguments: { action: 'verify_customizable_object', objectPath: `${DIR}/CO_Cube`, maxInstances: 1 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.instances`, equals: 1, label: 'one instance' }] },
  { scenario: 'VERIFY: a bone budget of one and a 1 ms update bar', toolName: 'animation_physics', arguments: { action: 'verify_customizable_object', objectPath: `${DIR}/CO_Cube`, maxBones: 1, slowMs: 1, timeoutSeconds: 120 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.problems`, includesObject: { check: 'over_budget', count: 2 }, label: 'two bones over a budget of one' },
    { path: `${R}.notes`, includesObject: { check: 'slow_update' }, label: 'updates slower than 1 ms' }] },
  { scenario: 'ERROR: verify_customizable_object on no object', toolName: 'animation_physics', arguments: { action: 'verify_customizable_object', objectPath: `${DIR}/Nope` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: make_customizable_object from a static mesh', toolName: 'animation_physics', arguments: { action: 'make_customizable_object', meshPath: '/Engine/BasicShapes/Cube', objectPath: `${DIR}/CO_Static` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: make_customizable_object with a look whose material is not there', toolName: 'animation_physics', arguments: { action: 'make_customizable_object', meshPath: CUBE, objectPath: `${DIR}/CO_Bad`, looks: [{ name: 'A', material: '/Game/NoSuchMaterial' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the objects', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('mutable', testCases, { absentOn: ['MUTABLE_NOT_BUILT', 'ENGINE_VERSION_UNSUPPORTED', 'MUTABLE_PLUGIN_NOT_IN_ENGINE'] });

#!/usr/bin/env node
/**
 * Groom integration tests: make_groom grows hair on the engine sphere and on the skeletal cube and passes its own
 * checks; verify_groom finds the sphere's roots floating when checked against the cube; bind_groom binds the cube's
 * groom to a skeletal mesh actor and reuses its groom component the second time.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/GroomTest_${ts}`;
const BALL = `${DIR}/G_Ball`;
const CUBE = `${DIR}/G_Cube`;
const SPHERE = '/Engine/EngineMeshes/Sphere';
const SKEL_CUBE = '/Engine/EngineMeshes/SkeletalCube';
const HOST = `GroomHost_${ts}`;
const PROP = `GroomProp_${ts}`;
const R = 'structuredContent.result';

const testCases = [
  { scenario: 'VERIFY: make_groom grows hair on the sphere', toolName: 'animation_physics', arguments: { action: 'make_groom', meshPath: SPHERE, groomPath: BALL, strands: 3000, lengthCm: 20, droop: 0.8 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'the grown hair passes its own checks' },
    { path: `${R}.strands`, equals: 3000, label: 'every strand grown' },
    { path: `${R}.rows.0.buried`, equals: 0, label: 'nothing inside the sphere' },
    { path: `${R}.rows.0.guides`, equals: 300, label: 'a tenth of the strands are guides' },
    { path: `${R}.rows.0.guideSource`, equals: 'generated', label: 'generated guides' },
    { path: `${R}.rows.0.avgLengthCm`, approximately: 20, tolerance: 1, label: 'about the asked length' },
    { path: `${R}.saved`, equals: true, label: 'saved' }] },
  { scenario: 'VERIFY: verify_groom against the sphere it grew on', toolName: 'animation_physics', arguments: { action: 'verify_groom', groomPath: BALL, meshPath: SPHERE }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'no problem' },
    { path: `${R}.rows.0.checkedOnSurface`, equals: 3000, label: 'every root checked' },
    { path: `${R}.rows.0.maxRootGapCm`, approximately: 0.05, tolerance: 0.05, label: 'roots on the surface' }] },
  { scenario: 'VERIFY: verify_groom without a mesh notes it', toolName: 'animation_physics', arguments: { action: 'verify_groom', groomPath: BALL }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'no problem in the strands' },
    { path: `${R}.notes`, includesObject: { check: 'no_surface' }, label: 'roots not checked' }] },
  { scenario: 'VERIFY: the sphere\'s hair floats off the cube', toolName: 'animation_physics', arguments: { action: 'verify_groom', groomPath: BALL, meshPath: SKEL_CUBE }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.problems`, includesObject: { check: 'floating_roots', count: 1 }, label: 'roots off the surface' }] },
  { scenario: 'VERIFY: make_groom with curls, widths and a guide share', toolName: 'animation_physics', arguments: { action: 'make_groom', meshPath: SPHERE, groomPath: `${DIR}/G_Curly`, strands: 1000, pointsPerStrand: 24, lengthCm: 12, lengthJitter: 0, curlRadiusCm: 1.5, curlTurns: 3, rootWidthMm: 0.2, tipWidthMm: 0.05, guideShare: 0.05, rootToleranceCm: 0.5, groupName: 'Curls', seed: 7 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'passes its own checks' },
    { path: `${R}.rows.0.group`, equals: 'Curls', label: 'the named group' },
    { path: `${R}.rows.0.rootWidthMm`, approximately: 0.2, tolerance: 0.001, label: 'root width' },
    { path: `${R}.rows.0.tipWidthMm`, approximately: 0.05, tolerance: 0.001, label: 'tip width' },
    { path: `${R}.rows.0.guides`, equals: 50, label: 'a twentieth of the strands are guides' },
    { path: `${R}.rows.0.avgLengthCm`, gte: 13, label: 'curls lengthen the strand past its 12 cm path' }] },
  { scenario: 'VERIFY: a tight root tolerance against the cube finds the curls floating', toolName: 'animation_physics', arguments: { action: 'verify_groom', groomPath: `${DIR}/G_Curly`, meshPath: SKEL_CUBE, rootToleranceCm: 0.01 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.problems`, includesObject: { check: 'floating_roots' }, label: 'roots off the cube' }] },
  { scenario: 'ERROR: make_groom on a slot the mesh lacks', toolName: 'animation_physics', arguments: { action: 'make_groom', meshPath: SPHERE, groomPath: `${DIR}/G_None`, materialSlot: 'NoSuchSlot' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: make_groom on no mesh', toolName: 'animation_physics', arguments: { action: 'make_groom', meshPath: '/Game/NoSuchMesh', groomPath: `${DIR}/G_None` }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: verify_groom on no groom', toolName: 'animation_physics', arguments: { action: 'verify_groom', groomPath: `${DIR}/G_None` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'Setup: a skeletal cube actor and a static one', toolName: 'control_actor', arguments: { action: 'spawn', actors: [
    { actorName: HOST, classPath: '/Script/Engine.SkeletalMeshActor', meshPath: SKEL_CUBE, location: { x: 0, y: 72000, z: 100 } },
    { actorName: PROP, classPath: '/Engine/BasicShapes/Cube', location: { x: 300, y: 72000, z: 100 } }] }, expected: 'success' },
  { scenario: 'VERIFY: make_groom grows simulated fur on the skeletal cube', toolName: 'animation_physics', arguments: { action: 'make_groom', meshPath: SKEL_CUBE, groomPath: CUBE, strands: 2000, lengthCm: 10, simulate: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'passes its own checks' },
    { path: `${R}.rows.0.simulated`, equals: true, label: 'simulated' },
    { path: `${R}.rows.0.guides`, equals: 200, label: 'guides to simulate' }] },
  { scenario: 'VERIFY: bind_groom binds the fur to the cube actor', toolName: 'animation_physics', arguments: { action: 'bind_groom', groomPath: CUBE, actorName: HOST }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.created`, equals: true, label: 'a groom component added' },
    { path: `${R}.component`, equals: 'Groom', label: 'named Groom' },
    { path: `${R}.saved`, equals: true, label: 'binding saved' },
    { path: `${R}.groups.0.strandRoots`, equals: 2000, label: 'every strand bound' },
    { path: `${R}.groups.0.guideRoots`, equals: 200, label: 'every guide bound' },
    { path: `${R}.bindingPath`, includes: 'G_Cube_Binding', label: 'next to the groom' }] },
  { scenario: 'VERIFY: a second bind reuses the component', toolName: 'animation_physics', arguments: { action: 'bind_groom', groomPath: CUBE, actorName: HOST, interpolationPoints: 50 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.created`, equals: false, label: 'the same component' },
    { path: `${R}.bindingPath`, includes: 'G_Cube_Binding1', label: 'a new binding beside the first' }] },
  { scenario: 'VERIFY: bind_groom to a named binding and component', toolName: 'animation_physics', arguments: { action: 'bind_groom', groomPath: CUBE, actorName: HOST, bindingPath: `${DIR}/B_Fur`, componentName: 'Fur' }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.created`, equals: true, label: 'a second component' },
    { path: `${R}.component`, equals: 'Fur', label: 'named Fur' },
    { path: `${R}.bindingPath`, equals: `${DIR}/B_Fur.B_Fur`, label: 'at the asked path' }] },
  { scenario: 'ERROR: bind_groom on no actor', toolName: 'animation_physics', arguments: { action: 'bind_groom', groomPath: CUBE, actorName: `NoSuchActor_${ts}` }, expected: 'error|NOT_FOUND' },
  { scenario: 'ERROR: bind_groom on an actor without a skeletal mesh', toolName: 'animation_physics', arguments: { action: 'bind_groom', groomPath: CUBE, actorName: PROP }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: bind_groom with no groom', toolName: 'animation_physics', arguments: { action: 'bind_groom', groomPath: `${DIR}/G_None`, actorName: HOST }, expected: 'error|ASSET_NOT_FOUND' },
  ...[HOST, PROP].map((name) => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the grooms', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('groom', testCases, { absentOn: ['GROOM_NOT_BUILT'] });

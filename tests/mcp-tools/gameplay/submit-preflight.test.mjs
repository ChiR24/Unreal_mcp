#!/usr/bin/env node
/**
 * preflight_submit integration tests. With the Subversion provider on (the project inside a working copy), new assets
 * made with the tools are marked for add and make the change: a material and its instance added together are clean,
 * the instance's parent in its blast radius; the instance alone, named as the change, is blocked by its parent left
 * out; the parent alone, named as one package, is clean. A World Partition map under the root keeps its actors in
 * files of their own under /Game/__ExternalActors__: they are read with the root and are in the change as the map's
 * (actorOf); one of them named alone lies under the root through its map and is blocked by the new map left out. The
 * first case runs before any of them exists, so its root's actor folders are not on disk and are read all the same. Roots
 * that are not content paths or are an asset's, a budget past the most, and named packages that do not exist or lie
 * outside paths are refused.
 *
 * A teammate's newer revision on the server and a lock another user holds need a second user, and an actor file deleted
 * with its folder needs Git (which removes a folder its last file leaves; Subversion keeps it), so they run outside this
 * suite.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/PreflightTest_${ts}`;
const R = 'structuredContent.result';
const SVN = 'Setup: the Subversion provider';

const testCases = [
  { scenario: 'Setup: note the provider in use', toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'enable' }, expected: 'success', captureResult: { key: 'priorProvider', fromField: 'result.provider' } },
  { scenario: SVN, toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'enable', provider: 'Subversion' }, expected: 'success' },
  { scenario: 'Setup: a material', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_Pf', path: DIR }, expected: 'success' },
  { scenario: 'Setup: an instance of it', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: 'MI_Pf', parentMaterial: `${DIR}/M_Pf`, savePath: DIR }, expected: 'success' },

  { scenario: 'PREFLIGHT: both added, clean', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR] }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.verdict`, equals: 'clean', label: 'clean' },
    { path: `${R}.provider`, equals: 'Subversion', label: 'through Subversion' },
    { path: `${R}.change`, length: 2, label: 'two files' },
    { path: `${R}.change`, includesObject: { package: `${DIR}/MI_Pf`, op: 'add' }, label: 'the instance added' },
    { path: `${R}.blastRadius`, includes: `${DIR}/MI_Pf`, label: 'the instance in the blast radius' },
    { path: `${R}.headsUnread`, equals: 0, label: 'an added file has no head to read' }] },
  { scenario: 'PREFLIGHT: the instance alone leaves its new parent out', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR], packages: [`${DIR}/MI_Pf`] }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.verdict`, equals: 'blocked', label: 'blocked' },
    { path: `${R}.conflicts`, includesObject: { kind: 'missing_dependency', package: `${DIR}/MI_Pf`, other: `${DIR}/M_Pf` }, label: 'the parent left out' }] },
  { scenario: 'PREFLIGHT: the parent alone, named as one package, needs nothing left out', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR], package: `${DIR}/M_Pf` }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.verdict`, equals: 'clean', label: 'clean' },
    { path: `${R}.change`, length: 1, label: 'one file' },
    { path: `${R}.change`, includesObject: { package: `${DIR}/M_Pf`, op: 'add' }, label: 'the parent added' }] },
  // One file per actor: the map's actors are saved beside it, under /Game/__ExternalActors__/<the map's path>.
  // A saved level of its own first: what an earlier suite left open may be an unsaved one (/Temp/Untitled), which
  // cannot be saved in place, and the World Partition map below loads only over a level with nothing unsaved.
  { scenario: 'Setup: a saved level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: 'L_PfStart', levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'Setup: a World Partition map', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: 'L_PfWorld', levelPath: DIR.slice(1), bCreateWorldPartition: true, save: true, loadAfterCreate: true }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'Setup: an actor in it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `PfCube_${ts}`, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: save the map and its actor files', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'PREFLIGHT: the map\'s actor files are read with the root, as the map\'s', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR] }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.verdict`, equals: 'clean', label: 'the map and its actors added together: clean' },
    { path: `${R}.change`, includesObject: { package: `${DIR}/L_PfWorld`, op: 'add' }, label: 'the map added' },
    { path: `${R}.change`, includesObject: { actorOf: `${DIR}/L_PfWorld`, op: 'add' }, label: 'an actor file of the map added, under /Game/__ExternalActors__' }],
    captureResult: { key: 'actorFile', fromField: 'result.change', where: { path: 'actorOf', equals: `${DIR}/L_PfWorld` }, selectField: 'package' } },
  { scenario: 'PREFLIGHT: an actor file named alone lies under the root through its map, which it leaves out', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR], packages: ['${captured:actorFile}'] }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.verdict`, equals: 'blocked', label: 'blocked' },
    { path: `${R}.change`, length: 1, label: 'the actor file only' },
    { path: `${R}.conflicts`, includesObject: { kind: 'map_left_out', other: `${DIR}/L_PfWorld` }, label: 'its new map left out' }] },
  { scenario: 'Cleanup: leave the World Partition map', toolName: 'manage_level', arguments: { action: 'create_level', levelPath: `/Game/PreflightTestAfter_${ts}/L_After`, levelName: 'L_After' }, expected: 'success', timeoutMs: 60000 },

  { scenario: 'ERROR: a root that is not a content path', toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: ['Game Stuff'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: an asset named as a root, which would judge nothing', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR, `${DIR}/M_Pf`] }, expected: 'error|INVALID_ARGUMENT', timeoutMs: 30000, assertions: [
    { path: 'structuredContent.message', includes: 'name it in packages', label: 'says how to judge one asset' },
  ] },
  { scenario: 'ERROR: a budget past the most (the schema refuses it)', toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR], budgetSeconds: 121 }, expected: 'error|OUT_OF_RANGE', assertions: [
    { path: 'structuredContent.message', includes: 'budgetSeconds must be <= ', label: 'names the budget' }] },
  { scenario: 'ERROR: a named package that does not exist', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR], packages: [`${DIR}/M_None`] }, expected: 'error|ASSET_NOT_FOUND', timeoutMs: 30000 },
  { scenario: 'ERROR: a named package outside paths', toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [`${DIR}/Empty`], packages: [`${DIR}/M_Pf`] }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: `${DIR}/M_Pf lies outside paths (${DIR}/Empty)`, label: 'names the package and the roots' }] },

  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the provider in use before', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'enable', provider: '${captured:priorProvider}' }, expected: 'success' },
];

await runToolTests('submit-preflight', testCases);

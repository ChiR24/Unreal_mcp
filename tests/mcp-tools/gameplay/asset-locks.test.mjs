#!/usr/bin/env node
/**
 * Asset locks and build distribution integration tests. With a lock-taking provider on (Subversion or Perforce),
 * verify_asset_locks classes the files an edit saves, a rename taking the asset's referencers with it;
 * acquire_asset_locks takes them all and release_asset_locks gives the unchanged ones back. Unknown assets and actors,
 * are refused. verify_build_distribution resolves the UBA/Horde settings with their sources.
 * Needs the project under a Subversion working copy, with the provider's Repository and UserName set. The test's assets
 * are new: the editor marks them for add, so they are held here already, the acquire takes nothing and the release keeps
 * them. Two users, a stale revision and a rollback need a second working copy and run outside this suite.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/LockTest_${ts}`;
const R = 'structuredContent.result';
// Without a Subversion working copy around the project the provider cannot connect: its lock cases are skipped with it.
const SVN = 'Setup: the Subversion provider';

const testCases = [
  // The provider in use is noted first and put back last: the provider is saved to the editor's settings, so one left
  // selected here is the one every later editor starts with.
  { scenario: 'Setup: note the provider in use', toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'enable' }, expected: 'success', captureResult: { key: 'priorProvider', fromField: 'result.provider' } },
  { scenario: SVN, toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'enable', provider: 'Subversion' }, expected: 'success' },
  { scenario: 'Setup: a material', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_Lk', path: DIR }, expected: 'success' },
  { scenario: 'Setup: an instance of it', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: 'MI_Lk', parentMaterial: `${DIR}/M_Lk`, savePath: DIR }, expected: 'success' },

  { scenario: 'VERIFY: an edit saves the asset only', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'verify_asset_locks', assetPath: `${DIR}/M_Lk` }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'free', label: 'free' },
    { path: `${R}.provider`, equals: 'Subversion', label: 'through Subversion' },
    { path: `${R}.files`, length: 1, label: 'one file' }] },
  { scenario: 'VERIFY: a rename also saves the instance referencing it', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'verify_asset_locks', assetPath: `${DIR}/M_Lk`, operation: 'rename', requireLocks: true }, expected: 'success', assertions: [
    { path: `${R}.files`, length: 2, label: 'the asset and its referencer' },
    { path: `${R}.files`, includesObject: { package: `${DIR}/MI_Lk`, why: `references ${DIR}/M_Lk, saved again` }, label: 'the referencer' }] },
  { scenario: 'ACQUIRE: new files held here already, nothing to take', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'acquire_asset_locks', assetPath: `${DIR}/M_Lk`, operation: 'rename', requireLocks: true }, expected: 'success', assertions: [
    { path: `${R}.acquired`, length: 0, label: 'nothing taken' }] },
  { scenario: 'RELEASE: files marked for add are kept', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'release_asset_locks', assetPath: `${DIR}/M_Lk`, operation: 'rename', requireLocks: true }, expected: 'success', assertions: [
    { path: `${R}.kept`, length: 2, label: 'both kept' },
    { path: `${R}.released`, length: 0, label: 'none released' }] },
  { scenario: 'ERROR: an asset that does not exist', toolName: 'manage_asset', arguments: { action: 'verify_asset_locks', assetPath: `${DIR}/M_None` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: an actor that does not exist', toolName: 'manage_asset', arguments: { action: 'verify_asset_locks', actors: [`NoActor_${ts}`] }, expected: 'error|ASSET_NOT_FOUND' },

  { scenario: 'VERIFY: build distribution settings with their sources', toolName: 'system_control', arguments: { action: 'verify_build_distribution', probe: false }, expected: 'success', assertions: [
    { path: `${R}.horde.Provider.value`, exists: true, label: 'a Horde provider selected' },
    { path: `${R}.ubaControllerPlugin`, exists: true, label: 'the UbaController plugin state' },
    { path: `${R}.probe.probed`, equals: false, label: 'not probed' }] },

  // One file per actor: in a World Partition map an actor edit saves only the actor's own file; deleting the parent of
  // an attached actor also saves the child, whose attachment the delete clears.
  // A saved level of its own first: what an earlier suite left open may be an unsaved one (/Temp/Untitled), which
  // cannot be saved in place, and the World Partition map below loads only over a level with nothing unsaved.
  { scenario: 'Setup: a saved level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: 'L_LocksStart', levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a World Partition map', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: 'L_Locks', levelPath: DIR.slice(1), bCreateWorldPartition: true, save: true, loadAfterCreate: true }, expected: 'success' },
  { scenario: 'Setup: a parent actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `LkParent_${ts}`, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: a child actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Sphere', actorName: `LkChild_${ts}`, location: { x: 0, y: 0, z: 300 } }, expected: 'success' },
  { scenario: 'Setup: an unrelated actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cone', actorName: `LkOther_${ts}`, location: { x: 500, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: attach the child to the parent', toolName: 'control_actor', arguments: { action: 'attach', childActor: `LkChild_${ts}`, parentActor: `LkParent_${ts}` }, expected: 'success' },
  { scenario: 'Setup: save the map and its actor files', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'VERIFY: an actor edit saves its own file only', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'verify_asset_locks', actors: [`LkParent_${ts}`] }, expected: 'success', assertions: [
    { path: `${R}.files`, length: 1, label: 'one file' },
    { path: `${R}.files.0.package`, includes: '/__ExternalActors__/', label: 'the actor\'s own file' }] },
  { scenario: 'VERIFY: deleting the parent also saves the attached child', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'verify_asset_locks', actors: [`LkParent_${ts}`], operation: 'delete' }, expected: 'success', assertions: [
    { path: `${R}.files`, length: 2, label: 'the parent and its child, not the unrelated actor' },
    { path: `${R}.files.1.why`, includes: `LkChild_${ts} points at LkParent_${ts}`, label: 'the child, for its attachment' },
    { path: `${R}.files.1.package`, includes: '/__ExternalActors__/', label: 'in its own file' }] },
  { scenario: 'VERIFY: deleting the child saves the child only', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'verify_asset_locks', actors: [`LkChild_${ts}`], operation: 'delete' }, expected: 'success', assertions: [
    { path: `${R}.files`, length: 1, label: 'nothing points at the child' }] },
  { scenario: 'Cleanup: leave the World Partition map', toolName: 'manage_level', arguments: { action: 'create_level', levelPath: `/Game/LockTestAfter_${ts}/L_After`, levelName: 'L_After' }, expected: 'success' },

  { scenario: 'Cleanup: delete the test assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
  // A failed switch keeps the provider in use before, so only a switch that took has anything to put back.
  { scenario: 'Cleanup: the provider in use before', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'enable', provider: '${captured:priorProvider}' }, expected: 'success' },
];

await runToolTests('asset-locks', testCases, { absentOn: ['SOURCE_CONTROL_ENABLE_FAILED'] });

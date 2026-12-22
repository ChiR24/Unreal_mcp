#!/usr/bin/env node
/**
 * manage_asset delete names what it changed: a forced delete of an asset that another asset still uses lists that
 * referencer under brokenReferences (the editor clears the reference to None), an unforced one keeps the asset and
 * lists it under referencedPaths, and a folder is kept the same way or removed with the assets inside it. In an open
 * World Partition map, an actor removed and saved leaves the folder of its file empty while the registry still holds
 * an entry for it: the list leaves the removed actor out, that folder is deleted, and the map's other actor is kept.
 * (tests/mcp-tools/core/asset-delete-referenced.test.mjs)
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/DeleteReferenced_${ts}`;
const COUNT = 6;

const testCases = [];
for (let i = 0; i < COUNT; i++) {
  const folder = `${DIR}/Chain${i}`;
  const parent = `${folder}/MI_Parent${i}`;
  testCases.push(
    { scenario: `Setup: base material ${i}`, toolName: 'manage_asset', arguments: { action: 'create_material', name: `M_Base${i}`, path: folder }, expected: 'success' },
    { scenario: `Setup: parent instance ${i}`, toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: `MI_Parent${i}`, parentMaterial: `${folder}/M_Base${i}`, savePath: folder }, expected: 'success' },
    { scenario: `Setup: child instance ${i} over the parent`, toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: `MI_Child${i}`, parentMaterial: parent, savePath: folder }, expected: 'success' },
    {
      scenario: `KEEP: an unforced delete of parent ${i} keeps it`, toolName: 'manage_asset',
      arguments: { action: 'delete_assets', paths: [parent] }, expected: 'error|ASSET_REFERENCED',
    },
    {
      scenario: `FORCE: a forced delete of parent ${i} names its broken child`, toolName: 'manage_asset',
      arguments: i % 2 ? { action: 'delete', path: parent, force: true } : { action: 'delete_assets', paths: [parent], force: true },
      expected: 'success',
      assertions: [{ path: 'structuredContent.result.brokenReferences', minLength: 1, label: `child ${i} is named broken` }],
    },
  );
}
for (let i = 0; i < COUNT; i++) {
  testCases.push({
    scenario: `FOLDER: delete chain folder ${i}`, toolName: 'manage_asset',
    arguments: i % 2 ? { action: 'delete', path: `${DIR}/Chain${i}`, force: true } : { action: 'delete_assets', paths: [`${DIR}/Chain${i}`], force: true },
    expected: 'success',
    assertions: [{ path: 'structuredContent.result.deletedCount', gte: 2, label: 'the assets inside are deleted' }],
  });
}
// A folder is kept while an actor is placed from one of its Blueprints; forced, it is deleted whole and the level it breaks
// is named. A folder holding the open level closes it and names the untitled level the editor opened in its place.
testCases.push(
  { scenario: 'Setup: a Blueprint in its own folder', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: `${DIR}/Placed/BP_Placed`, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: place it in the open level', toolName: 'control_actor', arguments: { action: 'spawn_blueprint', blueprintPath: `${DIR}/Placed/BP_Placed`, actorName: `DeleteRefPlaced_${ts}`, location: { x: 0, y: 0, z: 200 } }, expected: 'success' },
  {
    scenario: 'KEEP: the folder of a placed Blueprint stays, unforced', toolName: 'manage_asset',
    arguments: { action: 'delete', path: `${DIR}/Placed` }, expected: 'error|ASSET_REFERENCED',
  },
  {
    scenario: 'FORCE: the folder of a placed Blueprint names the level it breaks', toolName: 'manage_asset',
    arguments: { action: 'delete', path: `${DIR}/Placed`, force: true }, expected: 'success',
    assertions: [{ path: 'structuredContent.result.brokenReferences', minLength: 1, label: 'the open level is named' }],
  },
  { scenario: 'Setup: a level in its own folder, opened', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: `L_DeleteRef_${ts}`, levelPath: `${DIR}/Level`, bCreateWorldPartition: false, bUseExternalActors: false, loadAfterCreate: true, discardUnsaved: true, save: true }, expected: 'success' },
  {
    scenario: 'FOLDER: deleting the open level\'s folder closes it', toolName: 'manage_asset',
    arguments: { action: 'delete', path: `${DIR}/Level` }, expected: 'success',
    assertions: [{ path: 'structuredContent.result.closedLevel', exists: true, label: 'the closed level is named' }],
  },
);
// A yard laid as a World Partition map keeps each actor in a file of its own under /Game/__ExternalActors__. The lamp
// removed and the map saved, its file is gone but the registry still holds an entry for it while the open map's undo
// history holds the dead lamp: the list leaves the lamp out, the folder its file was in is tidied away, and the crate's
// file stays.
const YARD = `${DIR}/Yard`;
const YARD_ACTORS = `/Game/__ExternalActors__/${YARD.slice(6)}`;
const R = 'structuredContent.result';
testCases.push(
  { scenario: 'Setup: a World Partition yard, opened', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: 'L_Yard', levelPath: YARD.slice(1), bCreateWorldPartition: true, save: true, loadAfterCreate: true }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'Setup: a crate in the yard', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `YardCrate_${ts}`, location: { x: 0, y: 0, z: 50 } }, expected: 'success' },
  { scenario: 'Setup: a lamp in the yard', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PointLight', actorName: `YardLamp_${ts}`, location: { x: 400, y: 0, z: 300 } }, expected: 'success' },
  { scenario: 'Setup: save the yard and its actor files', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'Setup: find the folder of the lamp\'s file', toolName: 'manage_asset', arguments: { action: 'list', path: YARD_ACTORS, recursive: true }, expected: 'success', assertions: [
    { path: `${R}.assets`, length: 2, label: 'the crate and the lamp' }],
    captureResult: { key: 'lampFolder', fromField: 'result.assets', where: { path: 'class', equals: '/Script/Engine.PointLight' }, selectField: 'packagePath' } },
  { scenario: 'Setup: remove the lamp', toolName: 'control_actor', arguments: { action: 'delete', actorName: `YardLamp_${ts}` }, expected: 'success' },
  { scenario: 'Setup: save the yard, which removes the lamp\'s file', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'LIST: the removed lamp is not listed after the save', toolName: 'manage_asset', arguments: { action: 'list', path: YARD_ACTORS, recursive: true }, expected: 'success', assertions: [
    { path: `${R}.assets`, length: 1, label: 'the crate\'s file alone' },
    { path: `${R}.assets`, includesObject: { class: '/Script/Engine.StaticMeshActor' }, label: 'the crate\'s' }] },
  { scenario: 'FOLDER: the lamp\'s emptied folder is deleted', toolName: 'manage_asset', arguments: { action: 'delete', path: '${captured:lampFolder}', force: true }, expected: 'success', assertions: [
    { path: `${R}.existsAfter`, equals: false, label: 'the folder is gone' },
    { path: `${R}.deletedCount`, equals: 0, label: 'the lamp, gone before the call, is not counted' }] },
  { scenario: 'FOLDER: only the crate is left in the yard\'s actor files', toolName: 'manage_asset', arguments: { action: 'list', path: YARD_ACTORS, recursive: true }, expected: 'success', assertions: [
    { path: `${R}.assets`, length: 1, label: 'one actor file left' },
    { path: `${R}.assets`, includesObject: { class: '/Script/Engine.StaticMeshActor' }, label: 'the crate\'s' }] },
  { scenario: 'Cleanup: leave the yard', toolName: 'manage_level', arguments: { action: 'create_level', levelPath: `${DIR}/After/L_After`, levelName: 'L_After' }, expected: 'success', timeoutMs: 60000 },
);
testCases.push({ scenario: 'Cleanup: the test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' });

runToolTests('asset-delete-referenced', testCases);

#!/usr/bin/env node
/**
 * manage_asset delete names what it changed: a forced delete of an asset that another asset still uses lists that
 * referencer under brokenReferences (the editor clears the reference to None), an unforced one keeps the asset and
 * lists it under referencedPaths, and a folder delete removes the assets inside the folder it was given.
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
// A folder is deleted whole: an actor placed from one of its Blueprints is named as broken, and a folder holding the
// open level closes it and names the untitled level the editor opened in its place.
testCases.push(
  { scenario: 'Setup: a Blueprint in its own folder', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: `${DIR}/Placed/BP_Placed`, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: place it in the open level', toolName: 'control_actor', arguments: { action: 'spawn_blueprint', blueprintPath: `${DIR}/Placed/BP_Placed`, actorName: `DeleteRefPlaced_${ts}`, location: { x: 0, y: 0, z: 200 } }, expected: 'success' },
  {
    scenario: 'FOLDER: the folder of a placed Blueprint names the level it breaks', toolName: 'manage_asset',
    arguments: { action: 'delete', path: `${DIR}/Placed` }, expected: 'success',
    assertions: [{ path: 'structuredContent.result.brokenReferences', minLength: 1, label: 'the open level is named' }],
  },
  { scenario: 'Setup: a level in its own folder, opened', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: `L_DeleteRef_${ts}`, levelPath: `${DIR}/Level`, bCreateWorldPartition: false, bUseExternalActors: false, loadAfterCreate: true, discardUnsaved: true, save: true }, expected: 'success' },
  {
    scenario: 'FOLDER: deleting the open level\'s folder closes it', toolName: 'manage_asset',
    arguments: { action: 'delete', path: `${DIR}/Level` }, expected: 'success',
    assertions: [{ path: 'structuredContent.result.closedLevel', exists: true, label: 'the closed level is named' }],
  },
);
testCases.push({ scenario: 'Cleanup: the test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' });

runToolTests('asset-delete-referenced', testCases);

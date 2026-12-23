#!/usr/bin/env node

import fs from 'node:fs';
import path from 'node:path';
import { runToolTests } from '../../test-runner.mjs';

const TEST_FOLDER = '/Game/MCPTest/CoreAssets';
const ts = Date.now();
const projectPath = process.env.UE_PROJECT_PATH ?? '/data/Game/MCPtest/MCPtest.uproject';
// UE_PROJECT_PATH names the project folder (as the server reads it); a .uproject path is taken too.
const projectDir = projectPath.endsWith('.uproject') ? path.dirname(projectPath) : projectPath;
const projectImportSource = path.join(
  projectDir,
  'Saved',
  `mcp-manage-asset-${ts}.obj`,
);
const relativeImportSource = `Saved/mcp-manage-asset-${ts}.obj`;
// A per-user config file that names one test material, as an importer's settings name the parent materials it copies
// from: no package refers to that material, yet the unreferenced report must not offer it for deletion.
const CONFIG_NAMED_MATERIAL = `M_ConfigNamed_${ts}`;
const configFixture = path.join(projectDir, 'Saved', 'Config', 'MCPTest', 'ConfigRefs.ini');

// Two glTF files exported from one Blender scene each: a mesh named after the file and a second one both call "Lid".
const CLASH_A = `ClashA_${ts}`;
const CLASH_B = `ClashB_${ts}`;
const CLASH_DIR = `${TEST_FOLDER}/Clash_${ts}`;
const clashGltf = (main) => JSON.stringify({
  asset: { version: '2.0' }, scene: 0, scenes: [{ nodes: [0, 1] }],
  nodes: [{ name: main, mesh: 0 }, { name: 'Lid', mesh: 1, translation: [0, 0, 100] }],
  meshes: [main, 'Lid'].map((name) => ({ name, primitives: [{ attributes: { POSITION: 0 } }] })),
  accessors: [{ bufferView: 0, componentType: 5126, count: 3, type: 'VEC3', min: [0, 0, 0], max: [100, 100, 0] }],
  bufferViews: [{ buffer: 0, byteLength: 36 }],
  buffers: [{ byteLength: 36, uri: `data:application/octet-stream;base64,${Buffer.from(new Float32Array([0, 0, 0, 0, 100, 0, 100, 0, 0]).buffer).toString('base64')}` }],
});

// The parameter audit imports this suite only to read its cases; it must not write the fixture.
const writesFixtures = !Array.isArray(globalThis.__capturedToolSuites);
if (writesFixtures) {
  fs.mkdirSync(path.dirname(projectImportSource), { recursive: true });
  fs.writeFileSync(projectImportSource, [
    'o MCPManageAssetImport',
    'v 0 0 0',
    'v 0 100 0',
    'v 100 0 0',
    'f 1 2 3',
    ''
  ].join('\n'));
  fs.mkdirSync(path.dirname(configFixture), { recursive: true });
  fs.writeFileSync(configFixture, `[MCPTest]\nMaterial=${TEST_FOLDER}/${CONFIG_NAMED_MATERIAL}.${CONFIG_NAMED_MATERIAL}\n`);
  for (const file of [CLASH_A, CLASH_B]) fs.writeFileSync(path.join(projectDir, 'Saved', `${file}.gltf`), clashGltf(file));
}

const asset = (name) => `${TEST_FOLDER}/${name}`;
// A one-triangle OBJ sent with the import call (sourceData).
const UPLOAD_OBJ = Buffer.from('v 0 0 0\nv 100 0 0\nv 0 100 0\nf 1 2 3\n').toString('base64');

const BASE_MATERIAL = asset(`M_AssetBase_${ts}`);
const INSTANCE = asset(`MI_AssetBase_${ts}`);
const RENDER_TARGET = `RT_Asset_${ts}`;
const IMPORTED_MESH = asset(`SM_Imported_${ts}`);
// import reads a destination without an object name as a folder (the asset keeps the file's name); the cases name it.
const EXISTING_STATIC_MESH = '/Game/MCPTest/TestMesh';
const DUPLICATE_SOURCE = asset(`M_DuplicateSource_${ts}`);
const DUPLICATE_DEST = asset(`M_DuplicateDest_${ts}`);
const DUPLICATE_ALIAS_SOURCE = asset(`M_DuplicateAliasSource_${ts}`);
const DUPLICATE_ALIAS_DEST = asset(`M_DuplicateAliasDest_${ts}`);
const RENAME_SOURCE = asset(`M_RenameSource_${ts}`);
const RENAME_DEST_NAME = `M_RenameDest_${ts}`;
const RENAME_ALIAS_SOURCE = asset(`M_RenameAliasSource_${ts}`);
const RENAME_ALIAS_DEST_NAME = `M_RenameAliasDest_${ts}`;
const MOVE_SOURCE = asset(`M_MoveSource_${ts}`);
const MOVE_DEST = asset(`Moved/M_MoveSource_${ts}`);
const MOVE_ALIAS_SOURCE = asset(`M_MoveAliasSource_${ts}`);
const MOVE_ALIAS_DEST = asset(`Moved/M_MoveAliasSource_${ts}`);
const DELETE_SOURCE = asset(`M_DeleteSource_${ts}`);
const DELETE_ALIAS_SOURCE = asset(`M_DeleteAliasSource_${ts}`);
const DELETE_BULK_SOURCE = asset(`M_DeleteBulkSource_${ts}`);
const BULK_RENAME_SOURCE = asset(`M_BulkRenameSource_${ts}`);
const BULK_DELETE_SOURCE = asset(`M_BulkDeleteSource_${ts}`);
const TAG_KEY = `MCPAssetTag_${ts}`;
const DIFF_BP = asset(`BP_Diff_${ts}`);
const DIFF_BP_COPY = asset(`BP_DiffCopy_${ts}`);
const TAG_VALUE = 'real-live';

const createMaterial = (name) => ({
  toolName: 'manage_asset',
  arguments: { action: 'create_material', name, path: TEST_FOLDER },
  expected: 'success|already exists'
});

const testCases = [
  // === SETUP ===
  // Revision control off, as the cases below expect (SOURCE_CONTROL_DISABLED): a provider an earlier session selected stays
  // in the editor's user settings, and one that cannot connect makes renames, moves and checkouts fail on it.
  { scenario: 'Setup: revision control off', toolName: 'manage_asset', arguments: { action: 'source_control_enable', provider: 'None' }, expected: 'success', foldTwin: false },
  { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
  { scenario: 'Setup: create moved folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: `${TEST_FOLDER}/Moved` }, expected: 'success|already exists' },
  { scenario: 'Setup: create bulk folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: `${TEST_FOLDER}/BulkFolder` }, expected: 'success|already exists' },
  { scenario: 'Setup: create base material', ...createMaterial(`M_AssetBase_${ts}`) },
  { scenario: 'Setup: create duplicate source', ...createMaterial(`M_DuplicateSource_${ts}`) },
  { scenario: 'Setup: create duplicate alias source', ...createMaterial(`M_DuplicateAliasSource_${ts}`) },
  { scenario: 'Setup: create rename source', ...createMaterial(`M_RenameSource_${ts}`) },
  { scenario: 'Setup: create rename alias source', ...createMaterial(`M_RenameAliasSource_${ts}`) },
  { scenario: 'Setup: create move source', ...createMaterial(`M_MoveSource_${ts}`) },
  { scenario: 'Setup: create move alias source', ...createMaterial(`M_MoveAliasSource_${ts}`) },
  { scenario: 'Setup: create delete source', ...createMaterial(`M_DeleteSource_${ts}`) },
  { scenario: 'Setup: create delete alias source', ...createMaterial(`M_DeleteAliasSource_${ts}`) },
  { scenario: 'Setup: create bulk delete source', ...createMaterial(`M_DeleteBulkSource_${ts}`) },
  { scenario: 'Setup: create bulk rename source', ...createMaterial(`M_BulkRenameSource_${ts}`) },
  { scenario: 'Setup: create bulk delete action source', ...createMaterial(`M_BulkDeleteSource_${ts}`) },
  { scenario: 'Setup: a material the open level will hold', ...createMaterial(`M_BulkHeld_${ts}`) },
  { scenario: 'Setup: a material deleted beside it', ...createMaterial(`M_BulkFree_${ts}`) },
  { scenario: 'Setup: create bulk folder rename source', toolName: 'manage_asset', arguments: { action: 'create_material', name: `M_BulkFolderSource_${ts}`, path: `${TEST_FOLDER}/BulkFolder` }, expected: 'success|already exists' },
  { scenario: 'Setup: create the material only a config file names', ...createMaterial(CONFIG_NAMED_MATERIAL) },

  // === CORE ASSET ACTIONS ===
  { scenario: 'ACTION: list', toolName: 'manage_asset', arguments: { action: 'list', path: TEST_FOLDER, recursive: true }, expected: 'success' },
  { scenario: 'OPTIONAL: list with includeMetadata', toolName: 'manage_asset', arguments: { action: 'list', path: TEST_FOLDER, recursive: true, includeMetadata: true }, expected: 'success' },
  // A /Game listing with limit 5 answered every nested folder (300 rows), on every page.
  { scenario: 'ACTION: list holds the folders to limit and counts them', toolName: 'manage_asset', arguments: { action: 'list', path: '/Game', limit: 1 }, expected: 'success', assertions: [{ path: 'structuredContent.result.folders', length: 1, label: 'one folder for limit 1' }, { path: 'structuredContent.result.folderCount', gte: 1, label: 'how many there are' }] },
  { scenario: 'ACTION: a later list page names no folders and still counts them', toolName: 'manage_asset', arguments: { action: 'list', path: '/Game', limit: 1, offset: 1 }, expected: 'success', assertions: [{ path: 'structuredContent.result.folders', length: 0, label: 'listed on the first page only' }, { path: 'structuredContent.result.folderCount', gte: 1, label: 'still counted' }] },
  { scenario: 'ACTION: list with a name filter narrows the folders too', toolName: 'manage_asset', arguments: { action: 'list', path: '/Game/MCPTest', filter: 'TestMesh' }, expected: 'success', assertions: [{ path: 'structuredContent.result.folders', length: 0, label: 'no subfolder is named like the filter, so none is listed' }] },
  { scenario: 'ACTION: import', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: relativeImportSource, destinationPath: `${IMPORTED_MESH}.SM_Imported_${ts}`, overwrite: true, save: true }, expected: 'success' },
  { scenario: 'ACTION: reimport the imported mesh from the file it came from', toolName: 'manage_asset', arguments: { action: 'reimport', assetPaths: [IMPORTED_MESH], save: true }, consent: { capability: 'asset.reimport', acknowledge: 'explicit' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.reimported', equals: 1, label: 'reimported' },
    { path: 'structuredContent.result.assets.0.saved', equals: true, label: 'and saved' },
  ] },
  { scenario: 'ACTION: reimport from a file named for it', toolName: 'manage_asset', arguments: { action: 'reimport', assetPaths: [IMPORTED_MESH], sourceFile: relativeImportSource, save: false }, consent: { capability: 'asset.reimport', acknowledge: 'explicit' }, expected: 'success' },
  { scenario: 'ERROR: reimport a material made in the editor', toolName: 'manage_asset', arguments: { action: 'reimport', assetPaths: [BASE_MATERIAL] }, consent: { capability: 'asset.reimport', acknowledge: 'explicit' }, expected: 'error|NOT_REIMPORTABLE' },
  { scenario: 'ERROR: reimport engine content', toolName: 'manage_asset', arguments: { action: 'reimport', assetPaths: ['/Engine/BasicShapes/Cube'] }, consent: { capability: 'asset.reimport', acknowledge: 'explicit' }, expected: 'error|ENGINE_CONTENT' },
  { scenario: 'ERROR: one sourceFile for two assets', toolName: 'manage_asset', arguments: { action: 'reimport', assetPaths: [IMPORTED_MESH, BASE_MATERIAL], sourceFile: relativeImportSource }, consent: { capability: 'asset.reimport', acknowledge: 'explicit' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'SECURITY: reimport refuses a source file outside the project', toolName: 'manage_asset', arguments: { action: 'reimport', assetPaths: [IMPORTED_MESH], sourceFile: '/etc/passwd' }, consent: { capability: 'asset.reimport', acknowledge: 'explicit' }, expected: 'error|SECURITY_VIOLATION' },
  // The second file's Lid is made beside the first's, which stays the first file's (UE 5.7 and later: on an older engine
  // the file's assets do not all land in the one folder, and none is renamed).
  { scenario: 'SETUP: import a glTF with a second mesh called Lid', minEngine: '5.7', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: `Saved/${CLASH_A}.gltf`, destinationPath: CLASH_DIR, save: true }, expected: 'success' },
  { scenario: 'ACTION: import another glTF with a mesh called Lid into the same folder', minEngine: '5.7', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: `Saved/${CLASH_B}.gltf`, destinationPath: CLASH_DIR, save: true }, expected: 'success', assertions: [
    { path: 'structuredContent.receipt.warnings', includes: `The file's StaticMesh Lid was imported as ${CLASH_DIR}/${CLASH_B}_Lid: ${CLASH_DIR}/Lid is already there and was left as it was.`, label: 'the warning names the Lid made beside the first' }] },
  { scenario: 'INFO: the first file\'s Lid is still its own', minEngine: '5.7', foldTwin: false, toolName: 'manage_asset', arguments: { action: 'get_metadata', assetPath: `${CLASH_DIR}/Lid` }, expected: 'success', assertions: [{ path: 'structuredContent.result.tags.AssetImportData', includes: `${CLASH_A}.gltf`, label: 'imported from the first file' }] },
  { scenario: 'INFO: the second file\'s Lid came in beside it', minEngine: '5.7', foldTwin: false, toolName: 'manage_asset', arguments: { action: 'get_metadata', assetPath: `${CLASH_DIR}/${CLASH_B}_Lid` }, expected: 'success', assertions: [{ path: 'structuredContent.result.tags.AssetImportData', includes: `${CLASH_B}.gltf`, label: 'imported from the second file' }] },
  { scenario: 'ACTION: import with importAnimations on a mesh-only source', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: relativeImportSource, destinationPath: asset(`SM_ImportedAnim_${ts}.SM_ImportedAnim_${ts}`), importAnimations: true, save: false }, expected: 'error|NO_ANIMATION_TAKE' },
  { scenario: 'ACTION: import refuses an unresolvable skeletonPath', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: relativeImportSource, destinationPath: asset(`SM_ImportedSkel_${ts}`), skeletonPath: '/Game/DoesNotExist/SK_Missing', save: false }, expected: 'error|skeleton' },
  { scenario: 'SECURITY: import rejects absolute host path', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: '/etc/passwd', destinationPath: asset(`T_AbsoluteImport_${ts}`) }, expected: 'error|SECURITY_VIOLATION' },
  { scenario: 'SECURITY: import rejects project traversal', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: '../outside.obj', destinationPath: asset(`T_TraversalImport_${ts}`) }, expected: 'error|SECURITY_VIOLATION' },
  { scenario: 'ACTION: import a file sent with the call', toolName: 'manage_asset', arguments: { action: 'import', sourceData: UPLOAD_OBJ, fileName: `SM_Uploaded_${ts}.obj`, destinationPath: TEST_FOLDER, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetPath', includes: `SM_Uploaded_${ts}`, label: 'the asset takes the file name' }] },
  { scenario: 'ERROR: import refuses sourcePath and sourceData together', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: relativeImportSource, sourceData: UPLOAD_OBJ, fileName: 'Both.obj', destinationPath: TEST_FOLDER }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'SECURITY: import refuses a sent file name with folders', toolName: 'manage_asset', arguments: { action: 'import', sourceData: UPLOAD_OBJ, fileName: '../../Escape.obj', destinationPath: TEST_FOLDER }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: import refuses sourceData that is not base64', toolName: 'manage_asset', arguments: { action: 'import', sourceData: '%%% not base64 %%%', fileName: 'Bad.obj', destinationPath: TEST_FOLDER }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: import refuses a file over the 3 MB one call may carry', toolName: 'manage_asset', arguments: { action: 'import', sourceData: 'A'.repeat(4194308), fileName: 'Big.obj', destinationPath: TEST_FOLDER }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ACTION: duplicate', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: DUPLICATE_SOURCE, destinationPath: DUPLICATE_DEST }, expected: 'success' },
  // A mesh the delete itself loads from disk is still held by its load request (LoaderImport on HiResMeshDescription and
  // RB_BodySetup_0). Deleting it then made the engine's two reference checks disagree, and the engine ran every later
  // delete on its legacy search, minutes each. The runner's setup deletes such a mesh, so the check below covers it too.
  { scenario: 'SETUP: a copy of the engine cube', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: '/Engine/EngineMeshes/Cube', destinationPath: asset(`SM_CubeCopy_${ts}`) }, expected: 'success' },
  { scenario: 'ACTION: delete the cube copy', toolName: 'manage_asset', arguments: { action: 'delete', path: asset(`SM_CubeCopy_${ts}`), force: true }, expected: 'success' },
  { scenario: 'VERIFY: deletes still use the engine fast reference search', toolName: 'inspect', arguments: { action: 'get_console_variables', names: ['Editor.UseLegacyGetReferencersForDeletion'] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.variables.0.value', notIncludes: 'true', label: 'the engine did not switch to its legacy search' },
    { path: 'structuredContent.result.variables.0.value', notIncludes: '1', label: 'not as a number either' },
  ] },
  { scenario: 'ACTION: duplicate_asset', toolName: 'manage_asset', arguments: { action: 'duplicate_asset', sourcePath: DUPLICATE_ALIAS_SOURCE, destinationPath: DUPLICATE_ALIAS_DEST }, expected: 'success' },
  // newName alone was refused for want of a destinationPath.
  { scenario: 'ACTION: duplicate with newName alone lands beside the source', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: DUPLICATE_SOURCE, newName: `M_DuplicateBeside_${ts}` }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetPath', equals: asset(`M_DuplicateBeside_${ts}`), label: 'in the source folder' }] },
  { scenario: 'ACTION: rename', toolName: 'manage_asset', arguments: { action: 'rename', sourcePath: RENAME_SOURCE, newName: RENAME_DEST_NAME }, expected: 'success' },
  { scenario: 'ACTION: rename_asset', toolName: 'manage_asset', arguments: { action: 'rename_asset', sourcePath: RENAME_ALIAS_SOURCE, newName: RENAME_ALIAS_DEST_NAME }, expected: 'success' },
  { scenario: 'ACTION: move', toolName: 'manage_asset', arguments: { action: 'move', sourcePath: MOVE_SOURCE, destinationPath: MOVE_DEST }, expected: 'success' },
  { scenario: 'ACTION: move_asset', toolName: 'manage_asset', arguments: { action: 'move_asset', sourcePath: MOVE_ALIAS_SOURCE, destinationPath: MOVE_ALIAS_DEST }, expected: 'success' },

  // === DELETE VARIANTS ===
  { scenario: 'DELETE: delete', toolName: 'manage_asset', arguments: { action: 'delete', path: DELETE_SOURCE, force: true }, expected: 'success' },
  { scenario: 'DELETE: delete_asset', toolName: 'manage_asset', arguments: { action: 'delete_asset', assetPath: DELETE_ALIAS_SOURCE, force: true }, expected: 'success' },
  { scenario: 'DELETE: delete_assets', toolName: 'manage_asset', arguments: { action: 'delete_assets', paths: [DELETE_BULK_SOURCE], force: true }, expected: 'success' },

  // === INFO / METADATA ===
  { scenario: 'CREATE: create_folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: `${TEST_FOLDER}/SubFolder` }, expected: 'success|already exists' },
  { scenario: 'INFO: search_assets', toolName: 'manage_asset', arguments: { action: 'search_assets', searchText: `AssetBase_${ts}`, packagePaths: [TEST_FOLDER], recursivePaths: true, recursiveClasses: true, limit: 5, offset: 0 }, expected: 'success' },
  // options.aggregate counts a list in the plugin instead of sending it.
  { scenario: 'INFO: aggregate counts engine shapes by class instead of listing them', toolName: 'manage_asset', arguments: { action: 'search_assets', packagePaths: ['/Engine/BasicShapes'], recursivePaths: true, limit: 50 }, options: { aggregate: { groupBy: 'classPath', sample: 2 } }, expected: 'success', assertions: [
    { path: 'structuredContent.aggregate.field', equals: 'assets', label: 'the asset list is the one counted' },
    { path: 'structuredContent.aggregate.total', gte: 5, label: 'every shape counted' },
    { path: 'structuredContent.aggregate.groups.0.count', gte: 1, label: 'grouped by class, most common first' },
    { path: 'structuredContent.result.assets', length: 0, label: 'the list itself is not sent' },
  ] },
  { scenario: 'ERROR: aggregate refuses a sample past 10', toolName: 'manage_asset', arguments: { action: 'search_assets', packagePaths: ['/Engine/BasicShapes'], limit: 5 }, options: { aggregate: { sample: 20 } }, expected: 'error|INVALID_OPTIONS' },
  { scenario: 'ACTION: save_all under manage_asset (an alias) saves the named package', toolName: 'manage_asset', arguments: { action: 'save_all', assetPaths: [BASE_MATERIAL] }, expected: 'success' },
  { scenario: 'INFO: get_dependencies', toolName: 'manage_asset', arguments: { action: 'get_dependencies', assetPath: BASE_MATERIAL }, expected: 'success', assertions: [{ path: 'structuredContent.result.dependencies', exists: true, label: 'the list is a field of the reply, not under details' }] },
  { scenario: 'INFO: get_dependencies referencers', toolName: 'manage_asset', arguments: { action: 'get_dependencies', assetPath: BASE_MATERIAL, referencers: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.referencers', exists: true, label: 'the list is a field of the reply, not under details' }] },
  { scenario: 'INFO: get_source_control_state', toolName: 'manage_asset', arguments: { action: 'get_source_control_state', assetPath: BASE_MATERIAL, recursive: true }, expected: { condition: 'success', errorPattern: 'SC_DISABLED' } },
  { scenario: 'ACTION: analyze_graph', toolName: 'manage_asset', arguments: { action: 'analyze_graph', assetPath: BASE_MATERIAL }, expected: 'success' },
  { scenario: 'INFO: get_asset_graph', toolName: 'manage_asset', arguments: { action: 'get_asset_graph', assetPath: BASE_MATERIAL, maxDepth: 2 }, expected: 'success' },
  { scenario: 'CREATE: create_thumbnail', toolName: 'manage_asset', arguments: { action: 'create_thumbnail', assetPath: BASE_MATERIAL, width: 64, height: 64, outputPath: `Saved/MCPTest/Thumbnails/M_Base_${ts}.png` }, expected: 'success' },
  { scenario: 'OPTIONAL: create_thumbnail replaces its last picture under Saved', toolName: 'manage_asset', arguments: { action: 'create_thumbnail', assetPath: BASE_MATERIAL, width: 32, height: 32, outputPath: `Saved/MCPTest/Thumbnails/M_Base_${ts}.png` }, expected: 'success' },
  { scenario: 'Setup: a thumbnail outside Saved', toolName: 'manage_asset', arguments: { action: 'create_thumbnail', assetPath: BASE_MATERIAL, width: 32, height: 32, outputPath: `Intermediate/MCPTest/M_Base_${ts}.png` }, expected: 'success' },
  { scenario: 'ERROR: create_thumbnail keeps a file that is there', dependsOn: 'Setup: a thumbnail outside Saved', toolName: 'manage_asset', arguments: { action: 'create_thumbnail', assetPath: BASE_MATERIAL, width: 32, height: 32, outputPath: `Intermediate/MCPTest/M_Base_${ts}.png` }, expected: 'error|FILE_EXISTS' },
  { scenario: 'OPTIONAL: create_thumbnail replaces it when asked', toolName: 'manage_asset', arguments: { action: 'create_thumbnail', assetPath: BASE_MATERIAL, width: 32, height: 32, outputPath: `Intermediate/MCPTest/M_Base_${ts}.png`, overwrite: true }, expected: 'success' },
  { scenario: 'CONFIG: set_tags', toolName: 'manage_asset', arguments: { action: 'set_tags', assetPath: BASE_MATERIAL, tags: [TAG_KEY] }, expected: 'success' },
  { scenario: 'INFO: get_metadata', toolName: 'manage_asset', arguments: { action: 'get_metadata', assetPath: BASE_MATERIAL }, expected: 'success' },
  { scenario: 'CONFIG: set_metadata', toolName: 'manage_asset', arguments: { action: 'set_metadata', assetPath: BASE_MATERIAL, metadata: { [TAG_KEY]: TAG_VALUE } }, expected: 'success' },
  { scenario: 'ACTION: validate', toolName: 'manage_asset', arguments: { action: 'validate', assetPath: BASE_MATERIAL }, expected: 'success' },
  { scenario: 'SETUP: a Blueprint to diff', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_Diff_${ts}`, savePath: TEST_FOLDER, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'SETUP: a copy of it', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: DIFF_BP, destinationPath: DIFF_BP_COPY }, expected: 'success' },
  { scenario: 'INFO: diff_asset against its saved file', toolName: 'manage_asset', arguments: { action: 'diff_asset', assetPath: DIFF_BP }, expected: 'success', assertions: [{ path: 'structuredContent.result.identical', equals: true, label: 'a just-saved Blueprint matches its file' }] },
  { scenario: 'INFO: diff_asset against another asset', toolName: 'manage_asset', arguments: { action: 'diff_asset', assetPath: DIFF_BP, againstPath: DIFF_BP_COPY }, expected: 'success', assertions: [{ path: 'structuredContent.result.identical', equals: true, label: 'a copy matches its source' }] },
  { scenario: 'ERROR: diff_asset refuses a material', toolName: 'manage_asset', arguments: { action: 'diff_asset', assetPath: BASE_MATERIAL }, expected: 'error|UNSUPPORTED_ASSET_TYPE' },
  { scenario: 'Cleanup: delete the diffed Blueprints', toolName: 'manage_asset', arguments: { action: 'delete_assets', paths: [DIFF_BP, DIFF_BP_COPY], force: true }, expected: 'success|not found' },
  { scenario: 'ACTION: fixup_redirectors', toolName: 'manage_asset', arguments: { action: 'fixup_redirectors', directoryPath: TEST_FOLDER, checkoutFiles: false }, expected: 'success' },
  { scenario: 'INFO: find_by_tag', toolName: 'manage_asset', arguments: { action: 'find_by_tag', tag: TAG_KEY }, expected: 'success' },
  { scenario: 'ACTION: generate_report', toolName: 'manage_asset', arguments: { action: 'generate_report', directory: TEST_FOLDER, reportType: 'Summary' }, expected: 'success' },
  { scenario: 'OPTIONAL: generate_report with outputPath', toolName: 'manage_asset', arguments: { action: 'generate_report', directory: TEST_FOLDER, reportType: 'Summary', outputPath: `Saved/MCPTest/AssetReport_${ts}.json` }, expected: 'success' },
  { scenario: 'ACTION: generate_report unreferenced lists only what nothing uses', toolName: 'manage_asset', arguments: { action: 'generate_report', directory: TEST_FOLDER, reportType: 'unreferenced' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.reportType', equals: 'unreferenced', label: 'the unreferenced report' },
    { path: 'structuredContent.result.scanned', gte: 1, label: 'the folder was read' },
    { path: 'structuredContent.result.configReferenced', includesObject: { name: CONFIG_NAMED_MATERIAL, configFiles: { length: 1 } }, label: 'the material only a config file names is held back from the candidates, with that file' },
  ] },

  // === MATERIAL / MESH ACTIONS ===
  { scenario: 'CREATE: create_material', toolName: 'manage_asset', arguments: { action: 'create_material', name: `M_CreateAction_${ts}`, path: TEST_FOLDER }, expected: 'success|already exists' },
  // A new asset is no undo step (undo deletes none): the reply says so, where it said nothing about undo at all.
  { scenario: 'CREATE: a new asset says undo does not take it back', toolName: 'manage_asset', arguments: { action: 'create_material', name: `M_NoUndoStep_${ts}`, path: TEST_FOLDER }, expected: 'success', assertions: [
    { path: 'structuredContent.result.undo.undoable', equals: false, label: 'not undoable' }, { path: 'structuredContent.result.undo.reasonCode', equals: 'NO_UNDO_STEP', label: 'and why' }] },
  { scenario: 'CREATE: create_material_instance', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: `MI_AssetBase_${ts}`, parentMaterial: BASE_MATERIAL, savePath: TEST_FOLDER }, expected: 'success|already exists' },
  { scenario: 'OPTIONAL: create_material_instance via savePath', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: `MI_AssetSavePath_${ts}`, parentMaterial: BASE_MATERIAL, savePath: TEST_FOLDER }, expected: 'success|already exists' },
  // audit_project: the folder's facts and the audits as rules. The material nothing uses is unused; the instance made of
  // the base material is in its blast; a rule of the caller's own lists the instances.
  { scenario: 'ACTION: audit_project finds what nothing uses', toolName: 'manage_asset', arguments: { action: 'audit_project', paths: [TEST_FOLDER], audits: ['unused', 'broken', 'cycles'], maxFindings: 500, budgetMs: 20000 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'ok', label: 'the rules ran' },
    { path: 'structuredContent.result.findings.unused', includes: `${TEST_FOLDER}/M_CreateAction_${ts}`, label: 'the material nothing uses' },
    { path: 'structuredContent.result.facts.assets', gte: 2, label: 'the folder\'s packages are facts' },
  ] },
  { scenario: 'ACTION: audit_project blast of the base material, level actors included', toolName: 'manage_asset', arguments: { action: 'audit_project', paths: [TEST_FOLDER], changed: [BASE_MATERIAL], level: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.findings.blast.0.assets', includes: `${TEST_FOLDER}/MI_AssetBase_${ts}`, label: 'the instance made of it' },
  ] },
  { scenario: 'ACTION: audit_project runs a rule of the caller\'s own', toolName: 'manage_asset', arguments: { action: 'audit_project', paths: [TEST_FOLDER], audits: [], rules: 'instance(A) :- asset(A), cls(A,"MaterialInstanceConstant"). #show instance/1.' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.findings.customCount', gte: 2, label: 'the instances made above' },
  ] },
  { scenario: 'ERROR: audit_project refuses #include in rules', toolName: 'manage_asset', arguments: { action: 'audit_project', audits: [], rules: '#include "Config/DefaultEngine.ini".' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: audit_project refuses an unknown audit', toolName: 'manage_asset', arguments: { action: 'audit_project', audits: ['everything'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: audit_project refuses blast with nothing changed', toolName: 'manage_asset', arguments: { action: 'audit_project', audits: ['blast'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: audit_project refuses rules that do not parse', toolName: 'manage_asset', arguments: { action: 'audit_project', audits: [], rules: 'a :- b(.' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CREATE: create_render_target', toolName: 'manage_asset', arguments: { action: 'create_render_target', name: RENDER_TARGET, packagePath: TEST_FOLDER, width: 256, height: 256, format: 'RGBA16F' }, expected: 'success|already exists' },
  { scenario: 'OPTIONAL: create_render_target via packagePath', toolName: 'manage_asset', arguments: { action: 'create_render_target', name: `RT_AssetPackagePath_${ts}`, packagePath: TEST_FOLDER, width: 128, height: 128 }, expected: 'success|already exists' },
  { scenario: 'OPTIONAL: create_render_target via renderTargetPath', toolName: 'manage_asset', arguments: { action: 'create_render_target', renderTargetPath: `${TEST_FOLDER}/RT_AssetFullPath_${ts}`, width: 64, height: 64, save: false }, expected: 'success|already exists' },
  { scenario: 'CREATE: create_render_target save false', toolName: 'manage_asset', arguments: { action: 'create_render_target', name: `RT_Asset_NoSave_${ts}`, packagePath: TEST_FOLDER, width: 128, height: 128, save: false }, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.saved', equals: false, label: 'save flag preserved' }] },
  { scenario: 'ACTION: generate_lods', toolName: 'manage_asset', arguments: { action: 'generate_lods', assetPath: EXISTING_STATIC_MESH, lodCount: 2 }, expected: 'success' },
  { scenario: 'OPTIONAL: generate_lods over assetPaths', toolName: 'manage_asset', arguments: { action: 'generate_lods', assetPaths: [EXISTING_STATIC_MESH], lodCount: 2 }, expected: 'success' },
  { scenario: 'OPTIONAL: generate_lods in place of LODs with geometry of their own', toolName: 'manage_asset', arguments: { action: 'generate_lods', assetPath: EXISTING_STATIC_MESH, lodCount: 2, replaceImportedLods: true }, expected: 'success' },
  { scenario: 'ERROR: generate_lods asks before it replaces those', toolName: 'manage_asset', arguments: { action: 'generate_lods', assetPath: EXISTING_STATIC_MESH, lodCount: 2, replaceImportedLods: true }, consent: null, expected: 'error|CONSENT_REQUIRED' },
  { scenario: 'ERROR: set_mesh_materials leaves engine content alone', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: '/Engine/BasicShapes/Cube', materials: [{ slot: 0, materialPath: BASE_MATERIAL }] }, expected: 'error|ENGINE_CONTENT' },
  // The material goes into the mesh ASSET's slot: the reply lists every slot with what it now holds.
  { scenario: 'ACTION: set_mesh_materials', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: EXISTING_STATIC_MESH, materials: [{ slot: 0, materialPath: BASE_MATERIAL }] }, expected: 'success', assertions: [{ path: 'structuredContent.result.materialSlots.0.material', includes: `M_AssetBase_${ts}`, label: 'slot 0 now holds the material' }] },
  { scenario: 'OPTIONAL: set_mesh_materials without saving', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: EXISTING_STATIC_MESH, materials: [{ slot: 0, materialPath: BASE_MATERIAL }], save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.saved', equals: false, label: 'save false leaves the package unsaved' }] },
  { scenario: 'ERROR: set_mesh_materials names a slot the mesh does not have', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: EXISTING_STATIC_MESH, materials: [{ slot: 99, materialPath: BASE_MATERIAL }] }, expected: 'error|MATERIAL_SLOTS_REFUSED' },
  { scenario: 'ERROR: set_mesh_materials refuses a material that does not load', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: EXISTING_STATIC_MESH, materials: [{ slot: 0, materialPath: `${TEST_FOLDER}/M_NotThere_${ts}` }] }, expected: 'error|MATERIAL_SLOTS_REFUSED' },
  { scenario: 'OPTIONAL: set_mesh_materials on several meshes at once', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPaths: [EXISTING_STATIC_MESH], materials: [{ slot: 0, materialPath: BASE_MATERIAL }] }, expected: 'success', assertions: [{ path: 'structuredContent.result.meshes.0.assetPath', includes: 'TestMesh', label: 'one row per mesh' }] },
  { scenario: 'ERROR: set_mesh_materials on several meshes names a slot none has', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPaths: [EXISTING_STATIC_MESH], materials: [{ slot: 'NoSuchSlot', materialPath: BASE_MATERIAL }] }, expected: 'error|MATERIAL_SLOTS_PARTIAL' },
  { scenario: 'ACTION: set_mesh_collision complex, unsaved', toolName: 'manage_asset', arguments: { action: 'set_mesh_collision', assetPath: EXISTING_STATIC_MESH, collisionType: 'complex', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.shapeCount', equals: 0, label: 'complex keeps no simple shapes' }, { path: 'structuredContent.result.saved', equals: false, label: 'save false leaves the mesh unsaved' }] },
  { scenario: 'ACTION: set_mesh_collision box', toolName: 'manage_asset', arguments: { action: 'set_mesh_collision', assetPath: EXISTING_STATIC_MESH, collisionType: 'box' }, expected: 'success', assertions: [{ path: 'structuredContent.result.shapeCount', equals: 1, label: 'one box fitted to the bounds' }] },
  { scenario: 'ERROR: set_mesh_collision refuses an engine mesh', toolName: 'manage_asset', arguments: { action: 'set_mesh_collision', assetPath: '/Engine/BasicShapes/Cube', collisionType: 'box' }, expected: 'error|ENGINE_CONTENT' },
  { scenario: 'ACTION: export_mesh writes a glb', toolName: 'manage_asset', arguments: { action: 'export_mesh', assetPath: '/Engine/BasicShapes/Cube', format: 'glb', outputPath: 'Saved/MCPTest/Exports' }, expected: 'success', assertions: [{ path: 'structuredContent.result.bytes', gte: 100, label: 'a glb file was written' }] },
  { scenario: 'ERROR: export_mesh refuses a path outside the project', toolName: 'manage_asset', arguments: { action: 'export_mesh', assetPath: '/Engine/BasicShapes/Cube', outputPath: '../../Outside/Cube.glb' }, expected: 'error|SECURITY_VIOLATION' },
  { scenario: 'SETUP: export_mesh writes to its default folder', toolName: 'manage_asset', arguments: { action: 'export_mesh', assetPath: '/Engine/BasicShapes/Cube' }, expected: 'success', assertions: [{ path: 'structuredContent.result.path', includes: 'Saved/Exports/Cube.glb', label: 'written under Saved/Exports' }] },
  { scenario: 'CLEANUP: delete_output_file removes the export from Saved/Exports', toolName: 'system_control', arguments: { action: 'delete_output_file', path: 'Saved/Exports/Cube.glb' }, expected: 'success', assertions: [{ path: 'structuredContent.result.deleted', equals: true, label: 'the export is gone' }] },
  { scenario: 'ACTION: export_mesh writes a skinned mesh as glb', toolName: 'manage_asset', arguments: { action: 'export_mesh', assetPath: '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP', format: 'glb', outputPath: 'Saved/MCPTest/Exports' }, expected: 'success', assertions: [{ path: 'structuredContent.result.bytes', gte: 1000, label: 'a glb file was written' }] },
  // The FBX exporter needs rendering for a skinned mesh: an editor started with -nullrhi refuses it (RENDERING_UNAVAILABLE,
  // skipped through absentOn), and the imports of that file below are skipped with it.
  { scenario: 'SETUP: export_mesh writes a skinned fbx to import', toolName: 'manage_asset', arguments: { action: 'export_mesh', assetPath: '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP', format: 'fbx', outputPath: 'Saved/MCPTest/Exports' }, expected: 'success' },
  { scenario: 'ACTION: import binds a skeletal mesh to an existing skeleton', dependsOn: 'SETUP: export_mesh writes a skinned fbx to import', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: 'Saved/MCPTest/Exports/TutorialTPP.fbx', destinationPath: asset(`SK_SharedSkeleton_${ts}`), skeletonPath: '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_Skeleton', importMesh: true, createPhysicsAsset: false, importMorphTargets: false, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.skeleton', equals: '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_Skeleton.TutorialTPP_Skeleton', label: 'the mesh uses the existing skeleton' }, { path: 'structuredContent.result.physicsAsset', equals: '', label: 'no physics asset was made' }] },
  { scenario: 'ACTION: import names the skeletal mesh and reuses a physics asset', dependsOn: 'SETUP: export_mesh writes a skinned fbx to import', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: 'Saved/MCPTest/Exports/TutorialTPP.fbx', destinationPath: `${asset(`SK_Named_${ts}`)}.SK_Named_${ts}`, skeletonPath: '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_Skeleton', importMesh: true, physicsAssetPath: '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_PhysicsAsset', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.physicsAsset', equals: '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_PhysicsAsset.TutorialTPP_PhysicsAsset', label: 'the given physics asset is used' }] },
  { scenario: 'SETUP: import a mesh under the source file\'s own name', dependsOn: 'SETUP: export_mesh writes a skinned fbx to import', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: 'Saved/MCPTest/Exports/TutorialTPP.fbx', destinationPath: asset(`SrcName_${ts}`), skeletonPath: '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_Skeleton', importMesh: true, createPhysicsAsset: false, save: false }, expected: 'success' },
  { scenario: 'ERROR: import refuses to replace an asset that only has the source file\'s name', dependsOn: 'SETUP: export_mesh writes a skinned fbx to import', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: 'Saved/MCPTest/Exports/TutorialTPP.fbx', destinationPath: `${asset(`SrcName_${ts}`)}/A_Take.A_Take`, skeletonPath: '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_Skeleton', overwrite: true, save: false }, expected: 'error|SOURCE_NAME_TAKEN' },
  { scenario: 'ERROR: import refuses a missing physics asset', dependsOn: 'SETUP: export_mesh writes a skinned fbx to import', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: 'Saved/MCPTest/Exports/TutorialTPP.fbx', destinationPath: asset(`SK_NoPhysics_${ts}`), physicsAssetPath: '/Game/DoesNotExist/PA_Missing', save: false }, expected: 'error|PHYSICS_ASSET_NOT_FOUND' },
  { scenario: 'ADD: add_material_parameter', toolName: 'manage_asset', arguments: { action: 'add_material_parameter', assetPath: BASE_MATERIAL, parameterName: `ScalarParam_${ts}`, parameterType: 'Scalar', value: 0.5 }, expected: 'success|already exists' },
  { scenario: 'INFO: list_instances', toolName: 'manage_asset', arguments: { action: 'list_instances', assetPath: BASE_MATERIAL }, expected: 'success' },
  { scenario: 'ACTION: reset_instance_parameters', toolName: 'manage_asset', arguments: { action: 'reset_instance_parameters', assetPath: INSTANCE }, expected: 'success' },
  { scenario: 'ACTION: reparent_instance moves the instance onto another material', toolName: 'manage_asset', arguments: { action: 'reparent_instance', assetPath: INSTANCE, parentPath: asset(`M_CreateAction_${ts}`) }, expected: 'success', assertions: [{ path: 'structuredContent.result.parent', includes: `M_CreateAction_${ts}`, label: 'the new parent is read back' }, { path: 'structuredContent.result.previousParent', includes: `M_AssetBase_${ts}`, label: 'the old parent is named' }] },
  { scenario: 'ERROR: reparent_instance refuses the instance as its own parent', toolName: 'manage_asset', arguments: { action: 'reparent_instance', assetPath: INSTANCE, parentPath: INSTANCE }, expected: 'error|INVALID_PARENT' },
  { scenario: 'ERROR: reparent_instance refuses a parent that does not exist', toolName: 'manage_asset', arguments: { action: 'reparent_instance', assetPath: INSTANCE, parentPath: `${TEST_FOLDER}/M_NotThere_${ts}` }, expected: 'error|PARENT_NOT_FOUND' },
  { scenario: 'ERROR: set_property refuses the instance as its own Parent', toolName: 'inspect', arguments: { action: 'set_property', objectPath: INSTANCE, propertyName: 'Parent', value: INSTANCE }, expected: 'error|INVALID_PARENT' },
  { scenario: 'ACTION: set_property Parent puts the instance back on its first material', toolName: 'inspect', arguments: { action: 'set_property', objectPath: INSTANCE, propertyName: 'Parent', value: BASE_MATERIAL }, expected: 'success', assertions: [{ path: 'structuredContent.result.value', includes: `M_AssetBase_${ts}`, label: 'Parent reads the first material again' }] },
  { scenario: 'INFO: exists', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: BASE_MATERIAL }, expected: 'success' },
  { scenario: 'INFO: exists several assetPaths', toolName: 'manage_asset', arguments: { action: 'exists', assetPaths: [BASE_MATERIAL, `${TEST_FOLDER}/M_NotThere_${ts}`] }, expected: 'success' },
  { scenario: 'INFO: get_material_stats', toolName: 'manage_asset', arguments: { action: 'get_material_stats', assetPath: BASE_MATERIAL }, expected: 'success' },
  { scenario: 'ACTION: nanite_rebuild_mesh', toolName: 'manage_asset', arguments: { action: 'nanite_rebuild_mesh', assetPath: EXISTING_STATIC_MESH }, expected: 'success' },
  { scenario: 'OPTIONAL: nanite_rebuild_mesh keeps half the triangles', toolName: 'manage_asset', arguments: { action: 'nanite_rebuild_mesh', assetPath: EXISTING_STATIC_MESH, trianglePercent: 50 }, expected: 'success', assertions: [{ path: 'structuredContent.result.trianglePercent', equals: 50, label: 'trianglePercent applied' }] },
  { scenario: 'OPTIONAL: nanite_rebuild_mesh does several meshes in one call', toolName: 'manage_asset', arguments: { action: 'nanite_rebuild_mesh', assetPaths: [EXISTING_STATIC_MESH] }, expected: 'success', assertions: [{ path: 'structuredContent.result.meshes.0.naniteEnabled', equals: true, label: 'the mesh row reads Nanite on' }] },
  { scenario: 'ACTION: bulk_rename', toolName: 'manage_asset', arguments: { action: 'bulk_rename', assetPaths: [BULK_RENAME_SOURCE], pattern: `M_BulkRenameSource_${ts}`, replacement: `M_BulkRenamed_${ts}` }, expected: 'success' },
  { scenario: 'ACTION: bulk_rename folderPath options', toolName: 'manage_asset', arguments: { action: 'bulk_rename', folderPath: `${TEST_FOLDER}/BulkFolder`, searchText: `M_BulkFolderSource_${ts}`, replaceText: `M_BulkFolderRenamed_${ts}`, prefix: 'P_', suffix: '_S', checkoutFiles: false }, expected: 'success' },
  { scenario: 'ACTION: bulk_rename explicit renames under one consent', toolName: 'manage_asset', arguments: { action: 'bulk_rename', renames: [{ sourcePath: asset(`M_BulkRenamed_${ts}`), newName: `M_BulkExplicit_${ts}` }] }, expected: 'success' },
  { scenario: 'ACTION: bulk_delete', toolName: 'manage_asset', arguments: { action: 'bulk_delete', assetPaths: [BULK_DELETE_SOURCE], fixupRedirectors: false }, expected: 'success' },
  // An actor of the open level, never saved, holds the material only in memory: the engine deleted none of a batch that
  // held one such asset. The held one is kept and named with its holder, and the rest go.
  { scenario: 'Setup: a cube of the open level that uses the held material', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `MCP_BulkHolder_${ts}`, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: the cube wears it', toolName: 'control_actor', arguments: { action: 'set_material', actorName: `MCP_BulkHolder_${ts}`, materialPath: asset(`M_BulkHeld_${ts}`), materialSlot: 0 }, expected: 'success' },
  { scenario: 'ACTION: bulk_delete keeps an asset an actor in the open level uses and deletes the rest', toolName: 'manage_asset', arguments: { action: 'bulk_delete', assetPaths: [asset(`M_BulkHeld_${ts}`), asset(`M_BulkFree_${ts}`)], fixupRedirectors: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.referenced', length: 1, label: 'the worn material is kept' },
    { path: 'structuredContent.result.referenced.0.referencedBy', minLength: 1, label: 'with the level that uses it' },
  ] },
  { scenario: 'READ: the material beside it is gone', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: asset(`M_BulkFree_${ts}`) }, expected: 'success', assertions: [{ path: 'structuredContent.result.exists', equals: false, label: 'the free one was deleted' }] },
  { scenario: 'READ: the held material is still there', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: asset(`M_BulkHeld_${ts}`) }, expected: 'success', assertions: [{ path: 'structuredContent.result.exists', equals: true, label: 'the held one was kept' }] },
  { scenario: 'Cleanup: the holder cube', toolName: 'control_actor', arguments: { action: 'delete', actorName: `MCP_BulkHolder_${ts}` }, expected: 'success' },
  { scenario: 'ACTION: source_control_checkout', toolName: 'manage_asset', arguments: { action: 'source_control_checkout', paths: [BASE_MATERIAL] }, expected: { condition: 'success', errorPattern: 'SOURCE_CONTROL_DISABLED' } },
  { scenario: 'ACTION: source_control_submit', toolName: 'manage_asset', arguments: { action: 'source_control_submit', paths: [BASE_MATERIAL], description: 'Parameter coverage submit' }, expected: { condition: 'success', errorPattern: 'SOURCE_CONTROL_DISABLED' } },
  { scenario: 'ACTION: source_control_enable with provider None turns revision control off', toolName: 'manage_asset', arguments: { action: 'source_control_enable', provider: 'None' }, expected: 'success', assertions: [{ path: 'structuredContent.result.provider', equals: 'None', label: 'no provider on' }] },
  { scenario: 'ACTION: source_control_enable refuses a provider no plugin registers', toolName: 'manage_asset', arguments: { action: 'source_control_enable', provider: 'NoSuchProvider' }, expected: 'error' },
  { scenario: 'ACTION: source_control_commit_all on a project with no repository', toolName: 'manage_asset', arguments: { action: 'source_control_commit_all', description: 'Parameter coverage snapshot', userName: 'Coverage Bot', userEmail: 'coverage@example.com' }, expected: { condition: 'success', errorPattern: 'NO_REPOSITORY' } },
  { scenario: 'ERROR: source_control_init refuses a quote in the identity', toolName: 'manage_asset', arguments: { action: 'source_control_init', userName: 'Bot" --global x', userEmail: 'coverage@example.com' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ACTION: source_control_init identity options', toolName: 'manage_asset', arguments: { action: 'source_control_init', description: 'Parameter coverage init', userName: 'Coverage Bot', userEmail: 'coverage@example.com' }, expected: 'success', assertions: [{ path: 'structuredContent.result.commit', exists: true, label: 'the project is staged and committed (git ran in the project, not where the editor runs)' }] },
  { scenario: 'ACTION: source_control_commit_all snapshots the new repository', toolName: 'manage_asset', arguments: { action: 'source_control_commit_all', description: 'Parameter coverage snapshot' }, expected: 'success' },
  // init turned Git on for the project: off again, or every later delete is a staged git removal and an asset made
  // again at a deleted path is refused.
  { scenario: 'Cleanup: source control off after init', toolName: 'manage_asset', arguments: { action: 'source_control_enable', provider: 'None' }, expected: 'success', assertions: [{ path: 'structuredContent.result.provider', equals: 'None', label: 'revision control is off again' }] },

  // === MATERIAL GRAPH ACTIONS ===
  // A material graph edit is one undo step, as the material editor's own is: it left none before, and said nothing.
  { scenario: 'ADD: a material node is one undo step', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: BASE_MATERIAL, type: 'Constant', defaultValue: 0.5, x: -200, y: 160 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'undoable' }, { path: 'structuredContent.result.undo.transactionScope', equals: 'Material: add_material_node', label: 'named by its action' }] },
  { scenario: 'UPDATE: undo takes the material node back', toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success', assertions: [{ path: 'structuredContent.result.transaction', equals: 'Material: add_material_node', label: 'the node add was the step undone' }] },
  { scenario: 'ADD: add_material_node constant', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: BASE_MATERIAL, type: 'Constant', defaultValue: 0.25, x: -200, y: 0 }, expected: 'success|already exists', captureResult: { key: 'constantNodeId', fromField: 'result.nodeId' } },
  { scenario: 'ADD: add_material_node multiply', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: BASE_MATERIAL, nodeType: 'Multiply', posX: 0, posY: 0 }, expected: 'success|already exists', captureResult: { key: 'multiplyNodeId', fromField: 'result.nodeId' } },
  { scenario: 'CONNECT: connect_material_pins', toolName: 'manage_asset', arguments: { action: 'connect_material_pins', assetPath: BASE_MATERIAL, sourceNodeId: '${captured:constantNodeId}', sourcePin: '0', targetNodeId: '${captured:multiplyNodeId}', targetPin: 'A' }, expected: 'success' },
  { scenario: 'ACTION: break_material_connections', toolName: 'manage_asset', arguments: { action: 'break_material_connections', assetPath: BASE_MATERIAL, nodeId: '${captured:multiplyNodeId}', pinName: 'A' }, expected: 'success' },
  { scenario: 'INFO: get_material_node_details', toolName: 'manage_asset', arguments: { action: 'get_material_node_details', assetPath: BASE_MATERIAL, nodeId: '${captured:multiplyNodeId}' }, expected: 'success' },
  { scenario: 'OPTIONAL: get_material_node_details by expressionIndex', toolName: 'manage_asset', arguments: { action: 'get_material_node_details', assetPath: BASE_MATERIAL, expressionIndex: 0 }, expected: 'success' },
  { scenario: 'OPTIONAL: get_node_properties by expressionIndex', toolName: 'manage_asset', arguments: { action: 'get_node_properties', assetPath: BASE_MATERIAL, expressionIndex: 0 }, expected: 'success', assertions: [{ path: 'structuredContent.result.type', exists: true, label: 'the first node of the graph is read by its position' }] },
  { scenario: 'GRAPH: set_node_position', toolName: 'manage_asset', arguments: { action: 'set_node_position', assetPath: BASE_MATERIAL, nodeId: '${captured:multiplyNodeId}', x: 40, y: 60 }, expected: 'success' },
  { scenario: 'DELETE: remove_material_node', toolName: 'manage_asset', arguments: { action: 'remove_material_node', materialPath: BASE_MATERIAL, nodeId: '${captured:multiplyNodeId}' }, expected: 'success' },
  { scenario: 'ACTION: rebuild_material', toolName: 'manage_asset', arguments: { action: 'rebuild_material', assetPath: BASE_MATERIAL }, expected: 'success' },
  { scenario: 'AUDIT: audit_localization reads every game localization target', toolName: 'manage_asset', arguments: { action: 'audit_localization', cultures: ['fr', 'de'], maxExpansion: 1.4, maxChars: 0, maxRows: 20 }, expected: 'success', assertions: [{ path: 'structuredContent.result.findingCount', gte: 0, label: 'the findings are counted' }] },
  { scenario: 'ERROR: audit_localization for a target the project lacks', toolName: 'manage_asset', arguments: { action: 'audit_localization', target: 'NoSuchTarget' }, expected: 'error|TARGET_NOT_FOUND' },
  { scenario: 'ERROR: audit_localization refuses an expansion that is no expansion', toolName: 'manage_asset', arguments: { action: 'audit_localization', maxExpansion: 1 }, expected: 'error|INVALID_ARGUMENT' },
];

// === MATERIAL AUTHORING ACTIONS ===
{
  /**
   * manage_asset material authoring action integration tests
   * Exercises real material, material function, and material instance mutations.
   */

  const TEST_FOLDER = '/Game/MCPTest/AuthoringAssets';
  const ts = Date.now();

  const MATERIAL_NAME = `Testmaterial_${ts}`;
  const MATERIAL_PATH = `${TEST_FOLDER}/${MATERIAL_NAME}`;
  const FUNCTION_NAME = `Testmaterial_function_${ts}`;
  const FUNCTION_PATH = `${TEST_FOLDER}/${FUNCTION_NAME}`;
  const INSTANCE_NAME = `Testmaterial_instance_${ts}`;
  const INSTANCE_PATH = `${TEST_FOLDER}/${INSTANCE_NAME}`;
  const LANDSCAPE_MATERIAL_NAME = `Testlandscape_material_${ts}`;
  const LANDSCAPE_MATERIAL_PATH = `${TEST_FOLDER}/${LANDSCAPE_MATERIAL_NAME}`;
  const LANDSCAPE_LAYER_PATH = `${LANDSCAPE_MATERIAL_PATH}/Grass`;
  const DECAL_MATERIAL_NAME = `Testdecal_material_${ts}`;
  const DECAL_MATERIAL_PATH = `${TEST_FOLDER}/${DECAL_MATERIAL_NAME}`;
  const POST_PROCESS_MATERIAL_NAME = `Testpost_process_material_${ts}`;
  const POST_PROCESS_MATERIAL_PATH = `${TEST_FOLDER}/${POST_PROCESS_MATERIAL_NAME}`;
  const TEXTURE_NAME = `Testmaterial_texture_${ts}`;
  const TEXTURE_PATH = `${TEST_FOLDER}/${TEXTURE_NAME}`;
  const CHAIN_PATH = `${TEST_FOLDER}/Testmaterial_chain_${ts}`;
  // A node or pin name holding a NUL is refused before any lookup reads it.
  const NUL_REFUSED = [{ path: 'structuredContent.errorCode', equals: 'INVALID_ARGUMENT', label: 'refused as a name holding a NUL' }];

  testCases.push(
    // === SETUP ===
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'Setup: create texture parameter asset', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', name: TEXTURE_NAME, path: TEST_FOLDER, width: 32, height: 32 }, expected: 'success|already exists' },

    // === CREATE ===
    { scenario: 'CREATE: create_material', toolName: 'manage_asset', arguments: { action: 'create_material', name: MATERIAL_NAME, path: TEST_FOLDER, materialDomain: 'Surface', blendMode: 'Opaque', shadingModel: 'DefaultLit' }, expected: 'success|already exists' },

    // === CONFIG ===
    { scenario: 'CONFIG: set_blend_mode', toolName: 'manage_asset', arguments: { action: 'set_blend_mode', assetPath: MATERIAL_PATH, blendMode: 'Masked' }, expected: 'success' },
    { scenario: 'CONFIG: set_shading_model', toolName: 'manage_asset', arguments: { action: 'set_shading_model', assetPath: MATERIAL_PATH, shadingModel: 'DefaultLit' }, expected: 'success' },
    { scenario: 'CONFIG: set_material_domain', toolName: 'manage_asset', arguments: { action: 'set_material_domain', assetPath: MATERIAL_PATH, materialDomain: 'Surface' }, expected: 'success' },
    { scenario: 'CONFIG: set_translucency_lighting_mode lights translucency per pixel', toolName: 'manage_asset', arguments: { action: 'set_translucency_lighting_mode', assetPath: MATERIAL_PATH, translucencyLightingMode: 'SurfacePerPixelLighting' }, expected: 'success', assertions: [{ path: 'structuredContent.result.translucencyLightingMode', equals: 'SurfacePerPixelLighting', label: 'the mode written' }] },
    { scenario: 'ERROR: an unknown translucency lighting mode', toolName: 'manage_asset', arguments: { action: 'set_translucency_lighting_mode', assetPath: MATERIAL_PATH, translucencyLightingMode: 'Glowing' }, expected: 'error|INVALID_ENUM' },
    { scenario: 'CONFIG: set_two_sided', toolName: 'manage_asset', arguments: { action: 'set_two_sided', assetPath: MATERIAL_PATH, value: true, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.twoSided', equals: true, label: 'two-sided on' }] },
    { scenario: 'CONFIG: set_two_sided false turns it off', toolName: 'manage_asset', arguments: { action: 'set_two_sided', assetPath: MATERIAL_PATH, value: false, save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.twoSided', equals: false, label: 'value false is honoured' }] },

    // === ADD ===
    { scenario: 'ADD: add_texture_sample', toolName: 'manage_asset', arguments: { action: 'add_texture_sample', materialPath: MATERIAL_PATH, texturePath: TEXTURE_PATH, parameterName: 'AlbedoTex', x: -600, y: -300 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_material_node TextureObjectParameter with name and texturePath', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: MATERIAL_PATH, nodeType: 'TextureObjectParameter', name: 'DetailTex', texturePath: TEXTURE_PATH, x: -600, y: 0 }, expected: 'success' },
    { scenario: 'CREATE: create_parameter_collection with a scalar and a vector', toolName: 'manage_asset', arguments: { action: 'create_parameter_collection', name: `MPC_Test_${ts}`, path: TEST_FOLDER, scalars: [{ name: 'Wetness', default: 0.2 }], vectors: [{ name: 'Tint', default: [1, 0.5, 0.25] }], save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.created', equals: true, label: 'the collection is new' }, { path: 'structuredContent.result.vectors.0.default.3', equals: 1, label: 'an omitted alpha is 1' }] },
    { scenario: 'UPDATE: create_parameter_collection again adds the missing parameter and sets the default of the one it has', toolName: 'manage_asset', arguments: { action: 'create_parameter_collection', name: `MPC_Test_${ts}`, path: TEST_FOLDER, scalars: [{ name: 'Wetness', default: 0.8 }, { name: 'Wind', default: 0.3 }] }, expected: 'success', assertions: [{ path: 'structuredContent.result.created', equals: false, label: 'it updated the collection' }, { path: 'structuredContent.result.added', length: 1, label: 'one parameter was added' }, { path: 'structuredContent.result.added.0', equals: 'Wind', label: 'and it is Wind' }] },
    { scenario: 'ERROR: create_parameter_collection refuses a vector named like a scalar it holds', toolName: 'manage_asset', arguments: { action: 'create_parameter_collection', name: `MPC_Test_${ts}`, path: TEST_FOLDER, vectors: [{ name: 'Wetness' }] }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ADD: add_material_node CollectionParameter reads a parameter of the collection', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: MATERIAL_PATH, nodeType: 'CollectionParameter', collectionPath: `${TEST_FOLDER}/MPC_Test_${ts}`, name: 'Wetness', x: -600, y: 200 }, expected: 'success' },
    { scenario: 'ERROR: add_material_node CollectionParameter naming a parameter the collection lacks adds nothing', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: MATERIAL_PATH, nodeType: 'CollectionParameter', collectionPath: `${TEST_FOLDER}/MPC_Test_${ts}`, name: 'NoSuchParameter' }, expected: 'error|PARAMETER_NOT_FOUND' },
    { scenario: 'ERROR: add_texture_sample texturePath that does not load', toolName: 'manage_asset', arguments: { action: 'add_texture_sample', materialPath: MATERIAL_PATH, texturePath: '/Game/McpTest/NoSuchTexture', parameterName: 'MissingTex' }, expected: 'error|not found' },
    { scenario: 'ADD: add_texture_coordinate', toolName: 'manage_asset', arguments: { action: 'add_texture_coordinate', materialPath: MATERIAL_PATH, coordinateIndex: 0, uTiling: 1, vTiling: 1, x: -800, y: -300 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_scalar_parameter', toolName: 'manage_asset', arguments: { action: 'add_scalar_parameter', materialPath: MATERIAL_PATH, parameterName: 'RoughnessParam', defaultValue: 0.5, group: 'MCP', x: -400, y: 120 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_vector_parameter', toolName: 'manage_asset', arguments: { action: 'add_vector_parameter', materialPath: MATERIAL_PATH, parameterName: 'TintParam', defaultValue: { r: 0.1, g: 0.4, b: 0.8, a: 1 }, group: 'MCP', x: -400, y: 260 }, expected: 'success|already exists' },
    // A color default was read loosely: [1, 0.5] made the node white or black and a fifth number was dropped, each added.
    { scenario: 'ADD: add_material_node Constant3Vector takes three numbers', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: MATERIAL_PATH, nodeType: 'Constant3Vector', defaultValue: [1, 0.5, 0.25], x: -1000, y: 0 }, expected: 'success' },
    { scenario: 'ERROR: add_material_node Constant3Vector refuses a defaultValue of two numbers', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: MATERIAL_PATH, nodeType: 'Constant3Vector', defaultValue: [1, 0.5], x: -1000, y: 150 }, expected: 'error|INVALID_ARGUMENT' },
    // A ScalarParameter made by add_material_node kept the class default behind a success; add_scalar_parameter takes one.
    { scenario: 'ERROR: add_material_node refuses a defaultValue on a node that does not take it', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: MATERIAL_PATH, nodeType: 'ScalarParameter', defaultValue: 0.5, x: -1000, y: 300 }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: add_vector_parameter refuses a defaultValue that is not numbers', toolName: 'manage_asset', arguments: { action: 'add_vector_parameter', materialPath: MATERIAL_PATH, parameterName: 'BadTintParam', defaultValue: ['a', 'b', 'c'], x: -1000, y: 300 }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ADD: add_static_switch_parameter', toolName: 'manage_asset', arguments: { action: 'add_static_switch_parameter', materialPath: MATERIAL_PATH, parameterName: 'UseDetailParam', defaultValue: true, group: 'MCP', x: -400, y: 400 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_math_node', toolName: 'manage_asset', arguments: { action: 'add_math_node', materialPath: MATERIAL_PATH, operation: 'Multiply', constA: 0.5, constB: 2, x: -100, y: 120 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_world_position', toolName: 'manage_asset', arguments: { action: 'add_world_position', materialPath: MATERIAL_PATH, x: -100, y: -450 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_vertex_normal', toolName: 'manage_asset', arguments: { action: 'add_vertex_normal', materialPath: MATERIAL_PATH, x: -100, y: -320 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_pixel_depth', toolName: 'manage_asset', arguments: { action: 'add_pixel_depth', materialPath: MATERIAL_PATH, x: -100, y: -190 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_fresnel', toolName: 'manage_asset', arguments: { action: 'add_fresnel', materialPath: MATERIAL_PATH, x: -100, y: -60 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_reflection_vector', toolName: 'manage_asset', arguments: { action: 'add_reflection_vector', materialPath: MATERIAL_PATH, x: -100, y: 70 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_panner', toolName: 'manage_asset', arguments: { action: 'add_panner', materialPath: MATERIAL_PATH, speedX: 0.25, speedY: 0.5, x: -100, y: 200 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_rotator', toolName: 'manage_asset', arguments: { action: 'add_rotator', materialPath: MATERIAL_PATH, speed: 0.2, x: -100, y: 330 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_noise', toolName: 'manage_asset', arguments: { action: 'add_noise', materialPath: MATERIAL_PATH, scale: 8, levels: 2, x: 150, y: -320 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_voronoi', toolName: 'manage_asset', arguments: { action: 'add_voronoi', materialPath: MATERIAL_PATH, scale: 8, x: 150, y: -190 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_if', toolName: 'manage_asset', arguments: { action: 'add_if', materialPath: MATERIAL_PATH, x: 150, y: -60 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_switch', toolName: 'manage_asset', arguments: { action: 'add_switch', materialPath: MATERIAL_PATH, x: 150, y: 70 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_custom_expression', toolName: 'manage_asset', arguments: { action: 'add_custom_expression', materialPath: MATERIAL_PATH, code: 'return 0.25;', outputType: 'Float1', description: 'MCP test custom expression', inputs: [{ name: 'InputA' }], additionalOutputs: [{ name: 'AuxOut', type: 'Float1' }], x: 150, y: 200 }, expected: 'success|already exists', captureResult: { key: 'customExpressionNodeId', fromField: 'result.nodeId' } },
    // An unknown output type made a Float1 pin behind a success; nothing is added for it.
    { scenario: 'ERROR: add_custom_expression refuses an output type it does not know', toolName: 'manage_asset', arguments: { action: 'add_custom_expression', materialPath: MATERIAL_PATH, code: 'return 0.25;', outputType: 'Vector3', x: 150, y: 400 }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'INFO: find_node by type and name', toolName: 'manage_asset', arguments: { action: 'find_node', assetPath: MATERIAL_PATH, nodeType: 'ScalarParameter', nodeName: 'RoughnessParam' }, expected: 'success', assertions: [{ path: 'structuredContent.result.matchCount', equals: 1, label: 'type and name both filter' }] },
    { scenario: 'INFO: find_node by nodeName via materialPath', toolName: 'manage_asset', arguments: { action: 'find_node', materialPath: MATERIAL_PATH, nodeName: 'RoughnessParam' }, expected: 'success', assertions: [{ path: 'structuredContent.result.matchCount', gte: 1, label: 'found by name' }] },
    { scenario: 'INFO: get_node_properties', toolName: 'manage_asset', arguments: { action: 'get_node_properties', materialPath: MATERIAL_PATH, nodeId: 'RoughnessParam' }, expected: 'success' },
    { scenario: 'INFO: get_node_properties by assetPath, which the node reads take as well', toolName: 'manage_asset', arguments: { action: 'get_node_properties', assetPath: MATERIAL_PATH, nodeId: 'RoughnessParam' }, expected: 'success', assertions: [{ path: 'structuredContent.result.type', includes: 'ScalarParameter', label: 'the material was read through the other spelling of its path' }] },
    { scenario: 'ACTION: update_custom_expression', toolName: 'manage_asset', arguments: { action: 'update_custom_expression', materialPath: MATERIAL_PATH, nodeId: '${captured:customExpressionNodeId}', code: 'return InputA + 0.5;', description: 'MCP updated custom expression', outputType: 'Float1', inputs: [{ name: 'InputA' }], additionalOutputs: [{ name: 'AuxOut2', type: 'Float1' }] }, expected: 'success', assertions: [{ path: 'structuredContent.result.saved', equals: true, label: 'a call of its own saves the material' }, { path: 'structuredContent.result.compiled', equals: true, label: 'the reply says the material still compiles' }] },
    { scenario: 'INFO: get_node_properties custom expression', toolName: 'manage_asset', arguments: { action: 'get_node_properties', materialPath: MATERIAL_PATH, nodeId: '${captured:customExpressionNodeId}' }, expected: 'success' },

    // === CONNECT ===
    { scenario: 'CONNECT: connect_nodes', toolName: 'manage_asset', arguments: { action: 'connect_nodes', assetPath: MATERIAL_PATH, sourceNodeId: 'RoughnessParam', targetNodeId: 'Main', inputName: 'Roughness' }, expected: 'success' },
    // A NUL in a channel-mask pin counted as a fifth channel (Strchr finds the channel set's terminator) and was written past the mask.
    { scenario: 'ERROR: connect_nodes refuses a channel-mask pin holding a NUL', toolName: 'manage_asset', arguments: { action: 'connect_nodes', assetPath: MATERIAL_PATH, sourceNodeId: 'RoughnessParam', sourcePin: 'G\u0000', targetNodeId: 'Main', inputName: 'Metallic' }, expected: 'error|INVALID_ARGUMENT', assertions: NUL_REFUSED },
    // The lookups read a name only up to a NUL: a NUL in front read as output 0, "1" and a NUL as output 1, "Metallic" and a NUL as Metallic.
    { scenario: 'ERROR: connect_nodes refuses a source pin that starts with a NUL', toolName: 'manage_asset', arguments: { action: 'connect_nodes', assetPath: MATERIAL_PATH, sourceNodeId: 'RoughnessParam', sourcePin: '\u0000G', targetNodeId: 'Main', inputName: 'Metallic' }, expected: 'error|INVALID_ARGUMENT', assertions: NUL_REFUSED },
    { scenario: 'ERROR: connect_nodes refuses an output index followed by a NUL', toolName: 'manage_asset', arguments: { action: 'connect_nodes', assetPath: MATERIAL_PATH, sourceNodeId: 'TintParam', sourcePin: '1\u0000', targetNodeId: 'Main', inputName: 'Metallic' }, expected: 'error|INVALID_ARGUMENT', assertions: NUL_REFUSED },
    { scenario: 'ERROR: connect_nodes refuses a target pin holding a NUL', toolName: 'manage_asset', arguments: { action: 'connect_nodes', assetPath: MATERIAL_PATH, sourceNodeId: 'RoughnessParam', targetNodeId: 'Main', inputName: 'Metallic\u0000X' }, expected: 'error|INVALID_ARGUMENT', assertions: NUL_REFUSED },
    { scenario: 'READ: Metallic stays unwired after the refused pins', toolName: 'manage_asset', arguments: { action: 'get_material_info', assetPath: MATERIAL_PATH, filter: 'connections' }, expected: 'success', assertions: [{ path: 'structuredContent.result.connections', notIncludesObject: { targetNodeId: 'Main', targetInput: 'Metallic' }, label: 'nothing was wired into Metallic' }, { path: 'structuredContent.result.connections', includesObject: { targetNodeId: 'Main', targetInput: 'Roughness' }, label: 'the Roughness wire before it is still there' }] },
    { scenario: 'BATCH: build_material_graph gradient', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: MATERIAL_PATH, operations: [{ edit: 'add_texture_coordinate', id: 'uv' }, { edit: 'add_material_node', id: 'lerp', nodeType: 'Lerp' }, { edit: 'connect_nodes', from: '$uv.G', to: '$lerp.Alpha' }, { edit: 'connect_nodes', from: '$lerp', to: 'Main.EmissiveColor' }] }, expected: 'success' },
    { scenario: 'BATCH: build_material_graph parameter step named with name', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: MATERIAL_PATH, operations: [{ edit: 'add_scalar_parameter', id: 'gloss', name: 'GlossByName', defaultValue: 0.3 }] }, expected: 'success' },
    // A step's code was held to the 1023 characters of a name, while the single add_custom_expression took 1 MB.
    { scenario: 'BATCH: build_material_graph takes a Custom node step longer than 1023 characters', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: MATERIAL_PATH, dryRun: true, operations: [{ edit: 'add_custom_expression', id: 'longHlsl', code: `// ${'x'.repeat(1100)}\nreturn 1;` }] }, expected: 'success' },
    { scenario: 'BATCH: build_material_graph refuses a delete step', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: MATERIAL_PATH, operations: [{ edit: 'delete_node', nodeId: 'RoughnessParam' }] }, expected: 'error|INVALID_OPERATION' },
    { scenario: 'BATCH: build_material_graph dryRun checks every step and runs none', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: MATERIAL_PATH, dryRun: true, operations: [{ edit: 'add_texture_coordinate', id: 'dryUv' }, { edit: 'add_material_node', id: 'dryLerp', nodeType: 'Lerp' }, { edit: 'connect_nodes', from: '$dryUv.G', to: '$dryLerp.Alpha' }] }, expected: 'success', assertions: [{ path: 'structuredContent.result.dryRun', equals: true, label: 'nothing ran' }, { path: 'structuredContent.result.wouldCreate', equals: 2, label: 'the two nodes it would make' }] },
    { scenario: 'ERROR: build_material_graph refuses a misspelled $id before any step runs', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: MATERIAL_PATH, operations: [{ edit: 'add_texture_coordinate', id: 'oneUv' }, { edit: 'connect_nodes', from: '$oneUvv.G', to: 'Main.EmissiveColor' }] }, expected: 'error|Nothing was applied', assertions: [{ path: 'structuredContent.errorCode', equals: 'INVALID_OPERATION', label: 'the id no earlier step defines, found before the first step added its node' }] },
    // A saved material, so the engine names it in its compile failures by the file on disk, not by the object path.
    { scenario: 'Setup: create and save the material whose batch compiles its half-built graph', toolName: 'manage_asset', arguments: { action: 'create_material', name: `Testmaterial_batch_lines_${ts}`, path: TEST_FOLDER, save: true }, expected: 'success|already exists' },
    { scenario: 'BATCH: build_material_graph forgets the failed compiles of its half-built graph once the final compile is clean', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: `${TEST_FOLDER}/Testmaterial_batch_lines_${ts}`, operations: [{ edit: 'add_custom_expression', id: 'mix', code: 'return A + B;', outputType: 'Float1', inputs: [{ name: 'A' }, { name: 'B' }] }, { edit: 'add_material_node', id: 'k1', nodeType: 'Constant', defaultValue: 0.25 }, { edit: 'add_material_node', id: 'k2', nodeType: 'Constant', defaultValue: 0.5 }, { edit: 'connect_nodes', from: '$k1', to: '$mix.A' }, { edit: 'connect_nodes', from: '$k2', to: '$mix.B' }, { edit: 'connect_nodes', from: '$mix', to: 'Main.Roughness' }] }, expected: 'success', assertions: [{ path: 'structuredContent.result.compiled', equals: true, label: 'the finished graph compiles' }, { path: 'structuredContent.result.engineWarningCount', equals: undefined, label: 'so the missing-input lines of the steps before the last wire are not on the receipt' }, { path: 'structuredContent.result.engineErrorCount', equals: undefined, label: 'under any verbosity' }] },
    // The steps leave the recompile to the batch's one compile: a Custom node that gets its inputs from update_custom_expression
    // and its wires several steps later is never translated half-built, so no step logs a missing input.
    { scenario: 'BATCH: build_material_graph with inputs added by update_custom_expression and wired steps later has no stale compile line', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: `${TEST_FOLDER}/Testmaterial_batch_lines_${ts}`, operations: [{ edit: 'add_custom_expression', id: 'blend', code: 'return A + B + C;', outputType: 'Float1', inputs: [{ name: 'A' }] }, { edit: 'update_custom_expression', nodeId: '$blend', inputs: [{ name: 'A' }, { name: 'B' }, { name: 'C' }] }, { edit: 'add_material_node', id: 'c1', nodeType: 'Constant', defaultValue: 0.1 }, { edit: 'add_material_node', id: 'c2', nodeType: 'Constant', defaultValue: 0.2 }, { edit: 'add_material_node', id: 'c3', nodeType: 'Constant', defaultValue: 0.3 }, { edit: 'connect_nodes', from: '$c1', to: '$blend.A' }, { edit: 'connect_nodes', from: '$c2', to: '$blend.B' }, { edit: 'connect_nodes', from: '$c3', to: '$blend.C' }, { edit: 'connect_nodes', from: '$blend', to: 'Main.Metallic' }] }, expected: 'success', assertions: [{ path: 'structuredContent.result.compiled', equals: true, label: 'the finished graph compiles' }, { path: 'structuredContent.result.engineWarningCount', equals: undefined, label: 'and no step left a missing-input line behind' }, { path: 'structuredContent.result.engineErrorCount', equals: undefined, label: 'under any verbosity' }] },
    { scenario: 'INFO: get_node_connections downstream', toolName: 'manage_asset', arguments: { action: 'get_node_connections', materialPath: MATERIAL_PATH, nodeId: 'RoughnessParam', direction: 'outputs', depth: -1, downstream: true }, expected: 'success' },
    { scenario: 'INFO: get_node_connections upstream', toolName: 'manage_asset', arguments: { action: 'get_node_connections', materialPath: MATERIAL_PATH, nodeId: 'RoughnessParam', direction: 'inputs', upstream: true }, expected: 'success' },
    { scenario: 'INFO: get_node_chain to material pin', toolName: 'manage_asset', arguments: { action: 'get_node_chain', materialPath: MATERIAL_PATH, startNodeId: 'RoughnessParam', endPin: 'Roughness' }, expected: 'success' },
    { scenario: 'ERROR: get_node_chain refuses an end pin holding a NUL', toolName: 'manage_asset', arguments: { action: 'get_node_chain', materialPath: MATERIAL_PATH, startNodeId: 'RoughnessParam', endPin: 'Roughness\u0000X' }, expected: 'error|INVALID_ARGUMENT', assertions: NUL_REFUSED },
    { scenario: 'INFO: get_connected_subgraph from node', toolName: 'manage_asset', arguments: { action: 'get_connected_subgraph', materialPath: MATERIAL_PATH, nodeId: 'RoughnessParam' }, expected: 'success' },
    { scenario: 'ERROR: disconnect_nodes refuses a pin name holding a NUL', toolName: 'manage_asset', arguments: { action: 'disconnect_nodes', materialPath: MATERIAL_PATH, nodeId: 'Main', pinName: 'Roughness\u0000X' }, expected: 'error|INVALID_ARGUMENT', assertions: NUL_REFUSED },
    { scenario: 'READ: Roughness is still wired after the refused disconnect', toolName: 'manage_asset', arguments: { action: 'get_material_info', assetPath: MATERIAL_PATH, filter: 'connections' }, expected: 'success', assertions: [{ path: 'structuredContent.result.connections', includesObject: { targetNodeId: 'Main', targetInput: 'Roughness' }, label: 'the Roughness wire was not unplugged' }] },
    { scenario: 'ACTION: disconnect_nodes', toolName: 'manage_asset', arguments: { action: 'disconnect_nodes', materialPath: MATERIAL_PATH, nodeId: 'Main', pinName: 'Roughness' }, expected: 'success' },
    { scenario: 'INFO: get_connected_subgraph orphans only', toolName: 'manage_asset', arguments: { action: 'get_connected_subgraph', materialPath: MATERIAL_PATH, orphansOnly: true }, expected: 'success' },
    // A node that reads a live node but feeds nothing is dead: the walk to the outputs follows only what each node reads.
    { scenario: 'Setup: create the material with a dead branch', toolName: 'manage_asset', arguments: { action: 'create_material', name: `Testmaterial_deadbranch_${ts}`, path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'Setup: wire a parameter to Roughness and into a Multiply nothing reads', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: `${TEST_FOLDER}/Testmaterial_deadbranch_${ts}`, operations: [{ edit: 'add_scalar_parameter', id: 'live', name: 'LiveParam', defaultValue: 0.5 }, { edit: 'add_math_node', id: 'dead', operation: 'Multiply' }, { edit: 'connect_nodes', from: '$live', to: 'Main.Roughness' }, { edit: 'connect_nodes', from: '$live', to: '$dead.A' }] }, expected: 'success' },
    { scenario: 'INFO: get_connected_subgraph orphans lists a branch that reaches no output', toolName: 'manage_asset', arguments: { action: 'get_connected_subgraph', materialPath: `${TEST_FOLDER}/Testmaterial_deadbranch_${ts}`, orphansOnly: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.details.orphans', length: 1, label: 'only the Multiply is dead' }, { path: 'structuredContent.result.details.orphans.0.type', equals: 'MaterialExpressionMultiply', label: 'the dead node is the Multiply' }] },
    // The exact extractor proves optimality in integer costs: the reply says how far the rounding can leave it.
    { scenario: 'ACTION: simplify_material_graph reports how near optimal its extraction is', toolName: 'manage_asset', arguments: { action: 'simplify_material_graph', assetPath: `${TEST_FOLDER}/Testmaterial_deadbranch_${ts}` }, expected: 'success', assertions: [{ path: 'structuredContent.result.extraction.optimalWithin', gte: 0, label: 'the rounding slack beside provenOptimal' }, { path: 'structuredContent.result.extraction.modelCostAsCompiled', gte: 0, label: 'the baseline the record names' }, { path: 'structuredContent.result.applied', equals: false, label: 'a dry run' }] },

    // === MATERIAL FUNCTIONS ===
    { scenario: 'CREATE: create_material_function', toolName: 'manage_asset', arguments: { action: 'create_material_function', name: FUNCTION_NAME, path: TEST_FOLDER, description: 'MCP material function test', exposeToLibrary: true }, expected: 'success|already exists' },
    { scenario: 'ADD: add_function_input', toolName: 'manage_asset', arguments: { action: 'add_function_input', assetPath: FUNCTION_PATH, inputName: 'InputColor', inputType: 'Vector3', x: -250, y: 0 }, expected: 'success|already exists' },
    { scenario: 'ADD: add_function_output', toolName: 'manage_asset', arguments: { action: 'add_function_output', assetPath: FUNCTION_PATH, inputName: 'OutputColor', x: 250, y: 0 }, expected: 'success|already exists' },
    { scenario: 'INFO: get_material_function_info', toolName: 'manage_asset', arguments: { action: 'get_material_function_info', assetPath: FUNCTION_PATH }, expected: 'success' },
    { scenario: 'ACTION: use_material_function', toolName: 'manage_asset', arguments: { action: 'use_material_function', materialPath: MATERIAL_PATH, functionPath: FUNCTION_PATH, x: 350, y: 250 }, expected: 'success' },
    // A Material Function has no shader of its own to compile: applying a rewrite to one with measure on went in unmeasured.
    { scenario: 'ERROR: simplify_material_graph refuses a measured apply on a Material Function', toolName: 'manage_asset', arguments: { action: 'simplify_material_graph', assetPath: FUNCTION_PATH, apply: true }, expected: 'error|cannot be measured', assertions: [{ path: 'structuredContent.errorCode', equals: 'INVALID_ARGUMENT', label: 'measure false is the way to apply one' }] },

    // === MATERIAL INSTANCES ===
    { scenario: 'CREATE: create_material_instance', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: INSTANCE_NAME, savePath: TEST_FOLDER, parentMaterial: MATERIAL_PATH }, expected: 'success|already exists' },
    // An instance takes blend mode, shading model and two-sided as overrides of its parent; the domain stays the parent's.
    { scenario: 'CONFIG: set_blend_mode overrides it on an instance', toolName: 'manage_asset', arguments: { action: 'set_blend_mode', assetPath: INSTANCE_PATH, blendMode: 'Translucent', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.instanceOverride', equals: true, label: 'written as an override' }] },
    { scenario: 'CONFIG: set_two_sided overrides it on an instance', toolName: 'manage_asset', arguments: { action: 'set_two_sided', assetPath: INSTANCE_PATH, value: true, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.twoSided', equals: true, label: 'instance reads two-sided' }] },
    { scenario: 'ERROR: set_material_domain refuses an instance', toolName: 'manage_asset', arguments: { action: 'set_material_domain', assetPath: INSTANCE_PATH, materialDomain: 'UI' }, expected: 'error|MATERIAL_INSTANCE' },
    { scenario: 'ERROR: set_blend_mode refuses engine content', toolName: 'manage_asset', arguments: { action: 'set_blend_mode', assetPath: '/Engine/BasicShapes/BasicShapeMaterial', blendMode: 'Masked' }, expected: 'error|ENGINE_CONTENT' },
    // A graph edit changed the engine material in memory for the rest of the session and answered saved false.
    { scenario: 'ERROR: add_material_node refuses engine content', toolName: 'manage_asset', arguments: { action: 'add_material_node', materialPath: '/Engine/BasicShapes/BasicShapeMaterial', nodeType: 'Constant' }, expected: 'error|ENGINE_CONTENT' },
    { scenario: 'CONFIG: set_static_switch_parameter_value', toolName: 'manage_asset', arguments: { action: 'set_static_switch_parameter_value', assetPath: INSTANCE_PATH, parameterName: 'UseDetailParam', value: false, save: false }, expected: 'success' },
    // A parameter value is one undo step, as the instance editor's edit is: it left none, so undo took back the call before it.
    { scenario: 'CONFIG: set_scalar_parameter_value', toolName: 'manage_asset', arguments: { action: 'set_scalar_parameter_value', assetPath: INSTANCE_PATH, parameterName: 'RoughnessParam', value: 0.35, save: false }, expected: 'success', assertions: [
      { path: 'structuredContent.result.undo.undoable', equals: true, label: 'undoable' }, { path: 'structuredContent.result.undo.transactionScope', equals: 'Material: set_scalar_parameter_value', label: 'named by its action' }] },
    { scenario: 'UPDATE: undo takes the parameter value back', toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success', assertions: [{ path: 'structuredContent.result.transaction', equals: 'Material: set_scalar_parameter_value', label: 'the value was the step undone' }] },
    { scenario: 'UPDATE: redo sets the parameter value again', toolName: 'control_editor', arguments: { action: 'redo' }, expected: 'success', assertions: [{ path: 'structuredContent.result.transaction', equals: 'Material: set_scalar_parameter_value', label: 'the value was the step redone' }] },
    { scenario: 'CONFIG: set_vector_parameter_value', toolName: 'manage_asset', arguments: { action: 'set_vector_parameter_value', assetPath: INSTANCE_PATH, parameterName: 'TintParam', value: { r: 0.8, g: 0.2, b: 0.1, a: 1 } }, expected: 'success' },
    { scenario: 'CONFIG: set_texture_parameter_value', toolName: 'manage_asset', arguments: { action: 'set_texture_parameter_value', assetPath: INSTANCE_PATH, parameterName: 'AlbedoTex', texturePath: TEXTURE_PATH }, expected: 'success' },
    // A missing value used to write 0 (scalar) or white (vector) and report success.
    { scenario: 'ERROR: set_material_parameter refuses a scalar with no value', toolName: 'manage_asset', arguments: { action: 'set_material_parameter', assetPath: INSTANCE_PATH, parameterName: 'RoughnessParam', save: false }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: set_material_parameter refuses a vector with no value', toolName: 'manage_asset', arguments: { action: 'set_material_parameter', assetPath: INSTANCE_PATH, parameterName: 'TintParam', parameterType: 'vector', save: false }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: set_scalar_parameter_value refuses a name the parent does not publish', toolName: 'manage_asset', arguments: { action: 'set_scalar_parameter_value', assetPath: INSTANCE_PATH, parameterName: 'NoSuchParam', value: 1, save: false }, expected: 'error|PARAMETER_NOT_FOUND' },
    // parameterType (or parameters) selects the generic variant, which delegates by type; the reply names the instance it wrote, so the receipt lists it.
    { scenario: 'CONFIG: set_material_parameter names the instance it wrote', toolName: 'manage_asset', arguments: { action: 'set_material_parameter', assetPath: INSTANCE_PATH, parameterName: 'RoughnessParam', parameterType: 'scalar', value: 0.5 }, expected: 'success', assertions: [{ path: 'structuredContent.receipt.changes', length: 1, label: 'the receipt lists one asset as changed' }, { path: 'structuredContent.receipt.changes.0', equals: INSTANCE_PATH, label: 'the instance' }] },
    { scenario: 'CONFIG: set_material_parameter list names the instance it wrote', toolName: 'manage_asset', arguments: { action: 'set_material_parameter', assetPath: INSTANCE_PATH, parameters: [{ parameterName: 'RoughnessParam', parameterType: 'scalar', value: 0.4 }, { parameterName: 'TintParam', parameterType: 'vector', value: { r: 0.2, g: 0.6, b: 0.9, a: 1 } }], save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.applied', equals: 2, label: 'both values were written' }, { path: 'structuredContent.receipt.changes', length: 1, label: 'the receipt lists one asset as changed' }, { path: 'structuredContent.receipt.changes.0', equals: INSTANCE_PATH, label: 'the instance, as the single form does' }] },
    { scenario: 'CREATE: create_material_instance already tinted', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: `${INSTANCE_NAME}_Tinted`, savePath: TEST_FOLDER, parentMaterial: MATERIAL_PATH, parameters: [{ parameterName: 'RoughnessParam', parameterType: 'scalar', value: 0.6 }, { parameterName: 'TintParam', parameterType: 'vector', value: { r: 0.1, g: 0.8, b: 0.3, a: 1 } }] }, expected: 'success|already exists' },
    // A palette under one consent: the call's parentMaterial and savePath are every entry's defaults.
    { scenario: 'CREATE: create_material_instance palette', toolName: 'manage_asset', arguments: { action: 'create_material_instance', parentMaterial: MATERIAL_PATH, savePath: TEST_FOLDER, instances: [{ name: `${INSTANCE_NAME}_PaletteA` }, { name: `${INSTANCE_NAME}_PaletteB`, parameters: [{ parameterName: 'RoughnessParam', parameterType: 'scalar', value: 0.2 }] }] }, expected: 'success|already exists', assertions: [{ path: 'structuredContent.data.created', equals: 2, label: 'both palette instances created' }, { path: 'structuredContent.receipt.changes', length: 2, label: 'the receipt lists both instances' }] },
    // Retuning that palette is one consent too.
    { scenario: 'CONFIG: set_material_parameter assets retunes two instances in one call', toolName: 'manage_asset', arguments: { action: 'set_material_parameter', assets: [{ assetPath: `${TEST_FOLDER}/${INSTANCE_NAME}_PaletteA`, parameterName: 'RoughnessParam', parameterType: 'scalar', value: 0.7 }, { assetPath: `${TEST_FOLDER}/${INSTANCE_NAME}_PaletteB`, parameters: [{ parameterName: 'TintParam', parameterType: 'vector', value: { r: 0.9, g: 0.2, b: 0.1, a: 1 } }] }] }, expected: 'success', assertions: [{ path: 'structuredContent.receipt.changes', length: 2, label: 'the receipt lists both instances' }] },

    // === SPECIALIZED MATERIALS ===
    { scenario: 'CREATE: create_landscape_material', toolName: 'manage_asset', arguments: { action: 'create_landscape_material', name: LANDSCAPE_MATERIAL_NAME, path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_decal_material', toolName: 'manage_asset', arguments: { action: 'create_decal_material', name: DECAL_MATERIAL_NAME, path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'OPTIONAL: create_decal_material with settings over the preset', toolName: 'manage_asset', arguments: { action: 'create_decal_material', name: `${DECAL_MATERIAL_NAME}_Masked_${ts}`, path: TEST_FOLDER, blendMode: 'Masked', shadingModel: 'DefaultLit', twoSided: true, save: false }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_post_process_material', toolName: 'manage_asset', arguments: { action: 'create_post_process_material', name: POST_PROCESS_MATERIAL_NAME, path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'ADD: add_landscape_layer', toolName: 'manage_asset', arguments: { action: 'add_landscape_layer', materialPath: LANDSCAPE_MATERIAL_PATH, layerName: 'Grass', hardness: 0.5, noWeightBlend: false, save: true }, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.layerInfoPath', includes: `${TEST_FOLDER}/Grass`, label: 'layer info lands beside the material' }] },
    { scenario: 'ADD: add_landscape_layer into a chosen folder', toolName: 'manage_asset', arguments: { action: 'add_landscape_layer', materialPath: LANDSCAPE_MATERIAL_PATH, layerName: `Rock_${ts}`, path: `${TEST_FOLDER}/Layers`, physicalMaterialPath: `${TEST_FOLDER}/PM_DoesNotExist`, save: false }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', equals: 'ASSET_NOT_FOUND', label: 'a missing physical material is refused, not ignored' }] },
    { scenario: 'CONFIG: configure_layer_blend', toolName: 'manage_asset', arguments: { action: 'configure_layer_blend', materialPath: LANDSCAPE_MATERIAL_PATH, x: 200, y: 0, save: true, layers: [{ name: 'Grass', blendType: 'LB_WeightBlend' }, { name: 'Rock', blendType: 'LB_HeightBlend' }] }, expected: 'success' },
    { scenario: 'ACTION: compile_material', toolName: 'manage_asset', arguments: { action: 'compile_material', assetPath: MATERIAL_PATH, save: true }, expected: 'success' },
    { scenario: 'ACTION: compile_material by materialPath, as rebuild_material spells it', toolName: 'manage_asset', arguments: { action: 'compile_material', materialPath: MATERIAL_PATH, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetType', equals: 'Material', label: 'the material was compiled through the other spelling of its path' }] },
    { scenario: 'INFO: get_material_info', toolName: 'manage_asset', arguments: { action: 'get_material_info', assetPath: MATERIAL_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.parameters', includesObject: { name: 'RoughnessParam' }, label: 'the scalar parameter is listed' }, { path: 'structuredContent.result.parameters', includesObject: { name: 'AlbedoTex', type: 'MaterialExpressionTextureSampleParameter2D' }, label: 'and so is the texture parameter, which is no UMaterialExpressionParameter' }] },
    { scenario: 'INFO: find_node finds a texture parameter by its parameter name', toolName: 'manage_asset', arguments: { action: 'find_node', materialPath: MATERIAL_PATH, nodeName: 'AlbedoTex' }, expected: 'success', assertions: [{ path: 'structuredContent.result.matchCount', gte: 1, label: 'the texture parameter node is found' }] },
    { scenario: 'INFO: get_material_info by materialPath, which the other info reads spell it', toolName: 'manage_asset', arguments: { action: 'get_material_info', materialPath: MATERIAL_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetType', equals: 'Material', label: 'the material was read through the other spelling of its path' }] },
    { scenario: 'INFO: get_material_info connections of one node', toolName: 'manage_asset', arguments: { action: 'get_material_info', assetPath: MATERIAL_PATH, filter: 'connections', nodeId: 'RoughnessParam', nodeIds: ['RoughnessParam'] }, expected: 'success' },
    { scenario: 'DELETE: delete_node batch', toolName: 'manage_asset', arguments: { action: 'delete_node', materialPath: MATERIAL_PATH, nodeIds: ['${captured:customExpressionNodeId}'], save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.saved', equals: true, label: 'material saved after the delete' }] },

    // === CLEANUP ===
    { scenario: 'DELETE: delete keeps a material its instance still references', toolName: 'manage_asset', arguments: { action: 'delete', path: MATERIAL_PATH }, expected: 'error|ASSET_REFERENCED' },
    // A chain: C's parent is the instance B (a child instance), B's parent is the material.
    { scenario: 'Setup: a material for an instance chain', toolName: 'manage_asset', arguments: { action: 'create_material', name: `Testmaterial_chain_${ts}`, path: TEST_FOLDER }, expected: 'success' },
    { scenario: 'Setup: instance B of it', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: `Testmaterial_chain_${ts}_B`, savePath: TEST_FOLDER, parentMaterial: CHAIN_PATH }, expected: 'success' },
    { scenario: 'CREATE: create_material_instance with an instance as the parent', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: `Testmaterial_chain_${ts}_C`, savePath: TEST_FOLDER, parentMaterial: `${CHAIN_PATH}_B` }, expected: 'success' },
    // Deleting the material and B keeps B (C uses it) and so the material too: one pass deleted it, since its only
    // user was in the delete, and left B without a parent.
    { scenario: 'DELETE: delete keeps a material only a kept instance uses', toolName: 'manage_asset', arguments: { action: 'delete', paths: [CHAIN_PATH, `${CHAIN_PATH}_B`] }, expected: 'error|ASSET_REFERENCED', assertions: [
      { path: 'structuredContent.typedError.unrealDetail.referencedPaths', length: 2, label: 'B, which C uses, and the material only B uses' },
    ] },
    { scenario: 'Cleanup: delete the chain whole', toolName: 'manage_asset', arguments: { action: 'delete', paths: [CHAIN_PATH, `${CHAIN_PATH}_B`, `${CHAIN_PATH}_C`] }, expected: 'success' },
    { scenario: 'Cleanup: delete material instance', toolName: 'manage_asset', arguments: { action: 'delete', path: INSTANCE_PATH, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete authored material', toolName: 'manage_asset', arguments: { action: 'delete', path: MATERIAL_PATH, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete material function', toolName: 'manage_asset', arguments: { action: 'delete', path: FUNCTION_PATH, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete landscape layer', toolName: 'manage_asset', arguments: { action: 'delete', path: LANDSCAPE_LAYER_PATH, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete landscape material', toolName: 'manage_asset', arguments: { action: 'delete', path: LANDSCAPE_MATERIAL_PATH, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete decal material', toolName: 'manage_asset', arguments: { action: 'delete', path: DECAL_MATERIAL_PATH, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete post process material', toolName: 'manage_asset', arguments: { action: 'delete', path: POST_PROCESS_MATERIAL_PATH, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete texture asset', toolName: 'manage_asset', arguments: { action: 'delete', path: TEXTURE_PATH, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
  );
}

// === TEXTURE ACTIONS ===
{
  /**
   * manage_asset texture action integration tests
   * Covers all 21 actions with proper setup/teardown sequencing.
   */

  const TEST_FOLDER = '/Game/MCPTest/AuthoringAssets';
  const ts = Date.now();
  const NOISE_TEXTURE = `${TEST_FOLDER}/Testnoise_texture`;
  const GRADIENT_TEXTURE = `${TEST_FOLDER}/Testgradient_texture`;
  const PATTERN_TEXTURE = `${TEST_FOLDER}/Testpattern_texture`;

  testCases.push(
    // === SETUP ===
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },

    // === CREATE ===
    { scenario: 'CREATE: create_noise_texture', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', name: 'Testnoise_texture', path: TEST_FOLDER, width: 64, height: 64 }, expected: 'success|already exists' },
    { scenario: 'OPTIONAL: create_noise_texture ridged, seamless, by outputPath', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', outputPath: `${TEST_FOLDER}/Testnoise_ridged_${ts}`, width: 64, height: 64, noiseType: 'Ridged', octaves: 3, scale: 4, persistence: 0.6, lacunarity: 2.2, seamless: true }, expected: 'success' },
    { scenario: 'ERROR: create_noise_texture unknown noiseType', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', name: `Testnoise_bad_${ts}`, path: TEST_FOLDER, noiseType: 'Plasma' }, expected: 'error', assertions: [{ path: 'structuredContent.message', includes: 'noiseType', label: 'unknown noise type refused' }] },
    { scenario: 'OPTIONAL: create_gradient_texture radial with colours', toolName: 'manage_asset', arguments: { action: 'create_gradient_texture', name: `Testgradient_radial_${ts}`, path: TEST_FOLDER, width: 64, height: 64, gradientType: 'Radial', angle: 45, centerX: 0.4, centerY: 0.6, radius: 0.7, startColor: { r: 1, g: 0.5, b: 0, a: 1 }, endColor: [0, 0, 0.5, 1] }, expected: 'success' },
    // A color is {r, g, b, a} or exactly 3 or 4 numbers: [1, 0] drew the default and "0" read as 0, each answered success.
    { scenario: 'ERROR: create_gradient_texture refuses a startColor of two numbers', toolName: 'manage_asset', arguments: { action: 'create_gradient_texture', name: `Testgradient_bad_${ts}`, path: TEST_FOLDER, width: 64, height: 64, startColor: [1, 0] }, expected: 'error|INVALID_PARAMETER_TYPE' },
    { scenario: 'ERROR: create_pattern_texture refuses a primaryColor of five numbers', toolName: 'manage_asset', arguments: { action: 'create_pattern_texture', name: `Testpattern_bad_${ts}`, path: TEST_FOLDER, width: 64, height: 64, primaryColor: [1, 0, 0, 1, 1] }, expected: 'error|INVALID_PARAMETER_TYPE' },
    { scenario: 'ERROR: create_text_texture refuses a backgroundColor of numeric strings', toolName: 'manage_asset', arguments: { action: 'create_text_texture', text: 'X', name: `Testtext_badcolor_${ts}`, path: TEST_FOLDER, backgroundColor: ['0', '0', '0', '1'] }, expected: 'error|INVALID_PARAMETER_TYPE' },
    { scenario: 'OPTIONAL: create_pattern_texture brick', toolName: 'manage_asset', arguments: { action: 'create_pattern_texture', name: `Testpattern_brick_${ts}`, path: TEST_FOLDER, width: 64, height: 64, patternType: 'Brick', tilesX: 4, tilesY: 8, lineWidth: 0.05, brickRatio: 2.5, offset: 0.25, primaryColor: { r: 0.6, g: 0.2, b: 0.1, a: 1 }, secondaryColor: [0.8, 0.8, 0.8, 1] }, expected: 'success' },
    { scenario: 'OPTIONAL: create_noise_texture with noiseType and seed', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', name: `Testnoise_texture_Opt_${ts}`, path: TEST_FOLDER, width: 64, height: 64, noiseType: 'Perlin', seed: 1234 }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_gradient_texture', toolName: 'manage_asset', arguments: { action: 'create_gradient_texture', name: 'Testgradient_texture', path: TEST_FOLDER, width: 64, height: 64 }, expected: 'success|already exists' },
    { scenario: 'OPTIONAL: create_gradient_texture with gradientType', toolName: 'manage_asset', arguments: { action: 'create_gradient_texture', name: `Testgradient_texture_Opt_${ts}`, path: TEST_FOLDER, width: 64, height: 64, gradientType: 'Linear' }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_pattern_texture', toolName: 'manage_asset', arguments: { action: 'create_pattern_texture', name: 'Testpattern_texture', path: TEST_FOLDER, width: 64, height: 64 }, expected: 'success|already exists' },
    { scenario: 'OPTIONAL: create_pattern_texture with patternType', toolName: 'manage_asset', arguments: { action: 'create_pattern_texture', name: `Testpattern_texture_Opt_${ts}`, path: TEST_FOLDER, width: 64, height: 64, patternType: 'Checker' }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_text_texture', toolName: 'manage_asset', arguments: { action: 'create_text_texture', text: 'TEAM BLUE', name: `Testtext_${ts}`, path: TEST_FOLDER, width: 512, height: 64, typeface: 'Bold', letterSpacing: 100, color: { r: 1, g: 0.85, b: 0.2, a: 1 } }, expected: 'success', assertions: [{ path: 'structuredContent.result.typeface', equals: 'Bold', label: 'drew with the named face' }] },
    { scenario: 'OPTIONAL: create_text_texture two lines by outputPath', toolName: 'manage_asset', arguments: { action: 'create_text_texture', text: 'LEVEL 1\nTHE START', outputPath: `${TEST_FOLDER}/Testtext_lines_${ts}`, width: 256, height: 256, fontFamily: '/Engine/EngineFonts/Roboto', justification: 'left', padding: 16, backgroundColor: [0.05, 0.05, 0.1, 1] }, expected: 'success' },
    { scenario: 'ERROR: create_text_texture face the font lacks', toolName: 'manage_asset', arguments: { action: 'create_text_texture', text: 'X', name: `Testtext_bad_${ts}`, path: TEST_FOLDER, typeface: 'Gothic' }, expected: 'error', assertions: [{ path: 'structuredContent.message', includes: 'Regular', label: 'refusal lists the faces' }] },
    { scenario: 'CREATE: create_normal_from_height', toolName: 'manage_asset', arguments: { action: 'create_normal_from_height', sourceTexture: NOISE_TEXTURE, name: 'Testnormal_from_height', path: TEST_FOLDER, strength: 1.0 }, expected: 'success|already exists' },
    // create_ao_from_mesh: the material preview mesh is concave, so its bake has dark and light texels;
    // a cube is convex and cannot occlude itself, so its bake is flat white and says so.
    { scenario: 'CREATE: create_ao_from_mesh bakes occlusion of a concave mesh', toolName: 'manage_asset', arguments: { action: 'create_ao_from_mesh', meshPath: '/Engine/EngineMeshes/SM_MatPreviewMesh_01', name: `Testao_from_mesh_${ts}`, path: TEST_FOLDER, width: 128, height: 128, samples: 16, rayDistance: 0, uvChannel: 0 }, expected: 'success', timeoutMs: 60000, assertions: [{ path: 'structuredContent.result.convexMesh', equals: false, label: 'not a flat bake' }, { path: 'structuredContent.result.saved', equals: true, label: 'texture saved' }] },
    { scenario: 'CREATE: create_ao_from_mesh of a convex cube reports a flat bake', toolName: 'manage_asset', arguments: { action: 'create_ao_from_mesh', meshPath: '/Engine/BasicShapes/Cube', outputPath: `${TEST_FOLDER}/Testao_cube_${ts}`, width: 64, height: 64, samples: 8, rayDistance: 500 }, expected: 'success', timeoutMs: 60000, assertions: [{ path: 'structuredContent.result.convexMesh', equals: true, label: 'convex mesh detected' }] },
    { scenario: 'ERROR: create_ao_from_mesh negative rayDistance', toolName: 'manage_asset', arguments: { action: 'create_ao_from_mesh', meshPath: '/Engine/BasicShapes/Cube', name: `Testao_bad_${ts}`, path: TEST_FOLDER, rayDistance: -1 }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: create_ao_from_mesh refuses a bake of billions of rays', toolName: 'manage_asset', arguments: { action: 'create_ao_from_mesh', meshPath: '/Engine/BasicShapes/Cube', name: `Testao_huge_${ts}`, path: TEST_FOLDER, width: 2048, height: 2048, samples: 1024 }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: create_ao_from_mesh missing UV channel', toolName: 'manage_asset', arguments: { action: 'create_ao_from_mesh', meshPath: '/Engine/BasicShapes/Cube', name: `Testao_uv_${ts}`, path: TEST_FOLDER, uvChannel: 7 }, expected: 'error|NO_UV_CHANNEL' },
    // === ACTION ===
    { scenario: 'ACTION: resize_texture', toolName: 'manage_asset', arguments: { action: 'resize_texture', sourcePath: NOISE_TEXTURE, name: `Testresize_texture_${ts}`, path: TEST_FOLDER, newWidth: 32, newHeight: 32 }, expected: 'success' },
    { scenario: 'ACTION: resize_texture filterMethod Lanczos', toolName: 'manage_asset', arguments: { action: 'resize_texture', sourcePath: NOISE_TEXTURE, name: `Testresize_texture_lanczos_${ts}`, path: TEST_FOLDER, newWidth: 24, newHeight: 24, filterMethod: 'Lanczos' }, expected: 'success' },
    // === CONFIG ===
    { scenario: 'CONFIG: adjust_levels', toolName: 'manage_asset', arguments: { action: 'adjust_levels', assetPath: NOISE_TEXTURE, inBlack: 0.1, inWhite: 0.9, gamma: 1.0 }, expected: 'success' },
    { scenario: 'ERROR: adjust_levels refuses a white point under the black one', toolName: 'manage_asset', arguments: { action: 'adjust_levels', assetPath: NOISE_TEXTURE, inBlack: 0.9, inWhite: 0.1 }, expected: 'error|above inBlack' },
    { scenario: 'ERROR: invert refuses a channel it does not know', toolName: 'manage_asset', arguments: { action: 'invert', assetPath: NOISE_TEXTURE, channel: 'RG' }, expected: 'error|is not RGB' },
    { scenario: 'CONFIG: adjust_curves', toolName: 'manage_asset', arguments: { action: 'adjust_curves', assetPath: NOISE_TEXTURE, curvePoints: [{ x: 0, y: 0 }, { x: 1, y: 1 }] }, expected: 'success' },
    // === ACTION ===
    { scenario: 'ACTION: blur', toolName: 'manage_asset', arguments: { action: 'blur', assetPath: NOISE_TEXTURE, radius: 1.0 }, expected: 'success' },
    { scenario: 'ACTION: sharpen', toolName: 'manage_asset', arguments: { action: 'sharpen', assetPath: NOISE_TEXTURE, strength: 0.5 }, expected: 'success' },
    { scenario: 'ACTION: invert', toolName: 'manage_asset', arguments: { action: 'invert', assetPath: NOISE_TEXTURE }, expected: 'success' },
    { scenario: 'ACTION: desaturate', toolName: 'manage_asset', arguments: { action: 'desaturate', assetPath: NOISE_TEXTURE, amount: 0.5 }, expected: 'success' },
    { scenario: 'ACTION: channel_pack', toolName: 'manage_asset', arguments: { action: 'channel_pack', outputPath: `${TEST_FOLDER}/Testchannel_pack_${ts}`, redTexture: NOISE_TEXTURE, greenTexture: GRADIENT_TEXTURE, blueTexture: PATTERN_TEXTURE, alphaTexture: NOISE_TEXTURE }, expected: 'success' },
    { scenario: 'ACTION: channel_extract', toolName: 'manage_asset', arguments: { action: 'channel_extract', assetPath: NOISE_TEXTURE, channel: 'R', outputPath: `${TEST_FOLDER}/Testchannel_extract_${ts}` }, expected: 'success' },
    // channel_extract writes a single-channel G8 texture; the pixel operations read it as gray, and the edit operations rewrite it as BGRA8 (so they run last).
    { scenario: 'ACTION: resize_texture reads a channel_extract G8 result', toolName: 'manage_asset', arguments: { action: 'resize_texture', sourcePath: `${TEST_FOLDER}/Testchannel_extract_${ts}`, name: `Testresize_g8_${ts}`, path: TEST_FOLDER, newWidth: 16, newHeight: 16 }, expected: 'success' },
    { scenario: 'ACTION: channel_pack packs a channel_extract G8 result', toolName: 'manage_asset', arguments: { action: 'channel_pack', outputPath: `${TEST_FOLDER}/Testchannel_pack_g8_${ts}`, redTexture: `${TEST_FOLDER}/Testchannel_extract_${ts}`, alphaTexture: `${TEST_FOLDER}/Testchannel_extract_${ts}` }, expected: 'success' },
    { scenario: 'ACTION: adjust_levels edits a channel_extract G8 result', toolName: 'manage_asset', arguments: { action: 'adjust_levels', assetPath: `${TEST_FOLDER}/Testchannel_extract_${ts}`, inBlack: 0.1, inWhite: 0.9 }, expected: 'success' },
    { scenario: 'ACTION: combine_textures', toolName: 'manage_asset', arguments: { action: 'combine_textures', outputPath: `${TEST_FOLDER}/Testcombine_textures_${ts}`, baseTexture: NOISE_TEXTURE, blendTexture: GRADIENT_TEXTURE, blendType: 'Multiply', opacity: 0.5 }, expected: 'success' },
    // === CONFIG ===
    { scenario: 'CONFIG: set_compression_settings', toolName: 'manage_asset', arguments: { action: 'set_compression_settings', assetPath: NOISE_TEXTURE, compressionSettings: 'TC_Default' }, expected: 'success' },
    { scenario: 'CONFIG: set_texture_group', toolName: 'manage_asset', arguments: { action: 'set_texture_group', assetPath: NOISE_TEXTURE, textureGroup: 'TEXTUREGROUP_World' }, expected: 'success' },
    { scenario: 'CONFIG: set_lod_bias', toolName: 'manage_asset', arguments: { action: 'set_lod_bias', assetPath: NOISE_TEXTURE, lodBias: 1 }, expected: 'success' },
    { scenario: 'CONFIG: configure_virtual_texture', toolName: 'manage_asset', arguments: { action: 'configure_virtual_texture', assetPath: NOISE_TEXTURE, virtualTextureStreaming: false }, expected: 'success' },
    { scenario: 'CONFIG: set_streaming_priority', toolName: 'manage_asset', arguments: { action: 'set_streaming_priority', assetPath: NOISE_TEXTURE, neverStream: true }, expected: 'success' },
    { scenario: 'CONFIG: set_compression_settings takes the name without TC_', toolName: 'manage_asset', arguments: { action: 'set_compression_settings', assetPath: NOISE_TEXTURE, compressionSettings: 'Masks', save: false }, expected: 'success' },
    { scenario: 'ERROR: set_compression_settings refuses an unknown name', toolName: 'manage_asset', arguments: { action: 'set_compression_settings', assetPath: NOISE_TEXTURE, compressionSettings: 'TC_Bogus' }, expected: 'error|not a texture compression setting' },
    { scenario: 'ERROR: set_texture_group refuses an unknown group', toolName: 'manage_asset', arguments: { action: 'set_texture_group', assetPath: NOISE_TEXTURE, textureGroup: 'Building' }, expected: 'error|not a texture group' },
    { scenario: 'ERROR: configure_virtual_texture refuses a call without the flag', toolName: 'manage_asset', arguments: { action: 'configure_virtual_texture', assetPath: NOISE_TEXTURE }, expected: 'error' },
    { scenario: 'ERROR: set_streaming_priority refuses a call without neverStream', toolName: 'manage_asset', arguments: { action: 'set_streaming_priority', assetPath: NOISE_TEXTURE }, expected: 'error' },
    // === INFO ===
    { scenario: 'INFO: get_texture_info', toolName: 'manage_asset', arguments: { action: 'get_texture_info', assetPath: NOISE_TEXTURE }, expected: 'success' },

    // === STRUCT AUTHORING (issue #510) ===
    { scenario: 'STRUCT: create_struct', toolName: 'manage_asset', arguments: { action: 'create_struct', name: `S_MCP_Struct_${ts}`, path: TEST_FOLDER, save: true }, expected: 'success', captureResult: { key: 'structPath', fromField: 'receipt.changes.0' }, assertions: [{ path: 'structuredContent.result.structName', equals: `S_MCP_Struct_${ts}`, label: 'struct name reported' }] },
    { scenario: 'STRUCT: create_struct (inner)', toolName: 'manage_asset', arguments: { action: 'create_struct', name: `S_MCP_Inner_${ts}`, path: TEST_FOLDER, save: true }, expected: 'success', captureResult: { key: 'innerStructPath', fromField: 'receipt.changes.0' } },
    { scenario: 'STRUCT: add_struct_member (Int)', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:structPath}', memberName: 'Health', memberType: 'Int', save: false }, expected: 'success', captureResult: { key: 'memberGuid', fromField: 'result.varGuid' }, assertions: [{ path: 'structuredContent.result.memberName', equals: 'Health', label: 'added member name reported' }, { path: 'structuredContent.result.placeholderReplaced', equals: true, label: 'the placeholder create_struct left is replaced' }] },
    { scenario: 'STRUCT: add_struct_member (Vector)', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:structPath}', memberName: 'Location', memberType: 'Vector', save: false }, expected: 'success', captureResult: { key: 'secondMemberGuid', fromField: 'result.varGuid' }, assertions: [{ path: 'structuredContent.result.placeholderReplaced', equals: undefined, label: 'only the first member replaces it; a struct\'s own members never go' }] },
    { scenario: 'STRUCT: list_struct_members', toolName: 'manage_asset', arguments: { action: 'list_struct_members', structPath: '${captured:structPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.members', length: 2, label: 'two members listed' }] },
    { scenario: 'STRUCT: rename_struct_member', toolName: 'manage_asset', arguments: { action: 'rename_struct_member', structPath: '${captured:structPath}', varGuid: '${captured:memberGuid}', newMemberName: 'HitPoints', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.memberName', equals: 'HitPoints', label: 'renamed member reported' }] },
    { scenario: 'STRUCT: set_struct_member_type', toolName: 'manage_asset', arguments: { action: 'set_struct_member_type', structPath: '${captured:structPath}', varGuid: '${captured:memberGuid}', memberType: 'Float', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.type', equals: 'Float', label: 'member type changed to Float' }] },
    { scenario: 'STRUCT: set_struct_member_default', toolName: 'manage_asset', arguments: { action: 'set_struct_member_default', structPath: '${captured:structPath}', varGuid: '${captured:memberGuid}', defaultValue: '42', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.default', equals: '42.000000', label: 'member default value applied, as the Float member stores it' }] },
    { scenario: 'STRUCT: set_struct_member_metadata', toolName: 'manage_asset', arguments: { action: 'set_struct_member_metadata', structPath: '${captured:structPath}', varGuid: '${captured:memberGuid}', tooltip: 'Current health', metadata: { Category: 'Stats' }, save: false }, expected: 'success' },
    { scenario: 'STRUCT: reorder_struct_members (first)', toolName: 'manage_asset', arguments: { action: 'reorder_struct_members', structPath: '${captured:structPath}', varGuid: '${captured:secondMemberGuid}', position: 'first', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.position', equals: 'first', label: 'reorder position echoed' }] },
    { scenario: 'STRUCT: reorder_struct_members (after, by name)', toolName: 'manage_asset', arguments: { action: 'reorder_struct_members', structPath: '${captured:structPath}', memberName: 'HitPoints', relativeTo: 'Location', position: 'after', save: false }, expected: 'success' },
    { scenario: 'STRUCT: get_struct', toolName: 'manage_asset', arguments: { action: 'get_struct', structPath: '${captured:structPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.status', equals: 'UpToDate', label: 'read reports compiled status' }] },
    { scenario: 'STRUCT: read_struct (alias)', toolName: 'manage_asset', arguments: { action: 'read_struct', structPath: '${captured:structPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.status', equals: 'UpToDate', label: 'read alias reports compiled status' }] },
    { scenario: 'STRUCT: remove_struct_member', toolName: 'manage_asset', arguments: { action: 'remove_struct_member', structPath: '${captured:structPath}', varGuid: '${captured:secondMemberGuid}', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.removed', equals: true, label: 'member removed flag' }] },
    { scenario: 'STRUCT: compare_structs (self)', toolName: 'manage_asset', arguments: { action: 'compare_structs', structPath: '${captured:structPath}', otherStructPath: '${captured:structPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.diff', length: 0, label: 'identical structs compare equal' }] },
    { scenario: 'STRUCT: search_struct_usage', toolName: 'manage_asset', arguments: { action: 'search_struct_usage', structPath: '${captured:structPath}', searchScope: TEST_FOLDER }, expected: 'success', assertions: [{ path: 'structuredContent.result.usageCount', equals: 0, label: 'no referencers yet' }] },
    { scenario: 'STRUCT: recompile_struct', toolName: 'manage_asset', arguments: { action: 'recompile_struct', structPath: '${captured:structPath}', save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.errorCount', equals: 0, label: 'recompile reports zero errors' }] },
    { scenario: 'STRUCT: add nested-struct member (Struct:<path>)', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:structPath}', memberName: 'Inner', memberType: 'Struct:${captured:innerStructPath}', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.memberName', equals: 'Inner', label: 'nested struct member added' }] },
    { scenario: 'STRUCT ERROR: self-referencing struct member rejected', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:structPath}', memberName: 'Recursive', memberType: 'Struct:${captured:structPath}', save: false }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', equals: 'SELF_REFERENCE', label: 'self-reference rejected' }] },
    { scenario: 'STRUCT: add container members (Array/Set/Map) to inner', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:innerStructPath}', memberName: 'Tags', memberType: 'Array:String', save: false }, expected: 'success' },
    { scenario: 'STRUCT: add container member (Set)', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:innerStructPath}', memberName: 'Flags', memberType: 'Set:Int', save: false }, expected: 'success' },
    { scenario: 'STRUCT: add_struct_member keeps its tooltip and metadata', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:innerStructPath}', memberName: 'Armor', memberType: 'Float', defaultValue: '5', tooltip: 'Damage reduction', metadata: { Category: 'Stats' }, save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.memberName', equals: 'Armor', label: 'member added' }] },
    // The refresh that follows a member edit compiles the struct, and the engine's compile dirties its package: saved before the refresh, the struct was unsaved again a moment later.
    { scenario: 'STRUCT: a member added with save:true leaves the struct saved', toolName: 'control_editor', arguments: { action: 'restart_editor', validateOnly: true }, consent: { capability: 'control_editor.restart_editor', acknowledge: 'explicit' }, expected: 'success', assertions: [{ path: 'structuredContent.result.unsavedPackages', notIncludes: `${TEST_FOLDER}/S_MCP_Inner_${ts}`, label: 'the save is the last thing that touches the struct package' }] },
    { scenario: 'STRUCT: add_struct_member (members batch)', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:innerStructPath}', members: [{ name: 'Speed', type: 'Float' }, { name: 'Level', type: 'Int' }], save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.addedCount', equals: 2, label: 'both members added in one call' }] },
    { scenario: 'STRUCT: create_struct by structPath', toolName: 'manage_asset', arguments: { action: 'create_struct', structPath: `${TEST_FOLDER}/S_MCP_ByPath_${ts}`, members: [{ name: 'Score', type: 'Int' }], save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.structName', equals: `S_MCP_ByPath_${ts}`, label: 'name derived from structPath' }] },
    { scenario: 'STRUCT ERROR: create_struct onto a path a texture holds', toolName: 'manage_asset', arguments: { action: 'create_struct', structPath: NOISE_TEXTURE }, expected: 'error' },
    { scenario: 'ENUM ERROR: create_enum onto a path a struct holds', toolName: 'manage_asset', arguments: { action: 'create_enum', name: `S_MCP_ByPath_${ts}`, path: TEST_FOLDER }, expected: 'error' },
    { scenario: 'DATATABLE ERROR: create_data_table onto a path a struct holds', toolName: 'manage_asset', arguments: { action: 'create_data_table', name: `S_MCP_ByPath_${ts}`, path: TEST_FOLDER, rowStructPath: '${captured:structPath}' }, expected: 'error' },
    { scenario: 'STRUCT: add container member (Map)', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:innerStructPath}', memberName: 'Lookup', memberType: 'Map:String,Int', save: false }, expected: 'success' },
    { scenario: 'STRUCT ERROR: unresolved Enum type rejected', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:innerStructPath}', memberName: 'BadEnum', memberType: 'Enum:ENonExistent_MCP_Foo', save: false }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', equals: 'TYPE_RESOLUTION_FAILED', label: 'unresolved enum type rejected' }] },
    { scenario: 'STRUCT: list_structs', toolName: 'manage_asset', arguments: { action: 'list_structs', path: TEST_FOLDER }, expected: 'success', assertions: [{ path: 'structuredContent.result.count', gte: 1, label: 'at least one struct enumerated' }] },
    { scenario: 'STRUCT: export_struct', toolName: 'manage_asset', arguments: { action: 'export_struct', structPath: '${captured:structPath}' }, expected: 'success', captureResult: { key: 'exportedJson', fromField: 'result' }, assertions: [{ path: 'structuredContent.result.members', length: 2, label: 'exported members match' }] },
    { scenario: 'STRUCT: import_struct (round-trip create)', toolName: 'manage_asset', arguments: { action: 'import_struct', name: `S_MCP_Import_${ts}`, path: TEST_FOLDER, members: [{ name: 'HP', type: 'Int', default: '0', tooltip: 'Health' }, { name: 'Name', type: 'String' }], save: true }, expected: 'success', captureResult: { key: 'importedPath', fromField: 'receipt.changes.0' }, assertions: [{ path: 'structuredContent.result.imported', equals: 2, label: 'two members imported' }] },
    { scenario: 'STRUCT: import_struct (idempotent update)', toolName: 'manage_asset', arguments: { action: 'import_struct', structPath: '${captured:importedPath}', members: [{ name: 'HP', type: 'Float' }, { name: 'Stamina', type: 'Int' }], save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.imported', equals: 2, label: 'two members replaced' }] },
    { scenario: 'STRUCT ERROR: import_struct from a missing sourcePath', toolName: 'manage_asset', arguments: { action: 'import_struct', structPath: '${captured:importedPath}', sourcePath: `Saved/MCP/NoSuchStruct_${ts}.json` }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', equals: 'INVALID_SOURCE', label: 'unreadable source file reported' }] },
    { scenario: 'STRUCT: rename_struct by newStructPath', toolName: 'manage_asset', arguments: { action: 'rename_struct', structPath: '${captured:importedPath}', newStructPath: `${TEST_FOLDER}/S_MCP_Import_Ren_${ts}.S_MCP_Import_Ren_${ts}` }, expected: 'success', assertions: [{ path: 'structuredContent.result.renamed', equals: true, label: 'renamed to the full path' }] },
    { scenario: 'STRUCT: rename_struct', toolName: 'manage_asset', arguments: { action: 'rename_struct', structPath: '${captured:structPath}', newName: `S_MCP_Struct_Ren_${ts}`, destinationFolder: TEST_FOLDER }, expected: 'success', captureResult: { key: 'renamedStructPath', fromField: 'receipt.changes.0' }, assertions: [{ path: 'structuredContent.result.renamed', equals: true, label: 'struct renamed flag' }] },
    { scenario: 'STRUCT: duplicate_struct', toolName: 'manage_asset', arguments: { action: 'duplicate_struct', structPath: '${captured:renamedStructPath}', destinationName: `S_MCP_Struct_Dup_${ts}` }, expected: 'success', captureResult: { key: 'dupStructPath', fromField: 'result.duplicatedPath' }, assertions: [{ path: 'structuredContent.result.duplicated', equals: true, label: 'struct duplicated flag' }] },
    { scenario: 'STRUCT: duplicate_struct (destinationPath folder + destinationName)', toolName: 'manage_asset', arguments: { action: 'duplicate_struct', structPath: '${captured:renamedStructPath}', destinationPath: TEST_FOLDER, destinationName: `S_MCP_Struct_DupB_${ts}` }, expected: 'success', captureResult: { key: 'dupStructPathB', fromField: 'result.duplicatedPath' }, assertions: [{ path: 'structuredContent.result.duplicatedPath', equals: `${TEST_FOLDER}/S_MCP_Struct_DupB_${ts}.S_MCP_Struct_DupB_${ts}`, label: 'copy lands in the folder under the requested name' }] },
    { scenario: 'STRUCT: refresh_struct_dependencies', toolName: 'manage_asset', arguments: { action: 'refresh_struct_dependencies', structPath: '${captured:dupStructPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.refreshed', equals: true, label: 'dependencies refreshed flag' }] },
    { scenario: 'STRUCT ERROR: add member missing name', toolName: 'manage_asset', arguments: { action: 'add_struct_member', structPath: '${captured:structPath}', memberType: 'Int' }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', equals: 'MISSING_REQUIRED_ONEOF', label: 'missing member name reported' }] },
    { scenario: 'STRUCT: delete_struct (duplicated)', toolName: 'manage_asset', arguments: { action: 'delete_struct', structPath: '${captured:dupStructPath}', force: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.deleted', equals: true, label: 'duplicated struct deleted flag' }] },
    { scenario: 'STRUCT: delete_struct (duplicated into a folder)', toolName: 'manage_asset', arguments: { action: 'delete_struct', structPath: '${captured:dupStructPathB}', force: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.deleted', equals: true, label: 'folder-duplicated struct deleted flag' }] },
    { scenario: 'STRUCT: delete_struct (renamed)', toolName: 'manage_asset', arguments: { action: 'delete_struct', structPath: '${captured:renamedStructPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.deleted', equals: true, label: 'renamed struct deleted flag' }] },
    // The pre-rename path: renamed away above, and the renamed asset already
    // deleted, so nothing resolves here. The native handler answers success with
    // deleted:false ("Struct deleted (or did not exist)",
    // Structs/...AssetOpsDelete.cpp), so this covers that branch. It previously
    // asserted deleted:true, which could not hold at this point in the sequence.
    { scenario: 'STRUCT ERROR: delete_struct on an already-removed path is refused', toolName: 'manage_asset', arguments: { action: 'delete_struct', structPath: '${captured:structPath}' }, expected: 'error|NOT_FOUND' },

    // === CLEANUP ===
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
  );
}

// An editor started with -nullrhi draws no text into a texture (create_text_texture: NO_RENDERER) and exports no skinned
// FBX (RENDERING_UNAVAILABLE): those cases are skipped there, and run in an editor that renders.
const run = runToolTests('manage-asset', testCases, { absentOn: ['NO_RENDERER', 'RENDERING_UNAVAILABLE'] });
// The two glTF files are the suite's alone (named for this run): deleted once it has run, whatever the outcome.
if (writesFixtures) {
  run.finally(() => {
    for (const file of [CLASH_A, CLASH_B]) fs.rmSync(path.join(projectDir, 'Saved', `${file}.gltf`), { force: true });
  });
}

#!/usr/bin/env node
/**
 * A hero's outfits as a game ships them. The body is a static mesh drawn in a fresh material instance, skinned to a
 * skeleton; a second outfit is set into the skeletal mesh's slot, and a third is put on by the Character Blueprint at
 * run time (Set Material on Get Mesh). None of those instances had ever drawn on a skeletal mesh, and the editor sets
 * the skeletal mesh usage only while it draws one outside Play and never saves it: without it Play and a cooked game
 * draw the default material on the body. Each tool that gives the mesh a material sets the flag and saves it, a flag
 * the editor set in memory but never saved included, and validate_assets materialUsage finds a run-time one whose flag
 * was taken away again.
 *
 * Two usages a component's class does not tell. A slot a morph target moves needs the morph target usage as well: with
 * the morph playing the engine draws the default material there (a face, as a rule). And a static mesh with Nanite on
 * draws only materials that carry the Nanite usage, so an outfit a Blueprint sets on such a prop at run time needs it.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Outfit_${ts}`;
const R = 'structuredContent.result';
const MI = (name) => `${DIR}/${name}.${name}`;
const BP = `${DIR}/BP_Outfit`;
const SET_C = `(event EventBeginPlay
  (Rendering|Material|SetMaterial :self (Variables|Character|GetMesh) :ElementIndex 0 :Material "${MI('MI_Outfit_C')}"))`;
const PROP = `${DIR}/BP_Prop`;

const testCases = [
  { scenario: 'Setup: the outfit material', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_Outfit', path: DIR }, expected: 'success' },
  { scenario: 'Setup: seven outfits of it', toolName: 'manage_asset', arguments: { action: 'create_material_instance', parentMaterial: `${DIR}/M_Outfit`, savePath: DIR, instances: [{ name: 'MI_Outfit_A' }, { name: 'MI_Outfit_B' }, { name: 'MI_Outfit_C' }, { name: 'MI_Outfit_D' }, { name: 'MI_Outfit_E' }, { name: 'MI_Outfit_F' }, { name: 'MI_Outfit_G' }] }, expected: 'success' },
  { scenario: 'Setup: a body mesh', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: '/Engine/EngineMeshes/Cube', destinationPath: `${DIR}/SM_Body` }, expected: 'success' },
  { scenario: 'ACTION: the first outfit on the static body asks for no skeletal usage', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: `${DIR}/SM_Body`, materials: [{ slot: 0, materialPath: `${DIR}/MI_Outfit_A` }] }, expected: 'success', assertions: [
    { path: `${R}.changed`, equals: 1, label: 'the slot took it' },
    { path: `${R}.skeletalUsageSet`, exists: false, label: 'a static mesh needs no skeletal usage' }] },
  { scenario: 'Setup: a skeleton', toolName: 'animation_physics', arguments: { action: 'create_skeleton', path: `${DIR}/SK_Body`, rootBoneName: 'Root', save: true }, expected: 'success' },

  { scenario: 'ACTION: skinned, the body\'s outfit gets the skeletal mesh usage and is saved', toolName: 'animation_physics', arguments: { action: 'skin_mesh_to_skeleton', staticMeshPath: `${DIR}/SM_Body`, skeletonPath: `${DIR}/SK_Body`, outputPath: `${DIR}/SKM_Body` }, expected: 'success', assertions: [
    { path: `${R}.skeletalUsageSet`, includes: MI('MI_Outfit_A'), label: 'the instance holds its own flag on 5.8' },
    { path: `${R}.skeletalUsageMissing`, length: 0, label: 'none left without it' }] },
  { scenario: 'CHECK: the skinned body\'s materials carry the flag on disk', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: `${DIR}/SKM_Body`, materialUsage: true }, expected: 'success', assertions: [
    { path: `${R}.isValid`, equals: true, label: 'nothing missing or unsaved' }] },
  { scenario: 'CHECK: the outfit\'s usages read back without a write', toolName: 'manage_asset', arguments: { action: 'get_material_info', assetPath: `${DIR}/MI_Outfit_A` }, expected: 'success', assertions: [
    { path: `${R}.usages`, includes: 'SkeletalMesh', label: 'the usage the skinning gave it' }] },
  { scenario: 'ACTION: skinned again, the flag is already there', toolName: 'animation_physics', arguments: { action: 'skin_mesh_to_skeleton', staticMeshPath: `${DIR}/SM_Body`, skeletonPath: `${DIR}/SK_Body`, outputPath: `${DIR}/SKM_Body_Again` }, expected: 'success', assertions: [
    { path: `${R}.skeletalUsageSet`, length: 0, label: 'nothing to set' }] },

  { scenario: 'ACTION: a second outfit set into the skeletal mesh gets the usage too', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: `${DIR}/SKM_Body`, materials: [{ slot: 0, materialPath: `${DIR}/MI_Outfit_B` }] }, expected: 'success', assertions: [
    { path: `${R}.assetType`, equals: 'SkeletalMesh', label: 'a skeletal mesh' },
    { path: `${R}.skeletalUsageSet`, includes: MI('MI_Outfit_B'), label: 'the new outfit flagged and saved' }] },
  { scenario: 'ACTION: over many meshes, each row names what it set', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPaths: [`${DIR}/SKM_Body_Again`], materials: [{ slot: 0, materialPath: `${DIR}/MI_Outfit_B` }] }, expected: 'success', assertions: [
    { path: `${R}.meshes.0.changed`, equals: 1, label: 'the slot changed' },
    { path: `${R}.meshes.0.skeletalUsageSet`, exists: false, label: 'the outfit already carries the flag' }] },
  { scenario: 'Setup: a fifth outfit flagged in memory only, as the editor flags what it draws', toolName: 'manage_asset', arguments: { action: 'set_material_usage', assetPath: `${DIR}/MI_Outfit_E`, usage: 'SkeletalMesh', value: true, save: false }, expected: 'success' },
  { scenario: 'ACTION: an outfit flagged but never saved is saved when set into the skeletal mesh', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: `${DIR}/SKM_Body`, materials: [{ slot: 0, materialPath: `${DIR}/MI_Outfit_E` }] }, expected: 'success', assertions: [
    { path: `${R}.skeletalUsageSet`, includes: MI('MI_Outfit_E'), label: 'the unsaved flag saved' }] },
  { scenario: 'ACTION: set into the other mesh, its flag is on disk already', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: `${DIR}/SKM_Body_Again`, materials: [{ slot: 0, materialPath: `${DIR}/MI_Outfit_E` }] }, expected: 'success', assertions: [
    { path: `${R}.changed`, equals: 1, label: 'the slot changed' },
    { path: `${R}.skeletalUsageSet`, exists: false, label: 'nothing left to save' }] },

  { scenario: 'Setup: the hero Character Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_Outfit', savePath: DIR, parentClass: 'Character' }, expected: 'success' },
  { scenario: 'ACTION: code that puts the third outfit on at run time gives it the usage', toolName: 'manage_blueprint', arguments: { action: 'write_graph_from_code', blueprintPath: BP, code: SET_C }, expected: 'success', assertions: [
    { path: `${R}.compiled`, equals: true, label: 'the Blueprint compiles' },
    { path: `${R}.materialUsageSet`, includes: MI('MI_Outfit_C'), label: 'the run-time outfit flagged and saved' }] },
  { scenario: 'CHECK: the Blueprint\'s run-time outfit carries the flag', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: BP, materialUsage: true }, expected: 'success', assertions: [
    { path: `${R}.isValid`, equals: true, label: 'nothing missing' }] },
  { scenario: 'Setup: the flag taken off the run-time outfit again', toolName: 'manage_asset', arguments: { action: 'set_material_usage', assetPath: `${DIR}/MI_Outfit_C`, usage: 'SkeletalMesh', value: false }, expected: 'success' },
  { scenario: 'CHECK: the audit names the Set Material node that needs it', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: BP, materialUsage: true }, expected: 'success', assertions: [
    { path: `${R}.results.0.isValid`, equals: false, label: 'the Blueprint is flagged' },
    { path: `${R}.results.0.materialUsage.0.usage`, equals: 'SkeletalMesh', label: 'the skeletal mesh usage' },
    { path: `${R}.results.0.materialUsage.0.component`, includes: 'SetMaterial', label: 'on the node that sets it (its title: SetMaterial on 5.8)' }] },
  { scenario: 'ACTION: the same code written again sets it back', toolName: 'manage_blueprint', arguments: { action: 'write_graph_from_code', replace: true, blueprintPath: BP, code: SET_C }, consent: { capability: 'blueprint.write_graph_from_code', acknowledge: 'explicit' }, expected: 'success', assertions: [
    { path: `${R}.materialUsageSet`, includes: MI('MI_Outfit_C'), label: 'flagged again' }] },

  { scenario: 'ACTION: a graph batch that puts a fourth outfit on gives it the usage too', toolName: 'manage_blueprint', arguments: { action: 'build_graph', blueprintPath: BP, graphName: 'EventGraph', operations: [
    { edit: 'add_event', id: 'ev', customEventName: 'WearOutfitD' },
    { edit: 'create_node', id: 'mesh', nodeType: 'VariableGet', memberName: 'Mesh', memberClass: 'Character' },
    { edit: 'create_node', id: 'set', nodeType: 'CallFunction', memberName: 'SetMaterial', memberClass: 'PrimitiveComponent', pinDefaults: { ElementIndex: 0, Material: MI('MI_Outfit_D') } },
    { edit: 'connect_pins', from: '$ev.then', to: '$set.execute' },
    { edit: 'connect_pins', from: '$mesh.Mesh', to: '$set.self' }] }, expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.materialUsageSet`, includes: MI('MI_Outfit_D'), label: 'the batch\'s outfit flagged and saved' }] },

  // A morph target moves slot 0 of the skinned body, which holds the fifth outfit by now.
  { scenario: 'ACTION: a morph target gives the outfit in the slot it moves the morph target usage', toolName: 'animation_physics', arguments: { action: 'create_morph_target', skeletalMeshPath: `${DIR}/SKM_Body`, morphTargetName: 'Smile', deltas: [{ vertexIndex: 0, positionDelta: { x: 0, y: 0, z: 1 } }] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.created`, equals: true, label: 'the morph is made' },
    { path: `${R}.materialUsageSet`, includes: MI('MI_Outfit_E'), label: 'the outfit a playing morph would have lost' }] },
  { scenario: 'CHECK: the skinned body with its morph target is whole', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: `${DIR}/SKM_Body`, materialUsage: true }, expected: 'success', assertions: [
    { path: `${R}.isValid`, equals: true, label: 'nothing missing or unsaved' }] },
  { scenario: 'Setup: the morph target usage taken off that outfit again', toolName: 'manage_asset', arguments: { action: 'set_material_usage', assetPath: `${DIR}/MI_Outfit_E`, usage: 'MorphTargets', value: false }, expected: 'success' },
  { scenario: 'CHECK: the audit asks for it in the slot the morph moves', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: `${DIR}/SKM_Body`, materialUsage: true }, expected: 'success', assertions: [
    { path: `${R}.results.0.isValid`, equals: false, label: 'the mesh is flagged' },
    { path: `${R}.results.0.materialUsage`, includesObject: { usage: 'MorphTargets' }, label: 'by the usage a playing morph checks' }] },
  { scenario: 'ACTION: an outfit set into that slot gets the morph target usage with the skeletal one', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: `${DIR}/SKM_Body`, materials: [{ slot: 0, materialPath: `${DIR}/MI_Outfit_F` }] }, expected: 'success', assertions: [
    { path: `${R}.skeletalUsageSet`, includes: MI('MI_Outfit_F'), label: 'flagged and saved' }] },
  { scenario: 'CHECK: both usages are on disk for the new outfit', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: `${DIR}/SKM_Body`, materialUsage: true }, expected: 'success', assertions: [
    { path: `${R}.isValid`, equals: true, label: 'nothing missing or unsaved' }] },

  // A prop whose static mesh has Nanite on: its component's class says nothing of the usage its materials need.
  { scenario: 'Setup: Nanite on the static body', toolName: 'manage_asset', arguments: { action: 'nanite_rebuild_mesh', assetPath: `${DIR}/SM_Body`, enabled: true }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'Setup: a prop Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_Prop', savePath: DIR, parentClass: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: its body, the Nanite mesh', toolName: 'manage_blueprint', arguments: { action: 'add_component', blueprintPath: PROP, componentClass: 'StaticMeshComponent', componentName: 'Body', meshPath: `${DIR}/SM_Body` }, expected: 'success' },
  { scenario: 'ACTION: a graph batch that sets an outfit on the Nanite body at run time gives it the Nanite usage', toolName: 'manage_blueprint', arguments: { action: 'build_graph', blueprintPath: PROP, graphName: 'EventGraph', operations: [
    { edit: 'add_event', id: 'ev', customEventName: 'WearOutfitG' },
    { edit: 'create_node', id: 'body', nodeType: 'VariableGet', memberName: 'Body' },
    { edit: 'create_node', id: 'set', nodeType: 'CallFunction', memberName: 'SetMaterial', memberClass: 'PrimitiveComponent', pinDefaults: { ElementIndex: 0, Material: MI('MI_Outfit_G') } },
    { edit: 'connect_pins', from: '$ev.then', to: '$set.execute' },
    { edit: 'connect_pins', from: '$body.Body', to: '$set.self' }] }, expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.materialUsageSet`, includes: MI('MI_Outfit_G'), label: 'the run-time outfit flagged and saved' }] },
  { scenario: 'CHECK: the prop\'s run-time outfit carries the flag', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: PROP, materialUsage: true }, expected: 'success', assertions: [
    { path: `${R}.isValid`, equals: true, label: 'nothing missing' }] },
  { scenario: 'Setup: the Nanite usage taken off the run-time outfit again', toolName: 'manage_asset', arguments: { action: 'set_material_usage', assetPath: `${DIR}/MI_Outfit_G`, usage: 'Nanite', value: false }, expected: 'success' },
  { scenario: 'CHECK: the audit names the node and the Nanite usage', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: PROP, materialUsage: true }, expected: 'success', assertions: [
    { path: `${R}.results.0.isValid`, equals: false, label: 'the Blueprint is flagged' },
    { path: `${R}.results.0.materialUsage`, includesObject: { usage: 'Nanite' }, label: 'by the usage the body\'s mesh needs' }] },

  { scenario: 'Cleanup: the outfit folder', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('outfit-materials', testCases);

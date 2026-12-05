#!/usr/bin/env node
// manage_asset on a copy of the engine cube and a material of its own: set_mesh_materials adds a slot and has LOD 0 draw
// it (addSlots, lodSections), and refuses a slot already there, a LOD the mesh has not and a structure edit over many
// meshes; set_mesh_build_settings sets a build setting and the mesh's own distance field switch on a source LOD, and
// refuses a LOD, a setting name and engine content; nanite_rebuild_mesh turns Nanite on and off again (enabled);
// set_material_usage sets a usage flag; and audit_project runs on the clingo engine (incremental false) and from scratch
// on the incremental one (rebuild). (tests/mcp-tools/core/mesh-settings.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/MeshSettings_${ts}`;
const MESH = `${FOLDER}/SM_Cube`;
const MAT = `${FOLDER}/M_Usage`;
const CHEAP = '/Engine/BasicShapes/BasicShapeMaterial';
const R = 'structuredContent.result';

const testCases = [
  { scenario: 'Setup: a copy of the engine cube', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: '/Engine/EngineMeshes/Cube', destinationPath: MESH }, expected: 'success' },
  { scenario: 'Setup: a material', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_Usage', path: FOLDER }, expected: 'success' },

  // === SLOTS AND LOD SECTIONS ===
  { scenario: 'ACTION: set_mesh_materials adds a slot and has LOD 0 draw it', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: MESH, addSlots: [{ slotName: 'Cheap', materialPath: CHEAP }], lodSections: [{ lod: 0, slot: 'Cheap' }] }, expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.structureChanged`, equals: true, label: 'the slots changed' },
    { path: `${R}.materialSlots`, minLength: 2, label: 'the new slot beside the old' },
    { path: `${R}.lodSections.0.lod`, equals: 0, label: 'LOD 0' },
    { path: `${R}.lodSections.0.sectionSlots.0`, gte: 1, label: 'draws the slot added after the first' },
  ] },
  { scenario: 'ERROR: set_mesh_materials adds a slot the mesh has already', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: MESH, addSlots: [{ slotName: 'Cheap', materialPath: CHEAP }] }, expected: 'error|MATERIAL_SLOTS_REFUSED' },
  { scenario: 'ERROR: set_mesh_materials sections of a LOD the mesh has not', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPath: MESH, lodSections: [{ lod: 7, slot: 0 }] }, expected: 'error|MATERIAL_SLOTS_REFUSED' },
  { scenario: 'ERROR: set_mesh_materials slot structure over many meshes', toolName: 'manage_asset', arguments: { action: 'set_mesh_materials', assetPaths: [MESH], addSlots: [{ slotName: 'Other', materialPath: CHEAP }] }, expected: 'error|INVALID_ARGUMENT' },

  // === BUILD SETTINGS ===
  { scenario: 'CONFIG: set_mesh_build_settings on LOD 0, unsaved', toolName: 'manage_asset', arguments: { action: 'set_mesh_build_settings', assetPath: MESH, lodIndex: 0, buildSettings: { MinLightmapResolution: 128 }, generateDistanceField: false, save: false }, expected: 'success', assertions: [
    { path: `${R}.lodIndex`, equals: 0, label: 'the source LOD' },
    { path: `${R}.changed`, includes: 'MinLightmapResolution', label: 'the build setting' },
    { path: `${R}.changed`, includes: 'generateDistanceField', label: 'and the mesh\'s own switch' },
    { path: `${R}.generateDistanceField`, equals: false, label: 'read back off' },
    { path: `${R}.rebuilt`, equals: true, label: 'rebuilt as Apply Changes does' },
  ] },
  { scenario: 'ERROR: set_mesh_build_settings on a LOD the mesh has not', toolName: 'manage_asset', arguments: { action: 'set_mesh_build_settings', assetPath: MESH, lodIndex: 5, generateDistanceField: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: set_mesh_build_settings with a name that is no build setting', toolName: 'manage_asset', arguments: { action: 'set_mesh_build_settings', assetPath: MESH, buildSettings: { NoSuchSetting: 1 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: set_mesh_build_settings on engine content', toolName: 'manage_asset', arguments: { action: 'set_mesh_build_settings', assetPath: '/Engine/BasicShapes/Cube', generateDistanceField: true }, expected: 'error|ENGINE_CONTENT' },

  // === NANITE ===
  { scenario: 'ACTION: nanite_rebuild_mesh enabled', toolName: 'manage_asset', arguments: { action: 'nanite_rebuild_mesh', assetPath: MESH, enabled: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.naniteEnabled`, equals: true, label: 'Nanite on' },
  ] },
  { scenario: 'ACTION: nanite_rebuild_mesh enabled false', toolName: 'manage_asset', arguments: { action: 'nanite_rebuild_mesh', assetPath: MESH, enabled: false }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.naniteEnabled`, equals: false, label: 'Nanite off: the mesh draws its LODs again' },
  ] },

  // === MATERIAL USAGE ===
  { scenario: 'CONFIG: set_material_usage SkeletalMesh', toolName: 'manage_asset', arguments: { action: 'set_material_usage', assetPath: MAT, usage: 'SkeletalMesh', value: true }, expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.value`, equals: true, label: 'the flag is set' },
    { path: `${R}.changed`, equals: true, label: 'it was not before' },
    { path: `${R}.usage`, includes: 'SkeletalMesh', label: 'that usage' },
  ] },
  { scenario: 'CONFIG: set_material_usage SkeletalMesh again', toolName: 'manage_asset', arguments: { action: 'set_material_usage', assetPath: MAT, usage: 'SkeletalMesh', value: true }, expected: 'success', assertions: [
    { path: `${R}.changed`, equals: false, label: 'already set' },
  ] },
  { scenario: 'ERROR: set_material_usage of a usage the engine has not', toolName: 'manage_asset', arguments: { action: 'set_material_usage', assetPath: MAT, usage: `Teleporting${ts}` }, expected: 'error|INVALID_ENUM' },

  // === AUDIT ENGINES ===
  { scenario: 'ACTION: audit_project on the clingo engine', toolName: 'manage_asset', arguments: { action: 'audit_project', paths: [FOLDER], audits: ['unused'], incremental: false }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.outcome`, equals: 'ok', label: 'the rules ran' },
    { path: `${R}.engine`, equals: 'clingo', label: 'solved again with clingo' },
  ] },
  { scenario: 'ACTION: audit_project rebuilt from scratch on the incremental engine', toolName: 'manage_asset', arguments: { action: 'audit_project', paths: [FOLDER], audits: ['unused'], rebuild: true }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.engine`, equals: 'incremental', label: 'the incremental engine' },
    { path: `${R}.incremental.mode`, equals: 'full', label: 'every fact taken again' },
  ] },
];

runToolTests('mesh-settings', testCases, { folder: FOLDER });

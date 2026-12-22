#!/usr/bin/env node
/**
 * External mesh and OpenUSD integration tests: verify_usd on a sound and a broken file, open_usd_stage and
 * sync_usd_stage on a live stage, and harden_mesh on a box turned inside out and on an open sheet closed to a manifold.
 */

import fs from 'node:fs';
import path from 'node:path';
import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const projectPath = process.env.UE_PROJECT_PATH ?? '/data/Game/MCPtest/MCPtest.uproject';
// UE_PROJECT_PATH names the project folder (as the server reads it); a .uproject path is taken too.
const projectDir = projectPath.endsWith('.uproject') ? path.dirname(projectPath) : projectPath;
const USD_DIR = `Saved/mcp-usd-${ts}`;
const GOOD = `${USD_DIR}/good.usda`;
const BAD = `${USD_DIR}/bad.usda`;
const STAGE = `UsdStage_Test_${ts}`;
const BOX = `HardenBox_${ts}`;
const MESH_FOLDER = `/Game/MCPTest/Harden_${ts}`;
const MESH = `${MESH_FOLDER}/SM_InsideOut`;
const MESH_KEPT = `${MESH_FOLDER}/SM_InsideOutKept`;
const SHEET = `HardenSheet_${ts}`;
const SHEET_MESH = `${MESH_FOLDER}/SM_Sheet`;

// A 100 cm cube's corners (corner k: x = k&1, y = k&2, z = k&4) and its quads, wound counter-clockwise seen from
// outside (USD's right-handed default).
const CORNERS = [0, 1, 2, 3, 4, 5, 6, 7].map((k) => [k & 1 ? 100 : 0, k & 2 ? 100 : 0, k & 4 ? 100 : 0]);
const QUADS = [[0, 2, 3, 1], [4, 5, 7, 6], [0, 1, 5, 4], [2, 6, 7, 3], [0, 4, 6, 2], [1, 3, 7, 5]];
const HEAD = (units) => `#usda 1.0\n(\n    defaultPrim = "World"\n${units ? '    metersPerUnit = 0.01\n    upAxis = "Z"\n' : ''})\n\n`;
const LOOKS = `    def Scope "Looks"
    {
        def Material "Grey"
        {
            token outputs:surface.connect = </World/Looks/Grey/Surface.outputs:surface>
            def Shader "Surface"
            {
                uniform token info:id = "UsdPreviewSurface"
                color3f inputs:diffuseColor = (0.5, 0.5, 0.5)
                token outputs:surface
            }
        }
    }
`;

function mesh(name, quads, { offset = 0, counts = quads.map(() => 4), extent = 100 } = {}) {
  const points = CORNERS.map(([x, y, z]) => `(${x + offset}, ${y}, ${z})`).join(', ');
  return `    def Mesh "${name}" (
        prepend apiSchemas = ["MaterialBindingAPI"]
    )
    {
        float3[] extent = [(${offset}, 0, 0), (${offset + extent}, ${extent}, ${extent})]
        int[] faceVertexCounts = [${counts.join(', ')}]
        int[] faceVertexIndices = [${quads.flat().join(', ')}]
        point3f[] points = [${points}]
        uniform token subdivisionScheme = "none"
        texCoord2f[] primvars:st = [${quads.map(() => '(0, 0), (1, 0), (1, 1), (0, 1)').join(', ')}] (
            interpolation = "faceVarying"
        )
        rel material:binding = </World/Looks/Grey>
    }
`;
}

// The parameter audit imports this suite only to read its cases; it must not write the fixtures.
if (!Array.isArray(globalThis.__capturedToolSuites)) {
  const dir = path.join(projectDir, USD_DIR);
  fs.mkdirSync(dir, { recursive: true });
  // Sound: a set (assembly) holding a crate and a prop referenced from its own file, each a component.
  fs.writeFileSync(path.join(dir, 'prop.usda'), `${HEAD(true)}def Xform "World"\n{\n${LOOKS}${mesh('Lamp', QUADS)}}\n`);
  fs.writeFileSync(path.join(dir, 'good.usda'), `${HEAD(true)}def Xform "World" (\n    kind = "assembly"\n)\n{\n${LOOKS}`
    + `    def Xform "Crate" (\n        kind = "component"\n    )\n    {\n${mesh('Box', QUADS)}    }\n`
    + '    def Xform "Prop" (\n        kind = "component"\n        prepend references = @./prop.usda@</World>\n    )\n    {\n'
    + '        double3 xformOp:translate = (300, 0, 0)\n        uniform token[] xformOpOrder = ["xformOp:translate"]\n    }\n}\n');
  // Broken: no units, a mesh inside out, one with a face wound against the rest, counts that do not match the indices,
  // and a reference to a file that does not exist.
  const flipped = QUADS.map((q, i) => (i === 3 ? [...q].reverse() : q));
  fs.writeFileSync(path.join(dir, 'bad.usda'), `${HEAD(false)}def Xform "World"\n{\n${LOOKS}`
    + mesh('InsideOut', QUADS.map((q) => [...q].reverse()))
    + mesh('Flipped', flipped, { offset: 300 })
    + mesh('BadTopology', QUADS, { offset: 600, counts: [4, 4, 4, 4, 4, 3] })
    + '    def Xform "Missing" (\n        prepend references = @./nowhere.usda@</World>\n    )\n    {\n    }\n}\n');
}

const testCases = [
  // === verify_usd ===
  { scenario: 'READ: verify_usd passes a sound set', toolName: 'manage_asset', arguments: { action: 'verify_usd', file: GOOD }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'no problem in the sound set' },
    { path: 'structuredContent.result.meshes', equals: 2, label: 'the crate and the referenced lamp' },
    { path: 'structuredContent.result.layers', equals: 2, label: 'the set and the prop file' },
    { path: 'structuredContent.result.metersPerUnit', equals: 0.01, label: 'centimetres' },
    { path: 'structuredContent.result.problems', length: 0, label: 'no problems listed' }] },
  { scenario: 'READ: verify_usd names each fault of a broken file', toolName: 'manage_asset', arguments: { action: 'verify_usd', file: BAD }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'the broken file is reported' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'inside_out', count: 1 }, label: 'the inside-out mesh' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'flipped', count: 1 }, label: 'the mesh with a face wound against the rest' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'bad_topology', count: 1 }, label: 'counts that do not match the indices' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'unresolved' }, label: 'the reference to a missing file' },
    { path: 'structuredContent.result.notes', includesObject: { check: 'units_unset' }, label: 'unset units are a note' }] },
  { scenario: 'ERROR: verify_usd refuses a file that does not exist', toolName: 'manage_asset', arguments: { action: 'verify_usd', file: `${USD_DIR}/nowhere.usda` }, expected: 'error|FILE_NOT_FOUND' },
  { scenario: 'ERROR: verify_usd refuses a stage actor that does not exist', toolName: 'manage_asset', arguments: { action: 'verify_usd', actorName: `NoSuchStage_${ts}` }, expected: 'error|NOT_FOUND' },

  // === open_usd_stage / sync_usd_stage ===
  { scenario: 'CREATE: open_usd_stage puts the set in the level', toolName: 'manage_asset', arguments: { action: 'open_usd_stage', file: GOOD, actorName: STAGE, location: [0, 0, 0] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the live stage holds up' },
    { path: 'structuredContent.result.spawned', equals: true, label: 'a new stage actor' },
    { path: 'structuredContent.result.components', equals: 2, label: 'a component for the crate and the lamp' },
    { path: 'structuredContent.result.layerStates', includesObject: { state: 'in_sync' }, label: 'its layers match their files' }] },
  { scenario: 'READ: verify_usd checks the live stage against the level', toolName: 'manage_asset', arguments: { action: 'verify_usd', actorName: STAGE }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'no drift, nothing missing' },
    { path: 'structuredContent.result.actorName', equals: STAGE, label: 'the stage actor' }] },
  { scenario: 'UPDATE: open_usd_stage reuses the actor with that label', toolName: 'manage_asset', arguments: { action: 'open_usd_stage', file: GOOD, actorName: STAGE }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.spawned', equals: false, label: 'no second actor' }] },
  { scenario: 'UPDATE: sync_usd_stage with nothing edited changes nothing', toolName: 'manage_asset', arguments: { action: 'sync_usd_stage', actorName: STAGE }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'still sound' },
    { path: 'structuredContent.result.pushed', length: 0, label: 'nothing written' },
    { path: 'structuredContent.result.pulled', length: 0, label: 'nothing reloaded' }] },
  { scenario: 'ERROR: sync_usd_stage refuses an unknown direction', toolName: 'manage_asset', arguments: { action: 'sync_usd_stage', actorName: STAGE, direction: 'sideways' }, expected: 'error' },
  { scenario: 'ERROR: open_usd_stage refuses a file that does not exist', toolName: 'manage_asset', arguments: { action: 'open_usd_stage', file: `${USD_DIR}/nowhere.usda` }, expected: 'error|FILE_NOT_FOUND' },
  { scenario: 'Cleanup: the stage actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: STAGE, force: true }, expected: 'success|not found' },

  // === harden_mesh ===
  { scenario: 'Setup: a box', toolName: 'manage_geometry', arguments: { action: 'create_primitive', primitive: 'box', name: BOX, width: 100, height: 100, depth: 100 }, expected: 'success' },
  { scenario: 'Setup: turned inside out', toolName: 'manage_geometry', arguments: { action: 'optimize_mesh', optimization: 'flip_normals', actorName: BOX }, expected: 'success' },
  { scenario: 'Setup: baked to a static mesh', toolName: 'manage_geometry', arguments: { action: 'convert_to_static_mesh', actorName: BOX, outputPath: MESH }, expected: 'success' },
  { scenario: 'READ: harden_mesh dryRun reports the repair and changes nothing', toolName: 'manage_asset', arguments: { action: 'harden_mesh', meshPath: MESH, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.before.insideOutParts', equals: 1, label: 'the box encloses a negative volume' },
    { path: 'structuredContent.result.repairs.piecesTurnedOutward', equals: 1, label: 'it would be turned outward' },
    { path: 'structuredContent.result.changed', equals: false, label: 'nothing changed' }] },
  { scenario: 'UPDATE: harden_mesh turns the box outward', toolName: 'manage_asset', arguments: { action: 'harden_mesh', meshPath: MESH }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'sound', label: 'sound after the repair' },
    { path: 'structuredContent.result.changed', equals: true, label: 'the mesh changed' },
    { path: 'structuredContent.result.after.insideOutParts', equals: 0, label: 'nothing inside out' },
    { path: 'structuredContent.result.remaining', length: 0, label: 'nothing left to repair' }] },
  { scenario: 'READ: check_mesh agrees the box is outward', toolName: 'inspect', arguments: { action: 'check_mesh', meshPath: MESH }, expected: 'success', assertions: [
    { path: 'structuredContent.result.insideOutParts', equals: 0, label: 'no inside-out part' },
    { path: 'structuredContent.result.volume', gte: 999000, label: 'a positive volume' }] },
  { scenario: 'UPDATE: harden_mesh again has nothing to do', toolName: 'manage_asset', arguments: { action: 'harden_mesh', meshPath: MESH }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'already_sound', label: 'already sound' },
    { path: 'structuredContent.result.changed', equals: false, label: 'not changed again' }] },
  { scenario: 'UPDATE: harden_mesh rebuilds the normals with hard edges, unsaved', toolName: 'manage_asset', arguments: { action: 'harden_mesh', meshPath: MESH, weldCm: 0.5, recomputeNormals: true, hardEdgeDegrees: 45, save: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'already_sound', label: 'no repair was needed' },
    { path: 'structuredContent.result.changed', equals: true, label: 'the normals were rebuilt' },
    { path: 'structuredContent.result.saved', equals: false, label: 'left unsaved' }] },
  { scenario: 'Setup: the box baked again, still inside out', toolName: 'manage_geometry', arguments: { action: 'convert_to_static_mesh', actorName: BOX, outputPath: MESH_KEPT }, expected: 'success' },
  { scenario: 'READ: harden_mesh with orient and turnInsideOut off leaves it inside out', toolName: 'manage_asset', arguments: { action: 'harden_mesh', meshPath: MESH_KEPT, orient: false, turnInsideOut: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'still a problem' },
    { path: 'structuredContent.result.repairs.piecesTurnedOutward', equals: 0, label: 'nothing turned' },
    { path: 'structuredContent.result.remaining', includesObject: { check: 'inside_out', count: 1 }, label: 'named as what remains' }] },
  { scenario: 'ERROR: harden_mesh refuses an asset that is not a static mesh', toolName: 'manage_asset', arguments: { action: 'harden_mesh', meshPath: '/Engine/BasicShapes/BasicShapeMaterial' }, expected: 'error|NOT_A_STATIC_MESH' },
  { scenario: 'Setup: an open sheet', toolName: 'manage_geometry', arguments: { action: 'create_plane', name: SHEET, width: 200, depth: 200 }, expected: 'success' },
  { scenario: 'Setup: the sheet baked to a static mesh', toolName: 'manage_geometry', arguments: { action: 'convert_to_static_mesh', actorName: SHEET, outputPath: SHEET_MESH }, expected: 'success' },
  { scenario: 'READ: harden_mesh closeManifold exact cannot close a sheet with nothing inside', toolName: 'manage_asset', arguments: { action: 'harden_mesh', meshPath: SHEET_MESH, closeManifold: 'exact', dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'still open' },
    { path: 'structuredContent.result.manifold.applied', equals: false, label: 'not closed' },
    { path: 'structuredContent.result.manifold.errorCode', equals: 'NOT_REPAIRABLE_EXACTLY', label: 'the exact tier cannot close it' }] },
  { scenario: 'UPDATE: harden_mesh closeManifold auto solidifies the sheet into a closed manifold', toolName: 'manage_asset', arguments: { action: 'harden_mesh', budgetSeconds: 20, meshPath: SHEET_MESH, closeManifold: 'auto' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.manifold.applied', equals: true, label: 'closed' },
    { path: 'structuredContent.result.manifold.tier', equals: 'solidify', label: 'by thickening the sheet' },
    { path: 'structuredContent.result.after.holes', equals: 0, label: 'no hole left' },
    { path: 'structuredContent.result.verdict', equals: 'sound', label: 'sound' }] },
  { scenario: 'READ: check_manifold agrees the hardened sheet is a closed manifold', toolName: 'manage_geometry', arguments: { action: 'check_manifold', meshPath: SHEET_MESH }, expected: 'success', assertions: [
    { path: 'structuredContent.result.manifold', equals: true, label: 'manifold' }] },
  { scenario: 'UPDATE: harden_mesh closeManifold remesh on a closed mesh is already manifold', toolName: 'manage_asset', arguments: { action: 'harden_mesh', meshPath: MESH, closeManifold: 'remesh', dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.manifold.tier', equals: 'remesh', label: 'remesh mode rebuilds even a sound shell' }] },
  { scenario: 'ERROR: harden_mesh refuses an unknown closeManifold', toolName: 'manage_asset', arguments: { action: 'harden_mesh', meshPath: SHEET_MESH, closeManifold: 'sometimes' }, expected: 'error' },
  { scenario: 'Cleanup: the sheet actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: SHEET, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the box actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: BOX }, expected: 'success|not found' },
  { scenario: 'Cleanup: the baked mesh', toolName: 'manage_asset', arguments: { action: 'delete', path: MESH_FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('external-meshes', testCases);

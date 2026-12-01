#!/usr/bin/env node
// manage_asset find_equivalent_materials, share_material_parents, suggest_material_functions,
// calibrate_material_costs, and the write options of simplify_material_graph.
// A set of five materials: two that drive Roughness with the same constant, one with another constant, and two that
// drive it with a scalar parameter of one name and different defaults. find_equivalent_materials finds the first two
// identical and the parameter pair equal up to their defaults; share_material_parents groups the constant three behind
// one parent (and the parameter pair behind another), says what it could not match with explain, and with apply makes
// the parents in the destination given. Four more materials remap a vertex colour channel (x * 0.5 + 0.5) and scale it
// by a constant of their own: saturation folds each into x * c + c, one Material Function of one input (c) over all
// four, held to minUses, maxInputs and maxFunctions. (Identical bodies would teach nothing: they are one graph already.) simplify_material_graph keeps or drops a parameter the rewrite no longer
// reads (keepParameters) and moves exactly interpolating math to the vertex shader only with interpolate.
// calibrate_material_costs compiles chains of each operator on this editor's shader platform; an editor that compiles
// no shaders (-nullrhi) refuses it NO_SHADER_STATISTICS, and that case is counted skipped there.
// (tests/mcp-tools/core/material-sharing.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const ROOT = `/Game/MCPTest/MaterialSharing_${ts}`;
const SET = `${ROOT}/Set`;
const LIB = `${ROOT}/Lib`;
const SHARED = `${ROOT}/Shared`;
const SIMPLIFY = `${ROOT}/Simplify`;
const R = 'structuredContent.result';

const material = (folder, name, operations) => [
  { scenario: `Setup: material ${name}`, toolName: 'manage_asset', arguments: { action: 'create_material', name, path: folder }, expected: 'success' },
  { scenario: `Setup: the graph of ${name}`, toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: `${folder}/${name}`, operations }, expected: 'success' },
];
const constantRoughness = (value) => [
  { edit: 'add_material_node', id: 'k', nodeType: 'Constant', defaultValue: value },
  { edit: 'connect_nodes', from: '$k', to: 'Main.Roughness' },
];
const parameterRoughness = (value) => [
  { edit: 'add_scalar_parameter', id: 'p', name: 'Rough', defaultValue: value },
  { edit: 'connect_nodes', from: '$p', to: 'Main.Roughness' },
];
// uv * scale + bias into Emissive: math that interpolates exactly across a triangle, and a subgraph to repeat.
const uvRamp = (scale, bias) => [
  { edit: 'add_texture_coordinate', id: 'uv' },
  { edit: 'add_math_node', id: 'm', operation: 'Multiply', constB: scale },
  { edit: 'add_math_node', id: 'a', operation: 'Add', constB: bias },
  { edit: 'connect_nodes', from: '$uv', to: '$m.A' },
  { edit: 'connect_nodes', from: '$m', to: '$a.A' },
  { edit: 'connect_nodes', from: '$a', to: 'Main.EmissiveColor' },
];
// VertexColor.R * 0.5 + 0.5, scaled by k, into Roughness: the pattern library learning abstracts over k.
const scaledRemap = (k) => [
  { edit: 'add_material_node', id: 'vc', nodeType: 'VertexColor' },
  { edit: 'add_math_node', id: 'h', operation: 'Multiply', constB: 0.5 },
  { edit: 'add_math_node', id: 's', operation: 'Add', constB: 0.5 },
  { edit: 'add_math_node', id: 'k', operation: 'Multiply', constB: k },
  { edit: 'connect_nodes', from: '$vc.R', to: '$h.A' },
  { edit: 'connect_nodes', from: '$h', to: '$s.A' },
  { edit: 'connect_nodes', from: '$s', to: '$k.A' },
  { edit: 'connect_nodes', from: '$k', to: 'Main.Roughness' },
];
// A parameter multiplied by 0: the rewrite drives Roughness with 0 and reads the parameter no more.
const deadParameter = [
  { edit: 'add_scalar_parameter', id: 'g', name: 'Gain', defaultValue: 0.8 },
  { edit: 'add_math_node', id: 'z', operation: 'Multiply', constB: 0 },
  { edit: 'connect_nodes', from: '$g', to: '$z.A' },
  { edit: 'connect_nodes', from: '$z', to: 'Main.Roughness' },
];
const LIB_SCALES = { M_LibA: 0.2, M_LibB: 0.3, M_LibC: 0.7, M_LibD: 0.9 };
const LIB_PATHS = Object.keys(LIB_SCALES).map((name) => `${LIB}/${name}`);

const testCases = [
  ...material(SET, 'M_ConstA', constantRoughness(0.25)),
  ...material(SET, 'M_ConstB', constantRoughness(0.25)),
  ...material(SET, 'M_ConstC', constantRoughness(0.75)),
  ...material(SET, 'M_ParamD', parameterRoughness(0.3)),
  ...material(SET, 'M_ParamE', parameterRoughness(0.6)),

  // === EQUIVALENCE ===
  { scenario: 'READ: find_equivalent_materials in the set', toolName: 'manage_asset', arguments: { action: 'find_equivalent_materials', folder: SET }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.materialsRead`, equals: 5, label: 'the five materials' },
    { path: `${R}.identical`, length: 1, label: 'one identical group' },
    { path: `${R}.identical.0.materials`, length: 2, label: 'the two with the same constant' },
    { path: `${R}.sameExceptParameterDefaults`, length: 1, label: 'the parameter pair, equal up to its defaults' },
    { path: `${R}.shaderMapsSavedByMerging`, equals: 1, label: 'one shader map saved by merging the identical pair' },
  ] },
  { scenario: 'READ: find_equivalent_materials of the two that differ in their constant', toolName: 'manage_asset', arguments: { action: 'find_equivalent_materials', assetPaths: [`${SET}/M_ConstA`, `${SET}/M_ConstC`] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.materialsRead`, equals: 2, label: 'the two named' },
    { path: `${R}.identical`, length: 0, label: 'not identical: the constant is in the key' },
  ] },
  { scenario: 'ERROR: find_equivalent_materials of a path that is no material', toolName: 'manage_asset', arguments: { action: 'find_equivalent_materials', assetPaths: ['/Engine/EngineResources/DefaultTexture'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: find_equivalent_materials with nothing to read', toolName: 'manage_asset', arguments: { action: 'find_equivalent_materials' }, expected: 'error|MISSING_REQUIRED_ONEOF' },

  // === SHARED PARENTS ===
  { scenario: 'READ: share_material_parents dry run with explain', toolName: 'manage_asset', arguments: { action: 'share_material_parents', folder: SET, explain: true }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.materialsRead`, equals: 5, label: 'the five materials' },
    { path: `${R}.materialsGrouped`, gte: 3, label: 'the three constant materials share a parent at least' },
    { path: `${R}.shaderMapsSaved`, gte: 2, label: 'two shader maps fewer for them' },
    { path: `${R}.unmatched`, exists: true, label: 'explain lists why the rest did not match' },
    { path: 'structuredContent.receipt.changes', exists: false, label: 'a dry run makes nothing' },
  ] },
  { scenario: 'READ: share_material_parents without explain leaves the reasons out', toolName: 'manage_asset', arguments: { action: 'share_material_parents', folder: SET }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.unmatched`, exists: false, label: 'no unmatched list' },
  ] },
  { scenario: 'ERROR: share_material_parents with a destination outside the project', toolName: 'manage_asset', arguments: { action: 'share_material_parents', folder: SET, destination: '../Outside' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ACTION: share_material_parents apply makes the parents in the destination, unmeasured', toolName: 'manage_asset', arguments: { action: 'share_material_parents', folder: SET, apply: true, measure: false, destination: SHARED }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.receipt.changes', minLength: 1, label: 'parents and instances made' },
    { path: `${R}.groups.0.parent`, includes: SHARED, label: 'the parent in the destination given' },
    { path: `${R}.shaderMapsBefore`, exists: true, label: 'shader maps counted' },
    { path: `${R}.shadersBefore`, exists: false, label: 'measure false compiles nothing to count shaders' },
  ] },

  // === LIBRARY LEARNING === (VertexColor.R * 0.5 + 0.5) * k in four materials, k their own.
  ...Object.entries(LIB_SCALES).flatMap(([name, k]) => material(LIB, name, scaledRemap(k))),
  { scenario: 'READ: suggest_material_functions finds the shared remap', toolName: 'manage_asset', arguments: { action: 'suggest_material_functions', assetPaths: LIB_PATHS }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.materialsRead`, equals: 4, label: 'the four materials' },
    { path: `${R}.functions`, minLength: 1, label: 'a function they share' },
    { path: `${R}.functions.0.uses`, gte: 2, label: 'used at least twice' },
  ] },
  { scenario: 'READ: suggest_material_functions with minUses past the set finds none', toolName: 'manage_asset', arguments: { action: 'suggest_material_functions', assetPaths: LIB_PATHS, minUses: 99 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.functions`, length: 0, label: 'nothing is used 99 times' },
  ] },
  { scenario: 'READ: suggest_material_functions capped at one function of one input', toolName: 'manage_asset', arguments: { action: 'suggest_material_functions', assetPaths: LIB_PATHS, maxFunctions: 1, maxInputs: 1 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.functions`, length: 1, label: 'maxFunctions 1' },
    { path: `${R}.functions.0.inputs`, lte: 1, label: 'maxInputs 1' },
  ] },
  { scenario: 'ERROR: suggest_material_functions with nothing to read', toolName: 'manage_asset', arguments: { action: 'suggest_material_functions', folder: `${ROOT}/Empty` }, expected: 'error|INVALID_ARGUMENT' },

  // === SIMPLIFY WRITE OPTIONS ===
  ...material(SIMPLIFY, 'M_DeadParam', deadParameter),
  { scenario: 'READ: simplify_material_graph keeps the parameter the rewrite no longer reads', toolName: 'manage_asset', arguments: { action: 'simplify_material_graph', assetPath: `${SIMPLIFY}/M_DeadParam`, measure: false }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.expressionsRemoved`, equals: 1, label: 'only the multiply goes' },
    { path: `${R}.shader`, exists: false, label: 'measure false compiles nothing' },
  ] },
  { scenario: 'READ: simplify_material_graph keepParameters false drops it too', toolName: 'manage_asset', arguments: { action: 'simplify_material_graph', assetPath: `${SIMPLIFY}/M_DeadParam`, measure: false, keepParameters: false }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.expressionsRemoved`, equals: 2, label: 'the multiply and the parameter' },
  ] },
  ...material(SIMPLIFY, 'M_Ramp', uvRamp(4, 0.25)),
  { scenario: 'READ: simplify_material_graph moves the ramp to the vertex shader', toolName: 'manage_asset', arguments: { action: 'simplify_material_graph', assetPath: `${SIMPLIFY}/M_Ramp`, measure: false, interpolate: true }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.interpolated.values`, gte: 1, label: 'uv * 4 + 0.25 interpolated' },
  ] },
  { scenario: 'READ: simplify_material_graph interpolate false keeps it per pixel', toolName: 'manage_asset', arguments: { action: 'simplify_material_graph', assetPath: `${SIMPLIFY}/M_Ramp`, measure: false, interpolate: false }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.interpolated.values`, equals: 0, label: 'nothing interpolated' },
    { path: `${R}.interpolated.considered`, length: 0, label: 'nothing considered' },
  ] },

  // === CALIBRATION === needs an editor that compiles shaders.
  { scenario: 'ACTION: calibrate_material_costs with short chains', toolName: 'manage_asset', arguments: { action: 'calibrate_material_costs', steps: 2 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.baselinePixelInstructions`, gte: 1, label: 'a baseline measured' },
    { path: `${R}.ops.Mul`, gte: 0, label: 'a cost per operator' },
    { path: `${R}.ops.Cos`, gte: 0, label: 'the unary ones too' },
    { path: `${R}.saved`, equals: true, label: 'saved for simplify_material_graph' },
    { path: `${R}.file`, exists: true, label: 'where' },
  ] },
];

runToolTests('material-sharing', testCases, { folder: ROOT, absentOn: ['NO_SHADER_STATISTICS'] });

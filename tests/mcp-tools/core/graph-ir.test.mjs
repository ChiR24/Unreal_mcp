#!/usr/bin/env node
// manage_asset export_graph_ir, diff_graph_ir, apply_graph_ir and simplify_blueprint_graph: a Blueprint's graphs as
// graph IR. A Blueprint with a Print String in its event graph is exported whole, as an outline and one graph alone;
// it is diffed against its saved file, against a second, empty Blueprint and against a material (another family);
// a move applied as an op shows in a diff only with positions, revertToSaved puts it back, and applying the empty
// Blueprint as targetPath leaves nothing to differ. A third Blueprint holds a function returning (X * 1) + 0:
// simplify_blueprint_graph drops the * 1 with the exact rules and the + 0 too with fastMath, checks the rewrite by
// running the function, and applies it. (tests/mcp-tools/core/graph-ir.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/GraphIr_${ts}`;
const BP_A = `${FOLDER}/BP_IrA`;
const BP_B = `${FOLDER}/BP_IrB`;
const BP_MATH = `${FOLDER}/BP_IrMath`;
const MATERIAL = `${FOLDER}/M_IrOther`;
const R = 'structuredContent.result';

const testCases = [
  // === SETUP ===
  { scenario: 'Setup: Blueprint A', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BP_A, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a Print String in its event graph', toolName: 'manage_blueprint', arguments: { action: 'add_node', blueprintPath: BP_A, nodeType: 'PrintString', functionName: 'PrintString', graphName: 'EventGraph', posX: 900, posY: 600 }, expected: 'success' },
  { scenario: 'Setup: Blueprint A saved', toolName: 'control_editor', arguments: { action: 'save_all', assetPaths: [BP_A] }, expected: 'success' },
  { scenario: 'Setup: Blueprint B, with nothing added', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BP_B, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a material, a graph of another family', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_IrOther', path: FOLDER }, expected: 'success' },

  // === EXPORT ===
  { scenario: 'READ: export_graph_ir outline names the graphs and leaves the IR out', toolName: 'manage_asset', arguments: { action: 'export_graph_ir', assetPath: BP_A, outline: true }, expected: 'success', assertions: [
    { path: `${R}.graphs`, includesObject: { name: 'EventGraph' }, label: 'the event graph, with its size' },
    { path: `${R}.ir`, exists: false, label: 'no IR with outline' },
  ] },
  { scenario: 'READ: export_graph_ir of the event graph alone', toolName: 'manage_asset', arguments: { action: 'export_graph_ir', assetPath: BP_A, graph: 'EventGraph' }, expected: 'success',
    captureResult: { key: 'printNode', fromField: 'result.ir.graphs.0.nodes', where: { path: 'kind', includes: 'PrintString' }, selectField: 'id' }, assertions: [
      { path: `${R}.ir.family`, equals: 'blueprint', label: 'the Blueprint family' },
      { path: `${R}.ir.graphs`, length: 1, label: 'only the graph named' },
      { path: `${R}.ir.graphs.0.name`, equals: 'EventGraph', label: 'the event graph' },
    ] },
  { scenario: 'ERROR: export_graph_ir of a graph the Blueprint lacks', toolName: 'manage_asset', arguments: { action: 'export_graph_ir', assetPath: BP_A, graph: `NoSuchGraph_${ts}` }, expected: 'error|GRAPH_NOT_FOUND' },
  { scenario: 'ERROR: export_graph_ir of a texture', toolName: 'manage_asset', arguments: { action: 'export_graph_ir', assetPath: '/Engine/EngineResources/DefaultTexture' }, expected: 'error|UNSUPPORTED_ASSET_TYPE' },
  { scenario: 'ERROR: export_graph_ir of an asset that is not there', toolName: 'manage_asset', arguments: { action: 'export_graph_ir', assetPath: `${FOLDER}/BP_NoSuch` }, expected: 'error|ASSET_NOT_FOUND' },

  // === DIFF ===
  { scenario: 'READ: diff_graph_ir against its saved file, just saved', toolName: 'manage_asset', arguments: { action: 'diff_graph_ir', assetPath: BP_A }, expected: 'success', assertions: [
    { path: `${R}.identical`, equals: true, label: 'no change since the save' },
    { path: `${R}.against`, equals: 'its saved file', label: 'against the saved file by default' },
  ] },
  { scenario: 'READ: diff_graph_ir targetPath the empty Blueprint', toolName: 'manage_asset', arguments: { action: 'diff_graph_ir', assetPath: BP_A, targetPath: BP_B }, expected: 'success', assertions: [
    { path: `${R}.identical`, equals: false, label: 'they differ' },
    { path: `${R}.removed`, gte: 1, label: 'the Print String goes' },
    { path: `${R}.ops`, includesObject: { op: 'remove_node' }, label: 'as a remove_node op' },
    { path: `${R}.against`, includes: 'BP_IrB', label: 'against B' },
  ] },
  { scenario: 'ERROR: diff_graph_ir targetPath a material', toolName: 'manage_asset', arguments: { action: 'diff_graph_ir', assetPath: BP_A, targetPath: MATERIAL }, expected: 'error|KIND_MISMATCH' },

  // === APPLY ===
  { scenario: 'ACTION: apply_graph_ir moves the Print String with an op', toolName: 'manage_asset', arguments: { action: 'apply_graph_ir', assetPath: BP_A, ops: [{ op: 'move_node', graph: 'EventGraph', node: '${captured:printNode}', position: [1600, 1200] }] }, expected: 'success', assertions: [
    { path: `${R}.applied`, equals: 1, label: 'the one op applied' },
    { path: `${R}.total`, equals: 1, label: 'of one' },
    { path: `${R}.saved`, equals: false, label: 'not saved unless asked' },
  ] },
  { scenario: 'READ: diff_graph_ir positions true sees the move', toolName: 'manage_asset', arguments: { action: 'diff_graph_ir', assetPath: BP_A, positions: true }, expected: 'success', assertions: [
    { path: `${R}.identical`, equals: false, label: 'moved since the save' },
    { path: `${R}.ops`, includesObject: { op: 'move_node' }, label: 'a move_node op' },
  ] },
  { scenario: 'READ: diff_graph_ir without positions leaves the layout out', toolName: 'manage_asset', arguments: { action: 'diff_graph_ir', assetPath: BP_A }, expected: 'success', assertions: [
    { path: `${R}.identical`, equals: true, label: 'the same graph, only moved' },
  ] },
  { scenario: 'ACTION: apply_graph_ir revertToSaved puts it back as saved', toolName: 'manage_asset', arguments: { action: 'apply_graph_ir', assetPath: BP_A, revertToSaved: true, positions: true }, expected: 'success', assertions: [
    { path: `${R}.against`, equals: 'its saved file', label: 'made to match the saved file' },
    { path: `${R}.remaining`, equals: 0, label: 'nothing left to differ' },
  ] },
  { scenario: 'READ: diff_graph_ir positions true after the revert', toolName: 'manage_asset', arguments: { action: 'diff_graph_ir', assetPath: BP_A, positions: true }, expected: 'success', assertions: [
    { path: `${R}.identical`, equals: true, label: 'back where it was saved' },
  ] },
  { scenario: 'ERROR: apply_graph_ir with an op it does not know', toolName: 'manage_asset', arguments: { action: 'apply_graph_ir', assetPath: BP_A, ops: [{ op: 'teleport_node', graph: 'EventGraph', node: '${captured:printNode}' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: apply_graph_ir with ops and a target both', toolName: 'manage_asset', arguments: { action: 'apply_graph_ir', assetPath: BP_A, revertToSaved: true, ops: [] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: apply_graph_ir with neither ops nor a target', toolName: 'manage_asset', arguments: { action: 'apply_graph_ir', assetPath: BP_A }, expected: 'error|MISSING_REQUIRED_ONEOF' },
  { scenario: 'ACTION: apply_graph_ir targetPath makes A match the empty Blueprint', toolName: 'manage_asset', arguments: { action: 'apply_graph_ir', assetPath: BP_A, targetPath: BP_B }, expected: 'success', assertions: [
    { path: `${R}.applied`, gte: 1, label: 'the Print String removed' },
    { path: `${R}.remaining`, equals: 0, label: 'A now matches B' },
    { path: `${R}.against`, includes: 'BP_IrB', label: 'against B' },
  ] },
  { scenario: 'READ: diff_graph_ir targetPath B after the apply', toolName: 'manage_asset', arguments: { action: 'diff_graph_ir', assetPath: BP_A, targetPath: BP_B }, expected: 'success', assertions: [
    { path: `${R}.removed`, equals: 0, label: 'nothing of A left to remove' },
    { path: `${R}.added`, equals: 0, label: 'nothing of B to add' },
  ] },

  // === SIMPLIFY === a function returning (X * 1) + 0: * 1 is exact for every double, + 0 only under fast math (-0 + 0 is +0).
  { scenario: 'Setup: a Blueprint for the math', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BP_MATH, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: its function Redundant', toolName: 'manage_blueprint', arguments: { action: 'add_function', blueprintPath: BP_MATH, functionName: 'Redundant', inputs: [{ name: 'X', type: 'Float' }], outputs: [{ name: 'Result', type: 'Float' }] }, expected: 'success' },
  { scenario: 'Setup: its body (X * 1) + 0', toolName: 'manage_blueprint', arguments: { action: 'write_graph_from_code', blueprintPath: BP_MATH, code: '(fn Redundant (X)\n  (return (+ (* X 1.0) 0.0)))' }, expected: 'success', assertions: [
    { path: `${R}.compiled`, equals: true, label: 'the Blueprint compiles' },
  ] },
  { scenario: 'READ: simplify_blueprint_graph with exact rules only drops the * 1', toolName: 'manage_asset', arguments: { action: 'simplify_blueprint_graph', assetPath: BP_MATH, graphs: ['Redundant'], fastMath: false }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.graphs`, length: 1, label: 'only the graph named' },
    { path: `${R}.graphs.0.graph`, equals: 'Redundant', label: 'the function' },
    { path: `${R}.graphs.0.fastMath`, equals: false, label: 'exact rules' },
    { path: `${R}.graphs.0.pureCallsBefore`, equals: 2, label: 'a multiply and an add' },
    { path: `${R}.graphs.0.pureCallsAfter`, equals: 1, label: 'the add stays' },
    { path: `${R}.graphs.0.runCheck.tolerance`, equals: 'bit for bit', label: 'checked by running it, bit for bit' },
    { path: `${R}.applied`, equals: false, label: 'a dry run' },
  ] },
  { scenario: 'READ: simplify_blueprint_graph with fastMath drops the + 0 too, within its limits', toolName: 'manage_asset', arguments: { action: 'simplify_blueprint_graph', assetPath: BP_MATH, graph: 'Redundant', fastMath: true, extraction: 'exact_dag', extractSeconds: 5, maxIterations: 4, maxNodes: 5000, maxSeconds: 5 }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.graphs.0.fastMath`, equals: true, label: 'fast math on a function it can run' },
    { path: `${R}.graphs.0.pureCallsAfter`, equals: 0, label: 'X itself' },
    { path: `${R}.graphs.0.saturation.iterations`, lte: 4, label: 'no more rounds than maxIterations' },
    { path: `${R}.graphs.0.accepted`, equals: true, label: 'the same outputs on every run' },
    { path: `${R}.improves`, equals: true, label: 'an improvement to apply' },
  ] },
  { scenario: 'READ: simplify_blueprint_graph keeps fast math off a graph it cannot run', toolName: 'manage_asset', arguments: { action: 'simplify_blueprint_graph', assetPath: BP_MATH, graph: 'EventGraph', fastMath: true, extraction: 'greedy_dag' }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.graphs.0.graph`, equals: 'EventGraph', label: 'the event graph' },
    { path: `${R}.graphs.0.fastMath`, equals: false, label: 'not a function, so only exact rules' },
  ] },
  { scenario: 'ERROR: simplify_blueprint_graph with an extraction it does not know', toolName: 'manage_asset', arguments: { action: 'simplify_blueprint_graph', assetPath: BP_MATH, extraction: 'magic' }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'ERROR: simplify_blueprint_graph of a material', toolName: 'manage_asset', arguments: { action: 'simplify_blueprint_graph', assetPath: MATERIAL }, expected: 'error|UNSUPPORTED_ASSET_TYPE' },
  { scenario: 'ACTION: simplify_blueprint_graph apply writes the rewrite', toolName: 'manage_asset', arguments: { action: 'simplify_blueprint_graph', assetPath: BP_MATH, graph: 'Redundant', fastMath: true, apply: true }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.applied`, equals: true, label: 'applied' },
    { path: `${R}.saved`, equals: false, label: 'not saved unless asked' },
  ] },
  { scenario: 'READ: simplify_blueprint_graph after the apply finds nothing more', toolName: 'manage_asset', arguments: { action: 'simplify_blueprint_graph', assetPath: BP_MATH, graph: 'Redundant', fastMath: true }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.graphs.0.pureCallsBefore`, equals: 0, label: 'the function returns X' },
    { path: `${R}.improves`, equals: false, label: 'already the cheapest' },
  ] },
];

runToolTests('graph-ir', testCases, { folder: FOLDER });

#!/usr/bin/env node
// One undo takes back one call: edits of a Blueprint, its class defaults and a MetaSound that used to leave no undo step, a
// graph batch that leaves one per compile, and a refused batch that leaves none. And two edits of a variable that answered
// success with nothing changed: the type of one nodes use, the name of one with a RepNotify function.
// (tests/mcp-tools/core/undo-steps.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/UndoSteps_${ts}`;
const BP = `${FOLDER}/BP_Undo`;
const SOUND = `${FOLDER}/MS_Undo`;

const edit = (scenario, action, params, scope, more = []) => ({
  scenario, toolName: 'manage_blueprint', arguments: { action, blueprintPath: BP, ...params }, expected: 'success',
  assertions: [{ path: 'structuredContent.result.undo.transactionScope', equals: scope, label: 'the call left its undo step' }, ...more],
});
const undo = (scenario, transaction, more = []) => ({
  scenario, toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success',
  assertions: [{ path: 'structuredContent.result.transaction', equals: transaction, label: 'that call was the one undone' }, ...more],
});
const variables = (scenario, assertions) => ({
  scenario, toolName: 'manage_blueprint', arguments: { action: 'get_blueprint', blueprintPath: BP }, expected: 'success', assertions,
});
const lifeSpan = (scenario, value) => ({
  scenario, toolName: 'inspect', arguments: { action: 'get_property', blueprintPath: BP, propertyName: 'InitialLifeSpan' }, expected: 'success',
  assertions: [{ path: 'structuredContent.result.value', equals: value, label: 'the class default as it stands' }],
});

const testCases = [
  { scenario: 'Setup: a Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_Undo', savePath: FOLDER, parentClass: 'Actor' }, expected: 'success' },
  edit('Setup: a variable', 'add_variable', { variableName: 'Score', variableType: 'Integer' }, 'Add Variable'),
  edit('Setup: nodes that read and set it', 'build_graph', { graphName: 'EventGraph', operations: [
    { edit: 'create_node', id: 'get', nodeType: 'VariableGet', memberName: 'Score' },
    { edit: 'create_node', id: 'set', nodeType: 'VariableSet', memberName: 'Score' },
    { edit: 'connect_pins', from: '$get.Score', to: '$set.Score' },
  ] }, 'Blueprint: build_graph', [{ path: 'structuredContent.result.undo.steps', equals: 1, label: 'one step for the batch' }]),

  // The engine asks before either change and a request runs unattended, where the question is cancelled as a no.
  edit('UPDATE: the type of a variable nodes use', 'set_variable_type', { variableName: 'Score', variableType: 'Float' }, 'Blueprint: set_variable_type'),
  variables('READ: it has the new type', [{ path: 'structuredContent.result.variables.0.type', equals: 'float', label: 'changed' }]),
  undo('UPDATE: undo gives it its type back', 'Blueprint: set_variable_type'),
  variables('READ: it has the old type again', [{ path: 'structuredContent.result.variables.0.type', equals: 'int', label: 'back' }]),
  { scenario: 'Setup: a RepNotify function on it', toolName: 'manage_networking', arguments: { action: 'set_replicated_using', blueprintPath: BP, propertyName: 'Score', repNotifyFunc: 'OnRep_Score' }, expected: 'success' },
  edit('UPDATE: the name of a variable with a RepNotify function', 'rename_variable', { oldName: 'Score', newName: 'Points' }, 'Rename Variable'),
  variables('READ: it has the new name and replicates still', [
    { path: 'structuredContent.result.variables.0.name', equals: 'Points', label: 'renamed' },
    { path: 'structuredContent.result.variables.0.replicated', equals: true, label: 'still replicated' },
  ]),
  undo('UPDATE: undo gives it its name back', 'Rename Variable'),

  // A new variable must be compiled before a node can use it, so this batch leaves two steps.
  edit('BATCH: a variable and a node that reads it', 'build_graph', { graphName: 'EventGraph', operations: [
    { edit: 'add_variable', variableName: 'Hits', variableType: 'Integer' },
    { edit: 'create_node', id: 'hits', nodeType: 'VariableGet', memberName: 'Hits' },
  ] }, 'Blueprint: build_graph', [{ path: 'structuredContent.result.undo.steps', equals: 2, label: 'one step per compile' }]),
  undo('UPDATE: one undo takes the whole batch back', 'Blueprint: build_graph', [{ path: 'structuredContent.result.steps', equals: 2, label: 'both of its steps' }]),
  variables('READ: the variable went with it', [{ path: 'structuredContent.result.variables', length: 1, label: 'only the first variable' }]),
  { scenario: 'UPDATE: one redo brings it all back', toolName: 'control_editor', arguments: { action: 'redo' }, expected: 'success', assertions: [{ path: 'structuredContent.result.steps', equals: 2, label: 'both of its steps' }] },
  variables('READ: the variable is back', [{ path: 'structuredContent.result.variables', length: 2, label: 'both variables' }]),

  // The step a refused batch opened is taken back: undo reaches the call before it, not a half-built graph.
  edit('Setup: a change to find again', 'add_variable', { variableName: 'Marker', variableType: 'Boolean' }, 'Add Variable'),
  { scenario: 'ERROR: a batch refused at its last operation', toolName: 'manage_blueprint', arguments: { action: 'build_graph', blueprintPath: BP, graphName: 'EventGraph', operations: [
    { edit: 'create_node', id: 'ev', nodeType: 'CustomEvent', customEventName: 'Broken' },
    { edit: 'create_node', id: 'to', nodeType: 'VariableGet', memberName: 'Marker' },
    { edit: 'connect_pins', from: '$ev.NoSuchPin', to: '$to.Marker' },
  ] }, expected: 'error|NoSuchPin' },
  undo('UPDATE: undo takes back the call before the refused one', 'Add Variable'),

  edit('UPDATE: a class default', 'set_default', { propertyName: 'InitialLifeSpan', propertyValue: 7 }, 'Blueprint: set_default'),
  lifeSpan('READ: the default is set', 7),
  undo('UPDATE: undo takes the default back', 'Blueprint: set_default'),
  lifeSpan('READ: the default as it was, on the object the compile made', 0),
  { scenario: 'UPDATE: a class default through set_property', toolName: 'inspect', arguments: { action: 'set_property', blueprintPath: BP, propertyName: 'InitialLifeSpan', value: 4 }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'it left a step' }] },
  undo('UPDATE: undo takes that back too', 'Set Property'),
  lifeSpan('READ: the default as it was', 0),

  { scenario: 'Setup: a MetaSound', toolName: 'manage_audio', arguments: { action: 'create_metasound', name: 'MS_Undo', path: FOLDER }, expected: 'success' },
  { scenario: 'BATCH: two nodes and a link', toolName: 'manage_audio', arguments: { action: 'build_metasound', assetPath: SOUND, operations: [
    { edit: 'add_node', id: 'osc', nodeClassName: 'UE.Sine.Audio' },
    { edit: 'add_node', id: 'gain', nodeType: 'multiply_audio' },
    { edit: 'connect', from: '$osc.Audio', to: '$gain.PrimaryOperand' },
  ] }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.transactionScope', equals: 'Audio: build_metasound', label: 'one undo step' }] },
  undo('UPDATE: undo takes the MetaSound batch back', 'Audio: build_metasound'),
  { scenario: 'READ: the MetaSound has no link', toolName: 'manage_audio', arguments: { action: 'get_metasound_graph', assetPath: SOUND }, expected: 'success', assertions: [{ path: 'structuredContent.result.edgeCount', equals: 0, label: 'as before the batch' }] },

  { scenario: 'Cleanup: delete the folder', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('undo-steps', testCases, { folder: FOLDER });

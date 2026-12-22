#!/usr/bin/env node
// manage_blueprint set_variable_flags, set_blueprint_parent_class and reparent_scs_component makeRoot, on an actor
// Blueprint of its own. A float takes the Details panel's checkboxes (Transient, SaveGame, Config, Advanced Display) and an
// int is deprecated, each read back from the compiled variable; an object reference is refused Config; the Blueprint is
// reparented from Actor to Pawn and refused a parent that is no class, not an actor, or its own class; and a mesh
// component is made the root, the old root hung under it. (tests/mcp-tools/core/blueprint-structure.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/BlueprintStructure_${ts}`;
const BP = `${FOLDER}/BP_Struct`;
const R = 'structuredContent.result';
const bp = (action, extra) => ({ action, blueprintPath: BP, ...extra });

const testCases = [
  { scenario: 'Setup: an actor Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_Struct', savePath: FOLDER, parentClass: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a float', toolName: 'manage_blueprint', arguments: bp('add_variable', { variableName: 'Health', variableType: 'Float' }), expected: 'success' },
  { scenario: 'Setup: an int', toolName: 'manage_blueprint', arguments: bp('add_variable', { variableName: 'OldScore', variableType: 'Int' }), expected: 'success' },
  { scenario: 'Setup: an actor reference', toolName: 'manage_blueprint', arguments: bp('add_variable', { variableName: 'Target', variableType: 'Actor' }), expected: 'success' },

  // === VARIABLE FLAGS ===
  { scenario: 'CONFIG: set_variable_flags ticks four boxes on the float', toolName: 'manage_blueprint', arguments: bp('set_variable_flags', { variableName: 'Health', transient: true, saveGame: true, config: true, advancedDisplay: true, deprecated: false }), expected: 'success', assertions: [
    { path: `${R}.changed`, length: 5, label: 'every flag sent was written' },
    { path: `${R}.flags.transient`, equals: true, label: 'Transient' },
    { path: `${R}.flags.saveGame`, equals: true, label: 'SaveGame' },
    { path: `${R}.flags.config`, equals: true, label: 'Config Variable' },
    { path: `${R}.flags.advancedDisplay`, equals: true, label: 'Advanced Display' },
    { path: `${R}.flags.deprecated`, equals: false, label: 'not deprecated' },
    { path: `${R}.compiled`, equals: true, label: 'the Blueprint compiles with them' },
  ] },
  { scenario: 'CONFIG: set_variable_flags clears one and leaves the rest', toolName: 'manage_blueprint', arguments: bp('set_variable_flags', { variableName: 'Health', transient: false }), expected: 'success', assertions: [
    { path: `${R}.changed`, length: 1, label: 'only the one sent' },
    { path: `${R}.flags.transient`, equals: false, label: 'Transient cleared' },
    { path: `${R}.flags.saveGame`, equals: true, label: 'SaveGame kept' },
  ] },
  { scenario: 'CONFIG: set_variable_flags deprecates the int', toolName: 'manage_blueprint', arguments: bp('set_variable_flags', { variableName: 'OldScore', deprecated: true }), expected: 'success', assertions: [
    { path: `${R}.flags.deprecated`, equals: true, label: 'Deprecated' },
    { path: `${R}.variableName`, equals: 'OldScore', label: 'that variable' },
  ] },
  { scenario: 'ERROR: set_variable_flags Config on an object reference', toolName: 'manage_blueprint', arguments: bp('set_variable_flags', { variableName: 'Target', config: true }), expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: set_variable_flags with no flag', toolName: 'manage_blueprint', arguments: bp('set_variable_flags', { variableName: 'Health' }), expected: 'error|MISSING_REQUIRED_ONEOF' },
  { scenario: 'ERROR: set_variable_flags on a variable the Blueprint has not', toolName: 'manage_blueprint', arguments: bp('set_variable_flags', { variableName: `NoSuch_${ts}`, saveGame: true }), expected: 'error|NOT_FOUND' },

  // === PARENT CLASS ===
  { scenario: 'ACTION: set_blueprint_parent_class from Actor to Pawn', toolName: 'manage_blueprint', arguments: bp('set_blueprint_parent_class', { parentClass: 'Pawn' }), expected: 'success', assertions: [
    { path: `${R}.parentClass`, equals: '/Script/Engine.Pawn', label: 'now a Pawn' },
    { path: `${R}.previousParentClass`, equals: '/Script/Engine.Actor', label: 'it was an Actor' },
    { path: `${R}.compiled`, equals: true, label: 'and compiles' },
  ] },
  { scenario: 'ERROR: set_blueprint_parent_class to no class', toolName: 'manage_blueprint', arguments: bp('set_blueprint_parent_class', { parentClass: `NoSuchClass_${ts}` }), expected: 'error|CLASS_NOT_FOUND' },
  { scenario: 'ERROR: set_blueprint_parent_class to a class that is not an actor', toolName: 'manage_blueprint', arguments: bp('set_blueprint_parent_class', { parentClass: '/Script/CoreUObject.Object' }), expected: 'error|INVALID_PARENT_CLASS' },
  { scenario: 'ERROR: set_blueprint_parent_class to its own class', toolName: 'manage_blueprint', arguments: bp('set_blueprint_parent_class', { parentClass: `${BP}.BP_Struct_C` }), expected: 'error|INVALID_PARENT_CLASS' },

  // === ROOT COMPONENT ===
  { scenario: 'Setup: a mesh component under the root', toolName: 'manage_blueprint', arguments: bp('add_scs_component', { componentClass: 'StaticMeshComponent', componentName: 'Body' }), expected: 'success', foldTwin: false },
  { scenario: 'ACTION: reparent_scs_component makeRoot makes the mesh the root', toolName: 'manage_blueprint', arguments: bp('reparent_scs_component', { componentName: 'Body', makeRoot: true }), expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.previousRoot`, exists: true, label: 'the old root named' },
    { path: 'structuredContent.message', includes: 'is the root', label: 'Body is the root now' },
  ] },
  { scenario: 'ACTION: reparent_scs_component makeRoot once it is the root', toolName: 'manage_blueprint', arguments: bp('reparent_scs_component', { componentName: 'Body', makeRoot: true }), expected: 'success', assertions: [
    { path: 'structuredContent.message', includes: 'already the root', label: 'nothing to change' },
  ] },
  { scenario: 'ERROR: reparent_scs_component makeRoot of a component it has not', toolName: 'manage_blueprint', arguments: bp('reparent_scs_component', { componentName: `NoSuchComp_${ts}`, makeRoot: true }), expected: 'error|SCS_COMPONENT_NOT_FOUND' },
];

runToolTests('blueprint-structure', testCases, { folder: FOLDER });

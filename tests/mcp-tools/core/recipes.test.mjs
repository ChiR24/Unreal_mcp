#!/usr/bin/env node
// system_control save_recipe / run_recipe / list_recipes: a run_script script kept in the project under a name, with
// parameters, and run later as one checked call. Two sunk crates, a recipe that lifts every crate of a name prefix to a
// height, run with its arguments. save_recipe keeps a recipe only once its tests pass, each run, judged and undone: the
// crates are still sunk after the save, a failing test saves nothing, and a material a test run made is deleted again.
// Every name is this run's; the recipe is removed at the end.
// (tests/mcp-tools/core/recipes.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPRecipeTag_${ts}`;
const PREFIX = `MCP_RecipeCrate_${ts}`;
const NAME = `mcp_raise_${ts}`;
const SCRIPT = [
  '(let crates (control_actor.list :filter prefix))',
  '(for c crates.actors',
  '  (if (< c.location.z minZ)',
  '    (control_actor.set_transform :actorName c.name :location (obj :x c.location.x :y c.location.y :z minZ))))',
  '(return crates.count)',
].join('\n');

const LIFTED = [`${PREFIX}_A.location.z >= 49`, `${PREFIX}_B.location.z >= 49`];
const TESTS = [{ args: { prefix: PREFIX, minZ: 50 }, expect: LIFTED }];
const MAT_FOLDER = `/Game/MCPRecipeTrial_${ts}`;

const testCases = [
  { scenario: 'Setup: two sunk crates', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: `${PREFIX}_A`, location: { x: 40000, y: 40000, z: -100 } },
    { actorName: `${PREFIX}_B`, location: { x: 40300, y: 40000, z: -100 } },
  ] }, expected: 'success' },
  // propose_recipe reads the caller's last calls that succeeded: here the spawn just made. Nothing is saved.
  { scenario: 'READ: propose a recipe from the last call', toolName: 'system_control', arguments: { action: 'propose_recipe', steps: 1, name: `${NAME}_proposed`, summary: 'Spawn two crates.' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.stepCount', equals: 1, label: 'the spawn is its one step' },
    { path: 'structuredContent.result.saveCall.action', equals: 'save_recipe', label: 'the call that would keep it' },
    { path: 'structuredContent.result.saveCall.params.tests.0.args', exists: true, label: 'with a test of this run\'s args for the caller to state expect in' },
  ] },
  { scenario: 'ERROR: a recipe without tests is not kept', toolName: 'system_control', arguments: { action: 'save_recipe', name: NAME, paramNames: ['prefix', 'minZ'], script: SCRIPT }, expected: 'error|RECIPE_UNTESTED' },
  { scenario: 'ERROR: a test stating nothing that must hold', toolName: 'system_control', arguments: { action: 'save_recipe', name: NAME, paramNames: ['prefix', 'minZ'], script: SCRIPT, tests: [{ args: { prefix: PREFIX, minZ: 50 } }] }, expected: 'error|RECIPE_UNTESTED' },
  { scenario: 'ERROR: a test lacking an argument', toolName: 'system_control', arguments: { action: 'save_recipe', name: NAME, paramNames: ['prefix', 'minZ'], script: SCRIPT, tests: [{ args: { prefix: PREFIX }, expect: LIFTED }] }, expected: 'error|RECIPE_ARGS' },
  { scenario: 'ERROR: a failing test saves nothing and says what was found', toolName: 'system_control', arguments: { action: 'save_recipe', name: NAME, paramNames: ['prefix', 'minZ'], script: SCRIPT, tests: [{ args: { prefix: PREFIX, minZ: 50 }, expect: [`${PREFIX}_A.location.z >= 500`] }] }, expected: 'error|RECIPE_TEST_FAILED', assertions: [
    { path: 'structuredContent.typedError.unrealDetail.tests.0.verdicts.0.verdict', equals: 'failed', label: 'the assertion failed' },
    { path: 'structuredContent.typedError.unrealDetail.tests.0.verdicts.0.actual', exists: true, label: 'with what was found' },
    { path: 'structuredContent.typedError.unrealDetail.restored', equals: true, label: 'the test run was undone' },
  ] },
  { scenario: 'READ: nothing was saved', toolName: 'system_control', arguments: { action: 'list_recipes', query: `raise ${ts}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.recipes', length: 0, label: 'no recipe of this run' },
  ] },
  { scenario: 'ACTION: save the recipe, its test passing', toolName: 'system_control', arguments: { action: 'save_recipe', name: NAME, summary: 'Lift every crate of a name prefix to a height.', paramNames: ['prefix', 'minZ'], script: SCRIPT, tests: TESTS }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tests.0.passed', equals: true, label: 'the test passed' },
    { path: 'structuredContent.result.verified.tests', equals: 1, label: 'verified by one test' },
    { path: 'structuredContent.result.restored', equals: true, label: 'its run was undone' },
  ] },
  { scenario: 'READ: the test run was undone', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: `${PREFIX}_A` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.location.2', approximately: -100, tolerance: 0.5, label: 'still sunk' },
  ] },
  { scenario: 'ERROR: the name is taken', toolName: 'system_control', arguments: { action: 'save_recipe', name: NAME, paramNames: ['prefix', 'minZ'], script: SCRIPT, tests: TESTS }, expected: 'error|RECIPE_EXISTS' },
  { scenario: 'ACTION: replace it with overwrite', toolName: 'system_control', arguments: { action: 'save_recipe', name: NAME, summary: 'Lift every crate of a name prefix to a height.', paramNames: ['prefix', 'minZ'], script: SCRIPT, destructive: [], overwrite: true, tests: TESTS }, expected: 'success' },
  { scenario: 'ERROR: a name that is no file name', toolName: 'system_control', arguments: { action: 'save_recipe', name: 'bad-name', script: SCRIPT }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a script calling no capability', toolName: 'system_control', arguments: { action: 'save_recipe', name: `${NAME}_bad`, script: '(no_such_tool.no_such_action :x 1)', tests: TESTS }, expected: 'error|UNKNOWN_CAPABILITY' },
  // A test run that creates an asset: undo leaves it, so the trial deletes it.
  { scenario: 'ACTION: a recipe whose test makes a material', toolName: 'system_control', arguments: { action: 'save_recipe', name: `${NAME}_mat`, paramNames: ['folder'], script: '(material.create_material :name "M_Trial" :path folder)', destructive: ['material.create_material'], tests: [{ args: { folder: MAT_FOLDER }, expect: [`${PREFIX}_A.location.z < 0`] }] }, consent: { capability: 'system_control.save_recipe', acknowledge: 'elevated' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.restored', equals: true, label: 'the material was deleted again' },
  ] },
  { scenario: 'READ: the material is gone', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${MAT_FOLDER}/M_Trial` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.exists', equals: false, label: 'no material left by the test' },
  ] },
  { scenario: 'Cleanup: remove that recipe', toolName: 'system_control', arguments: { action: 'save_recipe', name: `${NAME}_mat`, remove: true }, expected: 'success' },
  { scenario: 'READ: it is listed', toolName: 'system_control', arguments: { action: 'list_recipes', query: `raise ${ts}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.recipes', length: 1, label: 'the one recipe of this run' },
  ] },
  { scenario: 'ERROR: run without its arguments', toolName: 'system_control', arguments: { action: 'run_recipe', name: NAME }, expected: 'error|RECIPE_ARGS' },
  { scenario: 'ERROR: run a recipe that does not exist', toolName: 'system_control', arguments: { action: 'run_recipe', name: `${NAME}_none` }, expected: 'error|RECIPE_NOT_FOUND' },
  { scenario: 'ACTION: run it', toolName: 'system_control', arguments: { action: 'run_recipe', name: NAME, args: { prefix: PREFIX, minZ: 50 }, maxSteps: 50, deadlineMs: 15000 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.returned', equals: 2, label: 'both crates were found' },
  ] },
  { scenario: 'READ: the crate was lifted', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: `${PREFIX}_A` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.location.2', approximately: 50, tolerance: 0.5, label: 'at the height given' },
  ] },
  { scenario: 'READ: the run marked it verified', toolName: 'system_control', arguments: { action: 'list_recipes', query: `raise ${ts}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.recipes.0.verified.engine', exists: true, label: 'the engine it ran on' },
  ] },
  // A recipe without parameters runs with no args at all.
  { scenario: 'ACTION: save a recipe without parameters', toolName: 'system_control', arguments: { action: 'save_recipe', name: `${NAME}_plain`, script: '(return 7)', tests: [{ args: {}, expect: [`${PREFIX}_B.location.z >= 49`] }] }, expected: 'success' },
  { scenario: 'ACTION: run it with no args', toolName: 'system_control', arguments: { action: 'run_recipe', name: `${NAME}_plain` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.returned', equals: 7, label: 'what it returns' },
  ] },
  { scenario: 'Cleanup: remove that recipe', toolName: 'system_control', arguments: { action: 'save_recipe', name: `${NAME}_plain`, remove: true }, expected: 'success' },
  { scenario: 'Cleanup: remove the recipe', toolName: 'system_control', arguments: { action: 'save_recipe', name: NAME, remove: true }, expected: 'success' },
  { scenario: 'ERROR: remove a recipe that is gone', toolName: 'system_control', arguments: { action: 'save_recipe', name: NAME, remove: true }, expected: 'error|RECIPE_NOT_FOUND' },
  { scenario: 'Cleanup: the crates', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success|not found' },
];

runToolTests('recipes', testCases, {});

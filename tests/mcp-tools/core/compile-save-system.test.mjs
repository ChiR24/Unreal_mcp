#!/usr/bin/env node
// system_control compile_save_system and audit_save_system: a hero's coins, score, name and spawn point saved at
// version 1; version 2 renames Coins to Gold as a string, turns Score into a double in place, drops Name and adds Level,
// and the version 1 golden save migrates into it; an unchanged re-run keeps the version; a Game Instance owner hooks
// Init and Shutdown; a reused old name, a string turned into a number in place, a default changed under old saves, a
// source the owner lacks, a second SaveGame on the hero's slot or on one an Async Save Game to Slot node writes, and a
// schema never written are refused.
// (tests/mcp-tools/core/compile-save-system.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/SaveSystem_${ts}`;
const HERO = `${DIR}/BP_Hero`;
const GAME = `${DIR}/BP_Game`;
const SG = `${DIR}/SG_Hero`;
const SG_GAME = `${DIR}/SG_Game`;
const RIVAL = `${DIR}/BP_Rival`;
const SETTINGS = `${DIR}/BP_Settings`;
const SG_RIVAL = `${DIR}/SG_Rival`;
const R = 'structuredContent.result';
const clean = (prefix, rule) => ({ path: `${prefix}.rules.${rule}.failed`, equals: 0, label: `${rule} holds` });
const variable = (blueprintPath, variableName, variableType, defaultValue) => ({
  scenario: `Setup: ${variableName}`, toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath, variableName, variableType, defaultValue, isPublic: true }, expected: 'success',
});
const V2 = [{ name: 'Gold', renamedFrom: 'Coins' }, { name: 'Score', source: 'ScoreReal' }, { name: 'Spawn' }, { name: 'Level' }];

const testCases = [
  // A level of its own, saved and without World Partition: a kept Play test opens it again, and all of it is in play.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `SaveSystem_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a hero', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: HERO, blueprintType: 'Actor' }, expected: 'success' },
  variable(HERO, 'Coins', 'Int', '0'),
  variable(HERO, 'Score', 'Int', '0'),
  variable(HERO, 'Nickname', 'String', ''),
  variable(HERO, 'Spawn', 'Vector', ''),
  variable(HERO, 'Gold', 'String', ''),
  variable(HERO, 'ScoreReal', 'Double', '0'),
  variable(HERO, 'Level', 'Int', '1'),
  { scenario: 'ERROR: no schema yet', toolName: 'system_control', arguments: { action: 'audit_save_system', saveGamePath: SG }, expected: 'error|NOT_FOUND' },
  { scenario: 'COMPILE: version 1', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, ownerPath: HERO, slotName: `Hero_${ts}`, userIndex: 0,
    fields: [{ name: 'Coins' }, { name: 'Score' }, { name: 'Nickname', type: 'String' }, { name: 'Spawn' }] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    { path: `${R}.version`, equals: 1, label: 'version 1' },
    { path: `${R}.fields`, length: 4, label: 'four fields' },
    { path: `${R}.ownerReport.compiled`, equals: true, label: 'the owner compiled' },
    { path: `${R}.goldenSave`, includes: `Tests/SaveFixtures/Game/MCPTest/SaveSystem_${ts}/SG_Hero/v1.sav`, label: 'its golden save under its own path' },
    clean(R + '.proof', 'roundtrip'),
    clean(R + '.proof', 'owner'),
  ] },
  { scenario: 'COMPILE: version 2 renames, retypes, adds and drops', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, ownerPath: HERO, slotName: `Hero_${ts}`, fields: V2 },
    expected: 'success', timeoutMs: 120000, assertions: [
      { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
      { path: `${R}.version`, equals: 2, label: 'version 2' },
      { path: `${R}.versionChanged`, equals: true, label: 'a new version' },
      { path: `${R}.migrationFields`, includes: 'Coins', label: 'Coins stays for old saves' },
      { path: `${R}.changes`, includes: 'Gold: renamed from Coins (Int to String)', label: 'the rename converts' },
      { path: `${R}.changes`, includes: 'Score: Int to Double in place', label: 'the retype in place' },
      { path: `${R}.proof.goldenSaves`, length: 2, label: 'both golden saves' },
      { path: `${R}.proof.goldenSaves.0.mismatches`, equals: 0, label: 'version 1 migrates exactly' },
      clean(R + '.proof', 'migration'),
      clean(R + '.proof', 'guarded'),
    ] },
  { scenario: 'COMPILE: unchanged keeps the version', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, ownerPath: HERO, slotName: `Hero_${ts}`, fields: V2 },
    expected: 'success', timeoutMs: 120000, assertions: [
      { path: `${R}.version`, equals: 2, label: 'still 2' },
      { path: `${R}.versionChanged`, equals: false, label: 'no new version' },
    ] },
  { scenario: 'AUDIT: the schema with its owner', toolName: 'system_control', arguments: { action: 'audit_save_system', saveGamePath: SG, ownerPath: HERO }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
    { path: `${R}.history`, length: 2, label: 'two versions' },
    clean(R, 'schema'),
    clean(R, 'portable'),
    clean(R, 'slot'),
    { path: `${R}.slotUsers`, length: 0, label: 'the slot is the hero\'s alone' },
  ] },
  // A second save system on the hero's slot with a SaveGame of its own would write over the hero's saves: refused, and
  // nothing is written.
  { scenario: 'Setup: a rival', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: RIVAL, blueprintType: 'Actor' }, expected: 'success' },
  variable(RIVAL, 'Coins', 'Int', '0'),
  { scenario: 'ERROR: another SaveGame on the hero\'s slot', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG_RIVAL, ownerPath: RIVAL, slotName: `Hero_${ts}`, fields: [{ name: 'Coins' }] },
    expected: 'error|SLOT_IN_USE', timeoutMs: 120000 },
  { scenario: 'ERROR: the refused SaveGame was not made', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: SG_RIVAL }, expected: 'success',
    assertions: [{ path: `${R}.exists`, equals: false, label: 'nothing created' }] },
  // A settings screen that writes the hero's SaveGame into its own slot with the engine's Async Save Game to Slot node:
  // that slot is taken as well.
  { scenario: 'Setup: a settings screen', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: SETTINGS, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: it saves with Async Save Game to Slot', toolName: 'manage_blueprint', arguments: { action: 'build_graph', blueprintPath: SETTINGS, graphName: 'EventGraph', operations: [
    { edit: 'create_node', id: 'begin', nodeType: 'Event', eventName: 'BeginPlay' },
    { edit: 'create_node', id: 'make', nodeType: 'CallFunction', memberName: 'CreateSaveGameObject', memberClass: 'GameplayStatics', pinDefaults: { SaveGameClass: `${SG}.SG_Hero_C` } },
    { edit: 'create_node', id: 'save', menuId: 'SaveGame|AsyncSaveGametoSlot', pinDefaults: { SlotName: `Settings_${ts}`, UserIndex: 0 } },
    { edit: 'connect_pins', from: '$begin.then', to: '$save.execute' },
    { edit: 'connect_pins', from: '$make.ReturnValue', to: '$save.SaveGameObject' },
  ] }, expected: 'success' },
  { scenario: 'ERROR: another SaveGame on a slot an Async save node writes', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG_RIVAL, ownerPath: RIVAL, slotName: `Settings_${ts}`, fields: [{ name: 'Coins' }] },
    expected: 'error|SLOT_IN_USE', timeoutMs: 120000, assertions: [
      { path: 'structuredContent.errorCode', equals: 'SLOT_IN_USE', label: 'SLOT_IN_USE' },
      { path: 'structuredContent.message', includes: 'BP_Settings saves it with', label: 'names the settings screen' },
    ] },
  // Kept as a Play test: the placed hero loads on BeginPlay and saves on EndPlay, so in the running game it holds what
  // it was placed with: the first run finds no slot and writes one, the next loads it back through MigrateSave.
  { scenario: 'Setup: place the hero', toolName: 'control_actor', arguments: { action: 'spawn', classPath: HERO, actorName: `MCP_SaveHero_${ts}`, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: its gold', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_SaveHero_${ts}`, propertyName: 'Gold', value: 'Hoard' }, expected: 'success' },
  { scenario: 'Setup: its score', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_SaveHero_${ts}`, propertyName: 'ScoreReal', value: 42.5 }, expected: 'success' },
  { scenario: 'Setup: its level', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_SaveHero_${ts}`, propertyName: 'Level', value: 3 }, expected: 'success' },
  { scenario: 'COMPILE: loading and saving in play, kept as a Play test', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, ownerPath: HERO, slotName: `Hero_${ts}`, fields: V2, autoLoad: true, autoSave: true, keepPlayTest: true, playTestHoldSeconds: 5 },
    expected: 'success', timeoutMs: 120000, captureResult: { key: 'saveTest', fromField: 'result.playTest.id' }, assertions: [
      { path: `${R}.version`, equals: 2, label: 'still 2' },
      { path: `${R}.playTest.kept`, equals: true, label: 'kept' },
      { path: `${R}.playTest.holdSeconds`, equals: 5, label: 'held 5 s, as playTestHoldSeconds asks' },
      { path: `${R}.playTest.expect`, length: 3, label: 'gold, score and level (a vector is not compared)' },
    ] },
  { scenario: 'RUN: no slot yet, the hero keeps its values and saves them', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:saveTest}'], holdSeconds: 1 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'RUN: again, they load back from the slot', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:saveTest}'], holdSeconds: 1 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Setup: the slot changed on disk', toolName: 'system_control', arguments: { action: 'edit_save_game', slotName: `Hero_${ts}`, properties: { Level: 9 } }, expected: 'success' },
  { scenario: 'RUN: the kept test sees the level loaded from it', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:saveTest}'], holdSeconds: 1 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.results.0.message`, includes: 'Level', label: 'on the level' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:saveTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the slot', toolName: 'system_control', arguments: { action: 'edit_save_game', slotName: `Hero_${ts}`, deleteSlot: true }, expected: 'success' },
  { scenario: 'ERROR: an old name back as a new field', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, ownerPath: HERO,
    fields: [{ name: 'Gold' }, { name: 'Score', source: 'ScoreReal' }, { name: 'Coins', source: 'Level' }] }, expected: 'error|SCHEMA_CONFLICT' },
  { scenario: 'ERROR: a string into a number in place', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, ownerPath: HERO,
    fields: [{ name: 'Gold', source: 'Level' }, { name: 'Score', source: 'ScoreReal' }] }, expected: 'error|SCHEMA_CONFLICT' },
  { scenario: 'ERROR: a default changed under old saves', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, ownerPath: HERO,
    fields: [{ name: 'Gold' }, { name: 'Score', source: 'ScoreReal' }, { name: 'Spawn' }, { name: 'Level', default: '5' }] }, expected: 'error|SCHEMA_CONFLICT' },
  { scenario: 'ERROR: a source the owner lacks', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, ownerPath: HERO, fields: [{ name: 'Gold', source: 'Nope' }] }, expected: 'error|OWNER_MISMATCH' },
  { scenario: 'ERROR: a type the owner does not have', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, ownerPath: HERO, fields: [{ name: 'Gold', type: 'Int' }] }, expected: 'error|OWNER_MISMATCH' },
  { scenario: 'ERROR: autoLoad without an owner', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG, fields: [{ name: 'Gold', type: 'String' }], autoLoad: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Setup: a game instance', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: GAME, parentClass: '/Script/Engine.GameInstance' }, expected: 'success' },
  variable(GAME, 'BestTime', 'Double', '0'),
  { scenario: 'COMPILE: a game instance loads on Init and saves on Shutdown', toolName: 'system_control', arguments: { action: 'compile_save_system', saveGamePath: SG_GAME, ownerPath: GAME, fields: [{ name: 'BestTime' }],
    autoLoad: true, autoSave: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    { path: `${R}.ownerReport.hooks`, length: 2, label: 'two hooks' },
    { path: `${R}.ownerReport.hooks.0.event`, equals: 'Init', label: 'Init loads' },
    { path: `${R}.ownerReport.hooks.1.event`, equals: 'Shutdown', label: 'Shutdown saves' },
  ] },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-save-system', testCases);

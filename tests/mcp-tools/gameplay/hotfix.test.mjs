#!/usr/bin/env node
/**
 * LiveOps hotfix integration tests: a weapon data table's row hotfixed by RowUpdate is checked as the hotfix manager
 * would apply it (its row, column and value), cvars held by the console or read-only are found, a Game class hotfixed
 * in the Engine file is found; make_hotfix writes a Game file for a table change and a project setting, applies it to
 * the session, and the row and setting read back changed; a hotfix with a problem is not written.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/HotfixTest_${ts}`;
const DT = `${DIR}/DT_Guns`;
const R = 'structuredContent.result';
const SETTINGS = '/Script/EngineSettings.GeneralProjectSettings';
const verify = (scenario, content, assertions, file) => ({ scenario, toolName: 'manage_networking', arguments: { action: 'verify_hotfix', content, ...(file ? { file } : {}) }, expected: 'success', assertions });
const row = (r, column, value) => `+DataTable=${DT};RowUpdate;${r};${column};${value}`;

const testCases = [
  { scenario: 'Setup: a gun row struct', toolName: 'manage_asset', arguments: { action: 'create_row_struct', rowStructPath: `${DIR}/S_Gun`, members: [{ memberName: 'Damage', memberType: 'Int' }, { memberName: 'Label', memberType: 'String' }], save: true }, expected: 'success' },
  { scenario: 'Setup: a gun table', toolName: 'manage_asset', arguments: { action: 'create_data_table', dataTablePath: DT, rowStructPath: `${DIR}/S_Gun`, save: true }, expected: 'success' },
  { scenario: 'Setup: a rifle', toolName: 'manage_asset', arguments: { action: 'add_data_table_row', dataTablePath: DT, rowName: 'Rifle', rowData: { Damage: 20, Label: 'Old' }, save: true }, expected: 'success' },
  verify('VERIFY: a rifle damage and label hotfix', `[AssetHotfix]\n${row('Rifle', 'Damage', 32)}\n${row('Rifle', 'Label', 'New')}\n`, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.rows`, equals: 2, label: 'two rows checked' },
    { path: `${R}.branch`, equals: 'Game', label: 'the Game branch' }]),
  verify('VERIFY: a missing row and column, and a damage that is no number', `[AssetHotfix]\n${row('Pistol', 'Damage', 5)}\n${row('Rifle', 'Recoil', 1)}\n${row('Rifle', 'Damage', 'lots')}\n`, [
    { path: `${R}.problems`, includesObject: { check: 'row_not_found', count: 1 }, label: 'row_not_found' },
    { path: `${R}.problems`, includesObject: { check: 'column_not_found', count: 1 }, label: 'column_not_found' },
    { path: `${R}.problems`, includesObject: { check: 'bad_value', count: 1 }, label: 'bad_value' }]),
  verify('VERIFY: [AssetHotfix] read from the Game file only', `[AssetHotfix]\n${row('Rifle', 'Damage', 32)}\n`, [
    { path: `${R}.problems`, includesObject: { check: 'asset_hotfix_not_game' }, label: 'asset_hotfix_not_game' }], 'DefaultEngine.ini'),
  { scenario: 'Setup: the console holds the screen percentage', toolName: 'control_editor', arguments: { action: 'console_command', command: 'r.ScreenPercentage 75' }, expected: 'success' },
  verify('VERIFY: cvars a hotfix cannot move', '[ConsoleVariables]\nr.ScreenPercentage=90\nr.ForwardShading=1\nx.NoSuchCvar=1\n', [
    { path: `${R}.problems`, includesObject: { check: 'cvar_outranked' }, label: 'held by the console' },
    { path: `${R}.problems`, includesObject: { check: 'cvar_read_only' }, label: 'read-only' },
    { path: `${R}.problems`, includesObject: { check: 'unknown_cvar' }, label: 'unknown' }], 'DefaultEngine.ini'),
  verify('VERIFY: a Game class in the Engine file, and a key it lacks', `[${SETTINGS}]\nProjectVersion=2.0\n`, [
    { path: `${R}.problems`, includesObject: { check: 'wrong_file' }, label: 'wrong_file' }], 'DefaultEngine.ini'),
  verify('VERIFY: a project setting in the Game file', `[${SETTINGS}]\nProjectVersion=2.0\nNoSuchKey=1\n`, [
    { path: `${R}.problems`, includesObject: { check: 'unknown_property', count: 1 }, label: 'only the missing key' },
    { path: `${R}.settings`, equals: 2, label: 'two keys checked' }]),
  { scenario: 'CREATE: a rifle buff and a version bump, applied', toolName: 'manage_networking', arguments: { action: 'make_hotfix', changes: [{ asset: DT, row: 'Rifle', column: 'Damage', value: '32' }, { class: SETTINGS, property: 'ProjectVersion', value: '9.9.9' }], apply: true }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.files`, length: 1, label: 'one Game file' },
    { path: `${R}.files.0.file`, equals: 'DefaultGame.ini', label: 'DefaultGame.ini' },
    { path: `${R}.written`, length: 1, label: 'written' },
    { path: `${R}.applied`, equals: 2, label: 'both applied' }] },
  { scenario: 'VERIFY: the rifle hits harder in the session', toolName: 'manage_asset', arguments: { action: 'get_data_table_row', dataTablePath: DT, rowName: 'Rifle' }, expected: 'success', assertions: [
    { path: `${R}.rowData.Damage`, equals: 32, label: 'Damage 32' }] },
  { scenario: 'VERIFY: the version reads back', toolName: 'system_control', arguments: { action: 'get_project_settings', category: 'project' }, expected: 'success', assertions: [
    { path: `${R}.settings.ProjectVersion`, equals: '9.9.9', label: 'ProjectVersion 9.9.9' }] },
  { scenario: 'VERIFY: a hotfix with a problem is not written', toolName: 'manage_networking', arguments: { action: 'make_hotfix', changes: [{ asset: DT, row: 'Shotgun', column: 'Damage', value: '9' }] }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.written`, length: 0, label: 'nothing written' },
    { path: `${R}.files.0.problems`, includesObject: { check: 'row_not_found' }, label: 'row_not_found' }] },
  { scenario: 'ERROR: a file outside the project', toolName: 'manage_networking', arguments: { action: 'verify_hotfix', path: '/etc/hosts' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CREATE: a cvar hotfix in a folder of its own', toolName: 'manage_networking', arguments: { action: 'make_hotfix', changes: [{ cvar: 'r.Tonemapper.Sharpen', value: '0.5' }], outputDir: `Saved/HotfixTest_${ts}` }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.files.0.file`, equals: 'DefaultEngine.ini', label: 'DefaultEngine.ini' },
    { path: `${R}.written.0`, includes: `Saved/HotfixTest_${ts}/DefaultEngine.ini`, label: 'in the folder asked' },
    { path: `${R}.applied`, equals: 0, label: 'not applied' }] },
  { scenario: 'VERIFY: the written file reads back by its project path', toolName: 'manage_networking', arguments: { action: 'verify_hotfix', path: `Saved/HotfixTest_${ts}/DefaultEngine.ini` }, expected: 'success', assertions: [
    { path: `${R}.branch`, equals: 'Engine', label: 'Engine branch' },
    { path: `${R}.cvars`, equals: 1, label: 'one cvar' }] },
  { scenario: 'ERROR: an output folder outside the project', toolName: 'manage_networking', arguments: { action: 'make_hotfix', changes: [{ cvar: 'r.ScreenPercentage', value: '90' }], outputDir: '/tmp/hotfix' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no changes', toolName: 'manage_networking', arguments: { action: 'make_hotfix', changes: [] }, expected: 'error' },
  { scenario: 'Cleanup: the version back', toolName: 'manage_networking', arguments: { action: 'make_hotfix', changes: [{ class: SETTINGS, property: 'ProjectVersion', value: '1.0.0.0' }], apply: true }, expected: 'success' },
  { scenario: 'Cleanup: the screen percentage back', toolName: 'control_editor', arguments: { action: 'console_command', command: 'r.ScreenPercentage 0' }, expected: 'success' },
  { scenario: 'Cleanup: the table folder', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('hotfix', testCases);

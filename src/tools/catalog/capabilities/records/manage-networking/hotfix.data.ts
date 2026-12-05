/**
 * LiveOps hotfix records (2 actions), answered by the EngineWireOnline domain pack
 * (plugins/EngineWire/Source/EngineWireOnline/Private/LiveOps/): verify_hotfix, make_hotfix.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const T = 'manage_networking' as const;
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const STRINGS = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const num = (description: string): JsonObject => ({ type: 'number', description });
const str = (description: string): JsonObject => ({ type: 'string', description });

const PROBLEMS = 'unknown_class, not_config_class, wrong_file, unknown_property, not_config_property, bad_value, unknown_cvar, cvar_read_only, cvar_outranked, bad_line, asset_not_found, row_not_found, column_not_found, asset_hotfix_not_game';
const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: every line changes what it names when the hotfix arrives.' },
  problems: ROWS(`Each problem: check (${PROBLEMS}), count, text, at (line, section, key).`),
  notes: ROWS('Worth knowing: plugin_file, unchecked_section, per_object_config; check, count, text, at.'),
  file: str('The hotfix file name.'),
  branch: str('The config branch it layers onto (Game, Engine ...).'),
  settings: num('Config keys checked.'),
  cvars: num('Console variables checked.'),
  rows: num('[AssetHotfix] lines checked.'),
};

export const HOTFIX_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: T, action: 'verify_hotfix', domain: 'networking', family: 'audit',
    topics: ['check hotfix ini', 'liveops hotfix', 'remote config check', 'title storage ini', 'assethotfix datatable rowupdate', 'hotfix console variable'],
    summary: 'Check a LiveOps hotfix ini (content, or path to a file in the project) as the engine\'s hotfix manager (UOnlineHotfixManager) applies it, changing nothing. The file name says the config branch (DefaultGame.ini, WindowsEngine.ini; another name is kept for a game feature plugin). Config sections are checked against their class (loaded, a config class reading this branch), each key against a config property, each value against its type; [ConsoleVariables] against the console variables (present, not read-only, not held above hotfix priority); [AssetHotfix] (Game only) lines +DataTable/+CurveTable/+CurveFloat=<path>;RowUpdate;<row>;<column>;<value> (AddRow, TableUpdate, CurveUpdate with JSON) against the table: loads, has the row and column, takes the value as the hotfix manager does (numbers must be plain numbers). Each finding names its line.',
    whenToUse: ['Before pushing a hotfix or remote config file to title storage: will each line change what it names in the live game.'],
    whenNotToUse: ['Writing one from the changes wanted (make_hotfix); the project\'s own settings (system_control set_project_setting).'],
    inputProps: { content: str('The hotfix ini text.'), path: str('A hotfix file in the project (relative to the project folder, or absolute), instead of content.'), file: str('The file name the hotfix is served as (default DefaultGame.ini, or path\'s name).') },
    required: [],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', costLatency: 'interactive',
    exampleInput: { action: 'verify_hotfix', file: 'DefaultGame.ini', content: '[AssetHotfix]\n+DataTable=/Game/Data/DT_Weapons;RowUpdate;Rifle;Damage;32\n' },
    exampleOutput: { success: true, message: 'Hotfix DefaultGame.ini checked (Game: 0 settings, 0 cvars, 1 rows): ok.', verdict: 'ok', branch: 'Game', rows: 1 },
  }),
  buildCoreRecord({
    parentTool: T, action: 'make_hotfix', domain: 'networking', family: 'config',
    topics: ['make hotfix', 'write liveops hotfix', 'hotfix data table value', 'remote config cvar', 'apply hotfix in editor'],
    summary: 'Write LiveOps hotfix files from the changes wanted: {class, property, value, op (set, add, remove)} goes to the file of the branch the class reads (Default<Name>.ini), {cvar, value} to [ConsoleVariables] in DefaultEngine.ini, {asset, row, column, value} to [AssetHotfix] RowUpdate in DefaultGame.ini (a curve\'s column is the key time). Each file is checked by verify_hotfix\'s rules and written to outputDir (default Saved/Hotfix; always inside the project\'s Saved folder, so never over the project\'s own config) only when every file is ok, all or none; apply then applies them to this editor session as the hotfix manager would (config reloaded on every object of the class, cvars at hotfix priority, rows and curve keys edited with their change events; nothing saved), so their effect can be tried in Play. Answers verdict, files [{file, content, path, verdict, problems ...}], written and applied.',
    whenToUse: ['A balance change, remote config value or cvar must reach a live game by hotfix, and be tried first.'],
    whenNotToUse: ['Checking a hotfix someone wrote (verify_hotfix); changing the project itself (set_project_setting, the table tools).'],
    inputProps: {
      changes: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each change: {class, property, value, op} or {cvar, value} or {asset, row, column, value}.' },
      apply: { type: 'boolean', description: 'Also apply the files to this editor session (default false).' },
      outputDir: str('Folder inside the project\'s Saved folder to write the files to, relative to the project folder or absolute (default Saved/Hotfix).'),
    },
    required: ['changes'],
    outputProps: { verdict: CHECKS.verdict, files: ROWS('Each file: file, branch, content, path when written, verdict, problems, notes.'), written: STRINGS('Files written.'), applied: num('Changes applied to this session.') },
    outputRequired: ['verdict', 'files'],
    effect: 'write', costLatency: 'interactive', editorStates: ['edit', 'pie'],
    exampleInput: { action: 'make_hotfix', changes: [{ asset: '/Game/Data/DT_Weapons', row: 'Rifle', column: 'Damage', value: '32' }, { cvar: 'r.ScreenPercentage', value: '90' }], apply: true },
    exampleOutput: { success: true, message: 'Hotfix written (2 files, 2 changes applied to this session).', verdict: 'ok', files: [{ file: 'DefaultGame.ini', verdict: 'ok', content: '[AssetHotfix]\n+DataTable=/Game/Data/DT_Weapons;RowUpdate;Rifle;Damage;32\n' }], written: ['/Project/Saved/Hotfix/DefaultGame.ini'], applied: 2 },
  }),
];

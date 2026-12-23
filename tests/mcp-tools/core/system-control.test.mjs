#!/usr/bin/env node
/**
 * system_control Tool Integration Tests
 * Covers all 24 actions with proper setup/teardown sequencing.
 */

import { runToolTests } from '../../test-runner.mjs';

const TEST_FOLDER = '/Game/MCPTest/SystemControl';
const WIDGET_NAME = 'WBP_SystemControl_Test';
const WIDGET_PATH = `${TEST_FOLDER}/${WIDGET_NAME}`;
const VALIDATION_MATERIAL = `${TEST_FOLDER}/M_SystemControlValidation`;
const SAVE_BP_PATH = `${TEST_FOLDER}/BP_SuiteSave`;
const SAVE_CLASS = `${SAVE_BP_PATH}.BP_SuiteSave_C`;
const PYTHON_TEST_ID = Date.now();
const USAGE_ACTOR = `UsageProbe_${PYTHON_TEST_ID}`;
const PYTHON_FILE_RELATIVE = `Saved/MCPTests/system-control-${PYTHON_TEST_ID}.py`;
const PYTHON_HELPER_RELATIVE = `Saved/MCPTests/system-control-${PYTHON_TEST_ID}-helper.txt`;
const PYTHON_FILE_LITERAL = JSON.stringify(PYTHON_FILE_RELATIVE);
const PYTHON_HELPER_LITERAL = JSON.stringify(PYTHON_HELPER_RELATIVE);
const PROJECT_SETTING_SECTION = '/Script/Engine.Engine';
const PROJECT_SETTING_KEY = `McpSystemControlSmoke_${Date.now()}`;
const TRACE_TEST_ID = Date.now();
const OPTIONAL_SOUND = '/Engine/VREditor/Sounds/VR_click1.VR_click1';
// The platform this editor runs on, which is the one it builds and packages for without a cross-compiler or a remote Mac.
const PLATFORM = process.platform === 'win32' ? 'Win64' : process.platform === 'darwin' ? 'Mac' : 'Linux';
// A saved level of the suite's own to package, outside TEST_FOLDER (which is deleted while the level is open).
const PACKAGE_LEVEL = `/Game/MCPTest/Levels/L_SystemPackage_${PYTHON_TEST_ID}`;
const ASSET_MANAGER = '/Script/Engine.AssetManagerSettings';
// The engine's two scan rules (BaseGame.ini) and the one the GameFeatures plugin needs to cook (its editor module offers
// to add it): with that plugin on and no rule for GameFeatureData, the cook fails on the error it logs.
const SCAN_WITH_GAME_FEATURES = '((PrimaryAssetType="Map",AssetBaseClass="/Script/Engine.World",bHasBlueprintClasses=False,bIsEditorOnly=True,Directories=((Path="/Game/Maps")),Rules=(Priority=-1,ChunkId=-1,bApplyRecursively=True)),'
  + '(PrimaryAssetType="PrimaryAssetLabel",AssetBaseClass="/Script/Engine.PrimaryAssetLabel",bHasBlueprintClasses=False,bIsEditorOnly=True,Directories=((Path="/Game")),Rules=(Priority=-1,ChunkId=-1,bApplyRecursively=True)),'
  + '(PrimaryAssetType="GameFeatureData",AssetBaseClass="/Script/GameFeatures.GameFeatureData",bHasBlueprintClasses=False,bIsEditorOnly=False,Rules=(Priority=-1,ChunkId=-1,bApplyRecursively=True,CookRule=AlwaysCook)))';
const TRACE_CAPTURE_FILE = `MCPTests/insights-capture-${TRACE_TEST_ID}.utrace`;
const TRACE_START_FILE = `MCPTests/insights-start-${TRACE_TEST_ID}.utrace`;
const TRACE_SNAPSHOT_FILE = `MCPTests/insights-snapshot-${TRACE_TEST_ID}.utrace`;
const PROJECT_SETTING_SECTION_LITERAL = JSON.stringify(PROJECT_SETTING_SECTION);
const PROJECT_SETTING_KEY_LITERAL = JSON.stringify(PROJECT_SETTING_KEY);
const CREATE_PYTHON_FILE_CODE = `
import os
import unreal
path = os.path.join(unreal.Paths.project_dir(), ${PYTHON_FILE_LITERAL})
helper_path = os.path.join(unreal.Paths.project_dir(), ${PYTHON_HELPER_LITERAL})
os.makedirs(os.path.dirname(path), exist_ok=True)
with open(helper_path, 'w', encoding='utf-8') as f:
    f.write('sibling-file-ok')
with open(path, 'w', encoding='utf-8') as f:
    f.write('import os\\n')
    f.write('helper_path = os.path.join(os.path.dirname(__file__), os.path.basename(${PYTHON_HELPER_LITERAL}))\\n')
    f.write('with open(helper_path, "r", encoding="utf-8") as helper:\\n')
    f.write('    print("system-control-file-ok:" + helper.read())\\n')
print("system-control-file-created")
`.trim();
const DELETE_PYTHON_FILE_CODE = `
import os
import unreal
path = os.path.join(unreal.Paths.project_dir(), ${PYTHON_FILE_LITERAL})
helper_path = os.path.join(unreal.Paths.project_dir(), ${PYTHON_HELPER_LITERAL})
if os.path.exists(path):
    os.remove(path)
if os.path.exists(helper_path):
    os.remove(helper_path)
print("system-control-file-cleaned")
`.trim();
const CLEANUP_PROJECT_SETTING_CODE = `
import os
import unreal
section = ${PROJECT_SETTING_SECTION_LITERAL}
key = ${PROJECT_SETTING_KEY_LITERAL}
config_path = os.path.join(unreal.Paths.project_config_dir(), 'DefaultEngine.ini')
if os.path.exists(config_path):
    with open(config_path, 'r', encoding='utf-8') as f:
        lines = f.readlines()
    kept = []
    in_target_section = False
    section_header = f'[{section}]'
    for line in lines:
        stripped = line.strip()
        if stripped.startswith('[') and stripped.endswith(']'):
            in_target_section = stripped == section_header
        if in_target_section and stripped.split('=', 1)[0].strip() == key:
            continue
        kept.append(line)
    with open(config_path, 'w', encoding='utf-8') as f:
        f.writelines(kept)
print("system-control-setting-cleaned")
`.trim();

const testCases = [
  // === SETUP ===
  { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
  { scenario: 'Setup: create validation material', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_SystemControlValidation', path: TEST_FOLDER }, expected: 'success|already exists' },

  // === ACTION ===
  // system_control.restart_editor is an alias of control_editor's (the name callers invent for it): validateOnly only lists.
  { scenario: 'INFO: restart_editor under system_control (an alias) lists the unsaved packages', toolName: 'system_control', arguments: { action: 'restart_editor', validateOnly: true }, consent: { capability: 'control_editor.restart_editor', acknowledge: 'explicit' }, expected: 'success' },
  // get_plugin_info reads one plugin's descriptor with what it needs and what needs it.
  { scenario: 'INFO: get_plugin_info reads a plugin and the plugins that need it', toolName: 'system_control', arguments: { action: 'get_plugin_info', pluginName: 'PythonScriptPlugin' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.pluginName', equals: 'PythonScriptPlugin', label: 'the plugin asked for' },
    { path: 'structuredContent.result.type', equals: 'engine', label: 'installed with the engine' },
    { path: 'structuredContent.result.dependents', includes: 'EngineWire', label: 'this bridge needs it' },
  ] },
  { scenario: 'INFO: get_plugin_info finds the plugin an asset path belongs to', toolName: 'system_control', arguments: { action: 'get_plugin_info', assetPath: '/Niagara/DefaultAssets' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.pluginName', equals: 'Niagara', label: 'the plugin mounting /Niagara/' },
  ] },
  { scenario: 'ERROR: get_plugin_info on project content', toolName: 'system_control', arguments: { action: 'get_plugin_info', assetPath: '/Game/Maps' }, expected: 'error|PLUGIN_NOT_FOUND' },
  { scenario: 'ERROR: get_plugin_info on a plugin nobody installed', toolName: 'system_control', arguments: { action: 'get_plugin_info', pluginName: 'NoSuchPluginAnywhere' }, expected: 'error|PLUGIN_NOT_FOUND' },
  // The engine turns on every plugin a loading plugin lists, whatever the project file says, so a disable that would not
  // hold is refused with what keeps the plugin on, and nothing is written: enabling it again then has nothing to change.
  // It is enabled first, so the project file loads it whatever it said before the run.
  { scenario: 'SETUP: enable_plugin on a plugin EngineWire lists', toolName: 'system_control', arguments: { action: 'enable_plugin', pluginName: 'OnlineSubsystem' }, expected: 'success' },
  { scenario: 'ERROR: disable_plugin on a plugin EngineWire lists', toolName: 'system_control', arguments: { action: 'disable_plugin', pluginName: 'OnlineSubsystem' }, expected: 'error|PLUGIN_STILL_NEEDED', assertions: [
    { path: 'structuredContent.message', includes: 'EngineWire', label: 'names EngineWire as what keeps it on' },
  ] },
  { scenario: 'INFO: the refused disable wrote nothing', toolName: 'system_control', arguments: { action: 'enable_plugin', pluginName: 'OnlineSubsystem' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.changed', equals: false, label: 'the project file already loads it' },
    { path: 'structuredContent.result.restartRequired', equals: false, label: 'no restart needed' },
  ] },
  // create_plugin makes a content-only plugin and enables it; remove_plugin deletes one that no longer loads (after
  // disable_plugin and an editor restart), so the first case clears the scratch plugin an earlier run left disabled.
  { scenario: 'CLEANUP: remove_plugin clears the scratch plugin an earlier run left', toolName: 'system_control', arguments: { action: 'remove_plugin', pluginName: 'McpScratchPlugin' }, expected: 'success|not found' },
  { scenario: 'CREATE: create_plugin makes a content-only plugin and enables it', toolName: 'system_control', arguments: { action: 'create_plugin', pluginName: 'McpScratchPlugin', friendlyName: 'MCP Scratch Plugin', description: 'Made by the integration tests.', category: 'Testing', createdBy: 'EngineWire tests' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.mountedContentPath', equals: '/McpScratchPlugin/', label: 'its content root is mounted' },
    { path: 'structuredContent.result.enabled', equals: true, label: 'enabled in the project' },
  ] },
  { scenario: 'INFO: the new plugin reads back with its descriptor and content', toolName: 'system_control', arguments: { action: 'get_plugin_info', pluginName: 'McpScratchPlugin' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.friendlyName', equals: 'MCP Scratch Plugin', label: 'the descriptor written' },
    { path: 'structuredContent.result.canContainContent', equals: true, label: 'with a Content folder' },
  ] },
  { scenario: 'ERROR: create_plugin on a name that is taken', toolName: 'system_control', arguments: { action: 'create_plugin', pluginName: 'McpScratchPlugin' }, expected: 'error|PLUGIN_EXISTS' },
  { scenario: 'ERROR: create_plugin with a name that is no identifier', toolName: 'system_control', arguments: { action: 'create_plugin', pluginName: '9 bad name' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: remove_plugin on a plugin still loaded', toolName: 'system_control', arguments: { action: 'remove_plugin', pluginName: 'McpScratchPlugin' }, expected: 'error|PLUGIN_LOADED' },
  { scenario: 'ERROR: remove_plugin on an engine plugin', toolName: 'system_control', arguments: { action: 'remove_plugin', pluginName: 'Niagara' }, expected: 'error|PLUGIN_NOT_REMOVABLE' },
  // Turned off and then on again before a restart: the project file is back to what this editor runs, so the second
  // write needs no restart.
  { scenario: 'WRITE: disable_plugin on the scratch plugin waits on a restart', toolName: 'system_control', arguments: { action: 'disable_plugin', pluginName: 'McpScratchPlugin' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.restartRequired', equals: true, label: 'this editor still runs it' },
  ] },
  { scenario: 'WRITE: enable_plugin on it again before the restart', toolName: 'system_control', arguments: { action: 'enable_plugin', pluginName: 'McpScratchPlugin' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.changed', equals: true, label: 'the project file enables it again' },
    { path: 'structuredContent.result.restartRequired', equals: false, label: 'nothing waits on a restart' },
    { path: 'structuredContent.message', notIncludes: 'another plugin needs it', label: 'no other plugin is said to keep it on' },
  ] },
  { scenario: 'CLEANUP: disable_plugin so the next run removes the scratch plugin', toolName: 'system_control', arguments: { action: 'disable_plugin', pluginName: 'McpScratchPlugin' }, expected: 'success' },
  // A game feature plugin needs the GameFeatures plugin, which a new project leaves off: there each game feature call
  // answers GAME_FEATURES_DISABLED. Where it is on, the plugin is made and activated, read back, deactivated, and turned
  // off so the next run removes it, as for the content-only plugin above.
  { scenario: 'CLEANUP: remove_plugin clears the scratch game feature an earlier run left', toolName: 'system_control', arguments: { action: 'remove_plugin', pluginName: 'McpScratchFeature' }, expected: 'success|not found' },
  { scenario: 'CREATE: create_plugin makes a game feature plugin', toolName: 'system_control', arguments: { action: 'create_plugin', pluginName: 'McpScratchFeature', template: 'game_feature' }, expected: { condition: 'success', errorPattern: 'GAME_FEATURES_DISABLED' } },
  { scenario: 'INFO: list_game_features', toolName: 'system_control', arguments: { action: 'list_game_features' }, expected: { condition: 'success', errorPattern: 'GAME_FEATURES_DISABLED' } },
  { scenario: 'ACTION: set_game_feature_active deactivates the scratch game feature', toolName: 'system_control', arguments: { action: 'set_game_feature_active', pluginName: 'McpScratchFeature', active: false }, expected: { condition: 'success', errorPattern: 'GAME_FEATURES_DISABLED' } },
  { scenario: 'CLEANUP: disable_plugin so the next run removes the scratch game feature', toolName: 'system_control', arguments: { action: 'disable_plugin', pluginName: 'McpScratchFeature' }, expected: 'success|not found' },
  { scenario: 'ACTION: profile', toolName: 'system_control', arguments: { action: 'profile', profileType: 'CPU' }, expected: 'success' },
  { scenario: 'ACTION: show_fps', toolName: 'system_control', arguments: { action: 'show_fps', enabled: true }, expected: 'success' },
  // === CONFIG ===
  { scenario: 'CONFIG: set_quality', toolName: 'system_control', arguments: { action: 'set_quality', category: 'ViewDistance', level: 1 }, expected: 'success' },
  { scenario: 'ERROR: set_quality refuses a category no quality group has', toolName: 'system_control', arguments: { action: 'set_quality', category: 'sparkles', level: 1 }, expected: 'error|INVALID_ARGUMENT' },
  // === ACTION ===
  { scenario: 'ACTION: screenshot', toolName: 'system_control', arguments: { action: 'screenshot', filename: 'SystemControl_NullRHI', resolution: '640x360', mode: 'editor_viewport', returnBase64: false, keepFile: true, includeMetadata: true, metadata: { source: 'system-control-suite' } }, expected: 'success' },
  // The game viewport exists only while Play runs: outside it the capture is NO_VIEWPORT, inside it the game's frame.
  { scenario: 'ERROR: game_viewport screenshot with no game running', toolName: 'system_control', arguments: { action: 'screenshot', filename: 'SystemControl_Game', mode: 'game_viewport' }, expected: 'error|NO_VIEWPORT' },
  { scenario: 'Setup: Play for the game viewport', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'OPTIONAL: game_viewport screenshot into a chosen folder', toolName: 'system_control', arguments: { action: 'screenshot', filename: 'SystemControl_Game', mode: 'game_viewport', path: 'Saved/Screenshots', returnBase64: false }, expected: 'success' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'OPTIONAL: screenshot of a named editor window', toolName: 'system_control', arguments: { action: 'screenshot', filename: 'SystemControl_Window', mode: 'full_editor_window', window: '0', resolution: '640x360' }, expected: 'success' },
  // === CONFIG ===
  { scenario: 'CONFIG: set_resolution', toolName: 'system_control', arguments: { action: 'set_resolution', width: 1280, height: 720, windowed: true }, expected: 'success' },
  { scenario: 'CONFIG: set_fullscreen', toolName: 'system_control', arguments: { action: 'set_fullscreen', enabled: false }, expected: 'success' },
  // === ACTION ===
  { scenario: 'ACTION: execute_command', toolName: 'system_control', arguments: { action: 'execute_command', command: 'stat unit' }, expected: 'success' },
  { scenario: 'ACTION: console_command', toolName: 'system_control', arguments: { action: 'console_command', command: 'stat fps' }, expected: 'success' },
  // log list prints a line for each log category in any editor; au.DumpActiveSounds prints its count only with an audio device.
  { scenario: 'ACTION: console_command filter keeps only the lines holding it, case ignored, and counts the rest', toolName: 'system_control', arguments: { action: 'console_command', command: 'log list', filter: 'logtemp' }, expected: 'success', assertions: [{ path: 'structuredContent.result.output', includes: 'LogTemp', label: 'the LogTemp line is kept' }, { path: 'structuredContent.result.output', includes: 'lines without "logtemp" left out', label: 'the other lines are counted' }] },
  // The project's own game target (named after the project, as the editor's New C++ Class makes it), built for this
  // editor's platform. The editor target is left alone: the editor runs from its binaries.
  { scenario: 'Setup: the project\'s name', toolName: 'inspect', arguments: { action: 'get_project_settings' }, expected: 'success', captureResult: { key: 'projectName', fromField: 'result.projectName' } },
  { scenario: 'ACTION: run_ubt', toolName: 'system_control', arguments: { action: 'run_ubt', target: '${captured:projectName}', platform: PLATFORM, configuration: 'Development', arguments: '-NoHotReload' }, expected: 'success', timeoutMs: 1800000 },
  // executableName names the game target; a name that is not an identifier is refused before anything is written or built.
  { scenario: 'ERROR: package_project refuses an executableName that is not a name', toolName: 'system_control', arguments: { action: 'package_project', platform: 'Win64', configuration: 'Shipping', executableName: 'my game!' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'READ: package_status', toolName: 'system_control', arguments: { action: 'package_status', jobId: '00000000-0000-0000-0000-000000000000' }, expected: 'error|JOB_NOT_FOUND' },
  // remove_build_output takes only build output: never the project's content, Saved itself or the editor's state in it.
  { scenario: 'ERROR: remove_build_output refuses the project content', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: 'Content' }, expected: 'error|NOT_BUILD_OUTPUT' },
  { scenario: 'ERROR: remove_build_output refuses Saved itself', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: 'Saved' }, expected: 'error|NOT_BUILD_OUTPUT' },
  { scenario: 'ERROR: remove_build_output refuses the editor config', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: 'Saved/Config' }, expected: 'error|NOT_BUILD_OUTPUT' },
  { scenario: 'ERROR: remove_build_output refuses a way out of Saved', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: 'Saved/../Content' }, expected: 'error|NOT_BUILD_OUTPUT' },
  { scenario: 'ERROR: remove_build_output needs a folder', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: '' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'DELETE: remove_build_output on a folder that is not there', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: `Saved/MCPTests/SystemControl-${PYTHON_TEST_ID}/Nothing` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.removed', equals: false, label: 'nothing was there' }] },
  { scenario: 'ACTION: launch_build refuses a build outside the project', toolName: 'system_control', arguments: { action: 'launch_build', archiveDirectory: 'C:/Windows', seconds: 5, windowed: false }, expected: 'error|INVALID_ARGUMENT' },
  // map goes on the game's command line, so anything but a level path or name is refused before a build is looked up.
  { scenario: 'ERROR: launch_build refuses a map that is not a level name', toolName: 'system_control', arguments: { action: 'launch_build', map: 'L_Main -ExecCmds=quit' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ACTION: subscribe', toolName: 'system_control', arguments: { action: 'subscribe' }, expected: 'success' },
  { scenario: 'ACTION: unsubscribe', toolName: 'system_control', arguments: { action: 'unsubscribe' }, expected: 'success' },
  { scenario: 'READ: read_log newest lines', toolName: 'system_control', arguments: { action: 'read_log', lines: 20 }, expected: 'success' },
  { scenario: 'READ: read_log warnings in one category', toolName: 'system_control', arguments: { action: 'read_log', lines: 50, minVerbosity: 'warning', category: 'LogTemp', filter: 'mcp' }, expected: 'success' },
  { scenario: 'READ: read_log the Live Coding console log', toolName: 'system_control', arguments: { action: 'read_log', source: 'livecoding', lines: 20, filter: 'error' }, expected: 'success' },
  { scenario: 'READ: read_log the last build log for compiler errors', toolName: 'system_control', arguments: { action: 'read_log', source: 'build', lines: 20, filter: 'error' }, expected: 'success' },
  { scenario: 'READ: read_log refuses category on a log file source', toolName: 'system_control', arguments: { action: 'read_log', source: 'build', category: 'LogTemp' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'READ: read_log the previous editor run', toolName: 'system_control', arguments: { action: 'read_log', source: 'previous', lines: 20 }, expected: 'success|not found' },
  { scenario: 'READ: read_log two editor runs back', toolName: 'system_control', arguments: { action: 'read_log', source: 'previous', runsBack: 2, lines: 20 }, expected: 'success|not found' },
  // The suite's own screenshots are MCP output files: list them, then remove
  // them through the tool instead of leaving them in Saved/Screenshots.
  { scenario: 'READ: list_output_files', toolName: 'system_control', arguments: { action: 'list_output_files' }, expected: 'success' },
  { scenario: 'READ: list_output_files one page of screenshots', toolName: 'system_control', arguments: { action: 'list_output_files', root: 'Saved/Screenshots', extension: 'png', limit: 5, offset: 0 }, expected: 'success', assertions: [{ path: 'structuredContent.result.returned', gte: 0 }] },
  // A picture the MCP saved is handed back as an image, by the path its reply named; a text file as text.
  { scenario: 'Setup: a thumbnail sheet saved as a file', toolName: 'manage_asset', arguments: { action: 'thumbnail_sheet', folder: TEST_FOLDER, uncaptionedOnly: false, keepFile: true }, expected: 'success', captureResult: { key: 'sheetFile', fromField: 'result.file' } },
  { scenario: 'READ: read_output_file hands the sheet back as it was saved', toolName: 'system_control', arguments: { action: 'read_output_file', path: '${captured:sheetFile}' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.kind', equals: 'picture', label: 'a picture' },
    { path: 'structuredContent.result.asSaved', equals: true, label: 'the file itself' },
    { path: 'structuredContent.result.mimeType', equals: 'image/png', label: 'as a PNG image' },
  ] },
  { scenario: 'READ: read_output_file fits the sheet inside a smaller box', toolName: 'system_control', arguments: { action: 'read_output_file', path: '${captured:sheetFile}', resolution: '64x64' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.width', lte: 64, label: 'no wider than the box' },
    { path: 'structuredContent.result.asSaved', equals: false, label: 'fitted, not the file' },
  ] },
  { scenario: 'READ: read_output_file reads a text file a page at a time', toolName: 'system_control', arguments: { action: 'read_output_file', path: 'Saved/EngineWire/Ledger/head.json', offset: 0, maxChars: 10 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.kind', equals: 'text', label: 'text' },
    { path: 'structuredContent.result.returned', equals: 10, label: 'the characters asked for' },
    { path: 'structuredContent.result.nextOffset', equals: 10, label: 'and where the next page starts' },
  ] },
  { scenario: 'ERROR: read_output_file refuses a project file', toolName: 'system_control', arguments: { action: 'read_output_file', path: 'Config/DefaultGame.ini' }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', equals: 'PATH_OUTSIDE_OUTPUT_ROOTS', label: 'only what the MCP writes' }] },
  { scenario: 'ERROR: read_output_file refuses a path that climbs out', toolName: 'system_control', arguments: { action: 'read_output_file', path: 'Saved/Screenshots/../../Config/DefaultGame.ini' }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', equals: 'INVALID_ARGUMENT', label: 'no ..' }] },
  { scenario: 'ERROR: read_output_file on a file that is not there', toolName: 'system_control', arguments: { action: 'read_output_file', path: 'Saved/Screenshots/NoSuchFile_MCP.png' }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', equals: 'FILE_NOT_FOUND', label: 'said so' }] },
  { scenario: 'CLEANUP: delete_output_file the sheet by the absolute path its reply named', toolName: 'system_control', arguments: { action: 'delete_output_file', path: '${captured:sheetFile}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.deleted', equals: true }] },
  // An editor that does not render took no viewport screenshot (NO_RENDERER above), so there may be none to delete.
  { scenario: 'CLEANUP: delete_output_file paths the suite screenshot', toolName: 'system_control', arguments: { action: 'delete_output_file', paths: ['Saved/Screenshots/SystemControl_NullRHI.png'] }, expected: 'success|not found' },
  { scenario: 'CLEANUP: delete_output_file the suite screenshot', toolName: 'system_control', arguments: { action: 'delete_output_file', path: 'Saved/Screenshots/SystemControl_NullRHI.png' }, expected: 'success|not found' },
  { scenario: 'CLEANUP: delete_output_file reports each of several paths', toolName: 'system_control', arguments: { action: 'delete_output_file', paths: ['Saved/Screenshots/SystemControl_NullRHI.png', 'Config/DefaultGame.ini'] }, expected: 'error|PARTIAL_DELETE' },
  { scenario: 'READ: list_output_files reaches the captures folder', toolName: 'system_control', arguments: { action: 'list_output_files', root: 'Saved/Captures', limit: 5 }, expected: 'success', assertions: [{ path: 'structuredContent.result.roots', equals: 'Saved/Captures', label: 'the captures root is searched' }] },
  { scenario: 'CLEANUP: delete_output_file reaches EngineWire\'s own folder', toolName: 'system_control', arguments: { action: 'delete_output_file', path: 'Saved/EngineWire/NoSuchFile_MCP.png' }, expected: 'error|FILE_NOT_FOUND' },
  { scenario: 'READ: list_output_files reaches the exports folder', toolName: 'system_control', arguments: { action: 'list_output_files', root: 'Saved/Exports', limit: 5 }, expected: 'success', assertions: [{ path: 'structuredContent.result.roots', equals: 'Saved/Exports', label: 'the exports root is searched' }] },
  { scenario: 'READ: list_output_files reaches the profiling folder', toolName: 'system_control', arguments: { action: 'list_output_files', root: 'Saved/Profiling', limit: 5 }, expected: 'success', assertions: [{ path: 'structuredContent.result.roots', equals: 'Saved/Profiling', label: 'the profiling root is searched' }] },
  { scenario: 'CLEANUP: delete_output_file reaches the thumbnails folder', toolName: 'system_control', arguments: { action: 'delete_output_file', path: 'Saved/Thumbnails/NoSuchFile_MCP.png' }, expected: 'error|FILE_NOT_FOUND' },
  { scenario: 'CLEANUP: delete_output_file refuses a project file', toolName: 'system_control', arguments: { action: 'delete_output_file', path: 'Config/DefaultGame.ini' }, expected: 'error|PATH_OUTSIDE_OUTPUT_ROOTS' },
  // A save slot round trip on a Blueprint SaveGame the suite makes (SaveGame itself is abstract):
  // create the slot with its defaults, set a value, list and read it, refuse bad edits, then delete it.
  { scenario: 'Setup: create a SaveGame Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_SuiteSave', savePath: TEST_FOLDER, parentClass: '/Script/Engine.SaveGame' }, expected: 'success|already exists' },
  { scenario: 'Setup: give the SaveGame Blueprint a saved Score', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: SAVE_BP_PATH, variableName: 'Score', variableType: 'Integer' }, expected: 'success|already exists' },
  { scenario: 'Setup: give the SaveGame Blueprint a saved map', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: SAVE_BP_PATH, variableName: 'Stock', variableType: 'Map<Name,Integer>' }, expected: 'success|already exists' },
  { scenario: 'Setup: compile the SaveGame Blueprint', toolName: 'manage_blueprint', arguments: { action: 'compile', blueprintPath: SAVE_BP_PATH }, expected: 'success' },
  { scenario: 'CREATE: edit_save_game refuses the abstract SaveGame class', toolName: 'system_control', arguments: { action: 'edit_save_game', slotName: 'McpSuiteSlot', saveGameClass: '/Script/Engine.SaveGame' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CREATE: edit_save_game creates a slot from a SaveGame class', toolName: 'system_control', arguments: { action: 'edit_save_game', slotName: 'McpSuiteSlot', userIndex: 0, saveGameClass: SAVE_CLASS }, expected: 'success', assertions: [{ path: 'structuredContent.result.created', equals: true }] },
  { scenario: 'WRITE: edit_save_game sets a saved value', toolName: 'system_control', arguments: { action: 'edit_save_game', slotName: 'McpSuiteSlot', properties: { Score: 7 } }, expected: 'success', assertions: [{ path: 'structuredContent.result.properties.Score', equals: 7 }] },
  { scenario: 'WRITE: edit_save_game sets a saved map', toolName: 'system_control', arguments: { action: 'edit_save_game', slotName: 'McpSuiteSlot', properties: { Stock: { Apple: 2 } } }, expected: 'success', assertions: [{ path: 'structuredContent.result.properties.Stock.Apple', equals: 2, label: 'the map is written and read back with its value' }] },
  { scenario: 'READ: list_save_games lists the slots', toolName: 'system_control', arguments: { action: 'list_save_games' }, expected: 'success', assertions: [{ path: 'structuredContent.result.count', gte: 1 }] },
  { scenario: 'READ: list_save_games reads one slot', toolName: 'system_control', arguments: { action: 'list_save_games', slotName: 'McpSuiteSlot', userIndex: 0 }, expected: 'success', assertions: [{ path: 'structuredContent.result.saveGameClass', equals: SAVE_CLASS }] },
  { scenario: 'WRITE: edit_save_game refuses a property the slot does not save', toolName: 'system_control', arguments: { action: 'edit_save_game', slotName: 'McpSuiteSlot', properties: { NotSaved: 1 } }, expected: 'error|UNKNOWN_PROPERTY' },
  { scenario: 'WRITE: edit_save_game refuses a slot name that leaves SaveGames', toolName: 'system_control', arguments: { action: 'edit_save_game', slotName: '../Config/McpSuiteSlot', deleteSlot: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'AUDIT: audit_save_games reads the suite\'s SaveGame class and slots', toolName: 'system_control', arguments: { action: 'audit_save_games', path: TEST_FOLDER, checks: ['classes', 'files'] }, expected: 'success', assertions: [{ path: 'structuredContent.result.files', minLength: 1, label: 'the suite slot is read' }] },
  { scenario: 'ERROR: audit_save_games refuses a check it does not have', toolName: 'system_control', arguments: { action: 'audit_save_games', checks: ['cloud'] }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'CLEANUP: edit_save_game deletes the slot', toolName: 'system_control', arguments: { action: 'edit_save_game', slotName: 'McpSuiteSlot', deleteSlot: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.existsAfter', equals: false }] },
  { scenario: 'READ: list_save_games on a deleted slot', toolName: 'system_control', arguments: { action: 'list_save_games', slotName: 'McpSuiteSlot' }, expected: 'error|SAVE_SLOT_NOT_FOUND' },
  // === CREATE ===
  { scenario: 'CREATE: spawn_category', toolName: 'system_control', arguments: { action: 'spawn_category', categoryName: 'AI', enabled: true }, expected: 'success' },
  // A mistyped category was added to the config as a new entry nothing reads, and the call answered enabled.
  { scenario: 'ERROR: spawn_category refuses a category that is not registered', toolName: 'system_control', arguments: { action: 'spawn_category', categoryName: 'NoSuchCategory', enabled: true }, expected: 'error|CATEGORY_NOT_FOUND' },
  // === ACTION ===
  { scenario: 'ACTION: start_session', toolName: 'system_control', arguments: { action: 'start_session', channels: 'cpu' }, expected: 'success' },
  { scenario: 'INFO: get_trace_status', toolName: 'system_control', arguments: { action: 'get_trace_status' }, expected: 'success' },
  // Before UE 5.5 the trace system cannot say whether it paused, so the reply there is pause_requested / resume_requested.
  { scenario: 'ACTION: pause_session', toolName: 'system_control', arguments: { action: 'pause_session' }, expected: { successPattern: 'pause', errorPattern: 'TRACE_PAUSE_FAILED' } },
  { scenario: 'ACTION: resume_session', toolName: 'system_control', arguments: { action: 'resume_session' }, expected: { successPattern: 'resume', errorPattern: 'TRACE_RESUME_FAILED' } },
  { scenario: 'ACTION: write_snapshot', toolName: 'system_control', arguments: { action: 'write_snapshot', snapshotPath: TRACE_SNAPSHOT_FILE, overwrite: true }, expected: 'success' },
  { scenario: 'ACTION: analyze_trace', toolName: 'system_control', arguments: { action: 'analyze_trace', traceFile: TRACE_SNAPSHOT_FILE, hitchMs: 33.3, topTimers: 10 }, expected: 'success', assertions: [{ path: 'structuredContent.result.analysisScope', exists: true, label: 'the reply says how far the trace was read' }] },
  { scenario: 'ACTION: analyze_trace names the counters it was asked for and does not hold', toolName: 'system_control', arguments: { action: 'analyze_trace', traceFile: TRACE_SNAPSHOT_FILE, counters: [`MCP_NoSuchCounter_${TRACE_TEST_ID}`] }, expected: 'success', assertions: [{ path: 'structuredContent.result.counters', length: 0, label: 'no such counter read' }, { path: 'structuredContent.result.countersMissing.0', equals: `MCP_NoSuchCounter_${TRACE_TEST_ID}`, label: 'the counter named as missing' }, { path: 'structuredContent.result.countersInTrace', gte: 0, label: 'the counters the trace holds are counted' }] },
  { scenario: 'ACTION: analyze_crashes groups the project\'s crashes and ensures', toolName: 'system_control', arguments: { action: 'analyze_crashes', logs: true, depth: 3, maxGroups: 10 }, expected: 'success', assertions: [{ path: 'structuredContent.result.crashes', gte: 0, label: 'the crashes are counted' }] },
  { scenario: 'ACTION: send_snapshot', toolName: 'system_control', arguments: { action: 'send_snapshot', host: 'localhost', port: 1981 }, expected: { successPattern: 'snapshot', errorPattern: 'SNAPSHOT_SEND_FAILED' } },
  { scenario: 'ACTION: stop_session', toolName: 'system_control', arguments: { action: 'stop_session' }, expected: 'success' },
  { scenario: 'ACTION: capture_insights_trace', toolName: 'system_control', arguments: { action: 'capture_insights_trace', channels: 'cpu', traceFile: TRACE_CAPTURE_FILE, overwrite: true }, expected: 'success' },
  { scenario: 'ACTION: stop_session after capture', toolName: 'system_control', arguments: { action: 'stop_session' }, expected: 'success' },
  { scenario: 'ACTION: start_unreal_insights', toolName: 'system_control', arguments: { action: 'start_unreal_insights', launchViewer: false, channels: 'cpu', connectionType: 'file', traceFile: TRACE_START_FILE, overwrite: true }, expected: 'success' },
  { scenario: 'ACTION: stop_session after start_unreal_insights', toolName: 'system_control', arguments: { action: 'stop_session' }, expected: 'success' },
  { scenario: 'Cleanup: the trace files', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: 'Saved/Profiling/MCPTests' }, expected: 'success' },
  { scenario: 'ACTION: lumen_update_scene', toolName: 'system_control', arguments: { action: 'lumen_update_scene' }, expected: 'success' },
  // === PLAYBACK ===
  { scenario: 'PLAYBACK: play_sound', toolName: 'system_control', arguments: { action: 'play_sound', volume: 0 }, expected: 'success' },
  { scenario: 'OPTIONAL: play_sound with soundPath and pitch', toolName: 'system_control', arguments: { action: 'play_sound', soundPath: OPTIONAL_SOUND, pitch: 1.0, volume: 0, startTime: 0 }, expected: 'success' },
  // === CREATE ===
  { scenario: 'CREATE: create_widget', toolName: 'system_control', arguments: { action: 'create_widget', name: WIDGET_NAME, savePath: TEST_FOLDER }, expected: 'success|already exists' },
  { scenario: 'OPTIONAL: create_widget from a widgetPath', toolName: 'system_control', arguments: { action: 'create_widget', widgetPath: `${TEST_FOLDER}/${WIDGET_NAME}_FromPath` }, expected: 'success|already exists' },
  { scenario: 'OPTIONAL: create_widget refuses an unknown widgetType', toolName: 'system_control', arguments: { action: 'create_widget', name: `${WIDGET_NAME}_BadType`, savePath: TEST_FOLDER, widgetType: 'NoSuchWidgetClass' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'OPTIONAL: create_widget with widgetType', toolName: 'system_control', arguments: { action: 'create_widget', name: `${WIDGET_NAME}_Typed`, savePath: TEST_FOLDER, widgetType: 'UserWidget' }, expected: 'success|already exists' },
  // === ACTION ===
  { scenario: 'ACTION: show_widget', toolName: 'system_control', arguments: { action: 'show_widget', widgetId: 'notification', message: 'System control smoke', duration: 0.1 }, expected: 'success' },
  // === ADD ===
  { scenario: 'ADD: add_widget_child', toolName: 'system_control', arguments: { action: 'add_widget_child', widgetPath: WIDGET_PATH, childClass: 'TextBlock', name: 'SystemControlText', text: 'System control child' }, expected: 'success', assertions: [{ path: 'structuredContent.result.componentName', equals: 'SystemControlText', label: 'the child keeps the requested name' }] },
  { scenario: 'ADD: add_widget_child parentName', toolName: 'system_control', arguments: { action: 'add_widget_child', widgetPath: WIDGET_PATH, childClass: 'TextBlock', name: 'SystemControlNestedText', parentName: 'RootCanvas', text: 'System control nested child' }, expected: 'success', assertions: [{ path: 'structuredContent.result.parentName', equals: 'RootCanvas', label: 'the child lands under the named panel' }] },
  // === CONFIG ===
  { scenario: 'CONFIG: set_cvar', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'r.ScreenPercentage', value: '100' }, expected: 'success' },
  { scenario: 'OPTIONAL: set_cvar via cvar alias', toolName: 'system_control', arguments: { action: 'set_cvar', cvar: 'r.ScreenPercentage', value: '100' }, expected: 'success' },
  // === INFO ===
  { scenario: 'INFO: get_project_settings', toolName: 'system_control', arguments: { action: 'get_project_settings', section: '/Script/Engine.Engine' }, expected: 'success' },
  { scenario: 'INFO: get_project_settings layers names the file that set a key', toolName: 'system_control', arguments: { action: 'get_project_settings', category: 'maps', key: 'GameDefaultMap', layers: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.layers', minLength: 1, label: 'at least the engine Base file sets it' }, { path: 'structuredContent.result.setBy', exists: true, label: 'the winning file is named' }, { path: 'structuredContent.result.attributionCertain', exists: true, label: 'the reply says whether the files add up' }] },
  // === ACTION ===
  { scenario: 'ACTION: validate_assets', toolName: 'system_control', arguments: { action: 'validate_assets', paths: [VALIDATION_MATERIAL] }, expected: 'success' },
  { scenario: 'ACTION: validate_assets assetPath', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: VALIDATION_MATERIAL }, expected: 'success' },
  { scenario: 'ACTION: validate_assets path recursive', toolName: 'system_control', arguments: { action: 'validate_assets', path: TEST_FOLDER, recursive: false }, expected: 'success' },
  // Data Validation runs the project's and the engine's validators, which loading alone never did.
  // create_cpp_class writes into the project's Source, so the suite runs only its refusals: each is refused before a
  // file is written.
  { scenario: 'ERROR: create_cpp_class refuses a class name that is no C++ identifier', toolName: 'system_control', arguments: { action: 'create_cpp_class', className: 'Bad Name', parentClass: 'Actor', moduleName: 'NoSuchModule_MCP', subfolder: 'MCPTest', classLocation: 'public' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: create_cpp_class refuses a subfolder that climbs out of the module', toolName: 'system_control', arguments: { action: 'create_cpp_class', className: 'McpProbeActor', parentClass: 'Actor', subfolder: '../Escape' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: create_cpp_class names the modules when the one asked for does not exist', toolName: 'system_control', arguments: { action: 'create_cpp_class', className: 'McpProbeActor', parentClass: 'Actor', moduleName: 'NoSuchModule_MCP', classLocation: 'private' }, expected: 'error|MODULE_NOT_FOUND' },
  { scenario: 'ERROR: create_cpp_class refuses a parent that names no class', toolName: 'system_control', arguments: { action: 'create_cpp_class', className: 'McpProbeActor', parentClass: 'NoSuchClass_MCP' }, expected: 'error|CLASS_NOT_FOUND' },
  // remove_cpp_class deletes project Source files, so the suite runs only its refusals: each is refused before a file is
  // touched.
  { scenario: 'ERROR: remove_cpp_class refuses a class name that is no C++ identifier', toolName: 'system_control', arguments: { action: 'remove_cpp_class', className: 'Bad Name' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: remove_cpp_class names the modules when the one asked for does not exist', toolName: 'system_control', arguments: { action: 'remove_cpp_class', className: 'NoSuchClass_MCP', moduleName: 'NoSuchModule_MCP' }, expected: 'error|MODULE_NOT_FOUND' },
  { scenario: 'ERROR: remove_cpp_class leaves engine classes alone: only the project\'s own Source is searched', toolName: 'system_control', arguments: { action: 'remove_cpp_class', className: 'AActor' }, expected: 'error|CLASS_NOT_FOUND' },
  // list_cpp_classes and read_cpp_class only read: the project's own Source folder, nothing outside it.
  { scenario: 'INFO: list_cpp_classes lists the project\'s modules and source files', toolName: 'system_control', arguments: { action: 'list_cpp_classes' }, expected: 'success',
    captureResult: [{ key: 'cppModule', fromField: 'result.modules.0.name' }, { key: 'cppFile', fromField: 'result.files.0.path' }], assertions: [
      { path: 'structuredContent.result.modules.0.sourceFolder', exists: true, label: 'each module with its source folder' },
      { path: 'structuredContent.result.files', minLength: 1, label: 'its source files' },
      { path: 'structuredContent.result.projectDir', notIncludes: '..', label: 'the project folder as a full path' },
    ] },
  { scenario: 'INFO: list_cpp_classes of one module, filtered to its Build.cs', toolName: 'system_control', arguments: { action: 'list_cpp_classes', moduleName: '${captured:cppModule}', filter: 'Build.cs' }, expected: 'success', assertions: [
      { path: 'structuredContent.result.modules', length: 1, label: 'that module only' },
      { path: 'structuredContent.result.files', length: 1, label: 'its Build.cs only' },
      { path: 'structuredContent.result.files.0.kind', equals: 'rules', label: 'a rules file' },
    ] },
  { scenario: 'ERROR: list_cpp_classes names the modules when the one asked for does not exist', toolName: 'system_control', arguments: { action: 'list_cpp_classes', moduleName: 'NoSuchModule_MCP' }, expected: 'error|MODULE_NOT_FOUND' },
  { scenario: 'INFO: read_cpp_class reads one line of a source file list_cpp_classes gave', toolName: 'system_control', arguments: { action: 'read_cpp_class', file: '${captured:cppFile}', startLine: 1, lineCount: 1 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.lines', length: 1, label: 'one line' },
      { path: 'structuredContent.result.startLine', equals: 1, label: 'from line 1' },
      { path: 'structuredContent.result.totalLines', gte: 1, label: 'the whole file counted' },
    ] },
  { scenario: 'INFO: read_cpp_class from line 2 with a lineCount past the end reads to the end', toolName: 'system_control', arguments: { action: 'read_cpp_class', className: '${captured:cppModule}', moduleName: '${captured:cppModule}', part: 'source', startLine: 2, lineCount: 2147483647 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.lines', minLength: 1, label: 'the lines to the end, not none' },
    ] },
  { scenario: 'INFO: read_cpp_class reads the module\'s own .cpp by className', toolName: 'system_control', arguments: { action: 'read_cpp_class', className: '${captured:cppModule}', moduleName: '${captured:cppModule}', part: 'source' }, expected: 'success', assertions: [
      { path: 'structuredContent.result.file', includes: '.cpp', label: 'the .cpp' },
      { path: 'structuredContent.result.lines', minLength: 1, label: 'its lines' },
    ] },
  { scenario: 'ERROR: read_cpp_class reads nothing outside the project\'s Source folder', toolName: 'system_control', arguments: { action: 'read_cpp_class', file: 'Source/../Saved/MCP/capability-token' }, expected: 'error|PATH_NOT_PERMITTED' },
  { scenario: 'ERROR: read_cpp_class takes className or file, not both', toolName: 'system_control', arguments: { action: 'read_cpp_class', className: 'AMcpNoSuchClass', file: '${captured:cppFile}' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: read_cpp_class of a class the project has not', toolName: 'system_control', arguments: { action: 'read_cpp_class', className: 'AMcpNoSuchClass' }, expected: 'error|CLASS_NOT_FOUND' },
  { scenario: 'ACTION: validate_assets dataValidation', toolName: 'system_control', arguments: { action: 'validate_assets', assetPath: VALIDATION_MATERIAL, dataValidation: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.results', includesObject: { kind: 'asset', isValid: true }, label: 'the material loads and passes its validators' }] },
  { scenario: 'ACTION: validate_assets dataValidation folder', toolName: 'system_control', arguments: { action: 'validate_assets', path: TEST_FOLDER, recursive: false, dataValidation: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.results', includesObject: { kind: 'directory' }, label: 'the folder row carries the verdict counts' }] },
  // A map's own actors: an instanced mesh placed in the level with a new material the instanced usage was never saved on.
  { scenario: 'Setup: a material for instances', toolName: 'manage_asset', arguments: { action: 'create_material', name: `M_UsageProbe_${PYTHON_TEST_ID}`, path: TEST_FOLDER }, expected: 'success' },
  { scenario: 'Setup: an actor in the level for the instances', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: USAGE_ACTOR, location: { x: 90000, y: 90000, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: its instanced mesh component', toolName: 'control_actor', arguments: { action: 'add_component', actorName: USAGE_ACTOR, componentType: '/Script/Engine.InstancedStaticMeshComponent', componentName: 'Probe', meshPath: '/Engine/BasicShapes/Cube' }, expected: 'success' },
  { scenario: 'Setup: the new material on it', toolName: 'control_actor', arguments: { action: 'set_material', actorName: USAGE_ACTOR, componentName: 'Probe', materialPath: `${TEST_FOLDER}/M_UsageProbe_${PYTHON_TEST_ID}` }, expected: 'success' },
  { scenario: 'ACTION: validate_assets materialUsage on the open map lists its placed instances\' missing flag', toolName: 'system_control', arguments: { action: 'validate_assets', path: '/Game/MCPTest/MainLevel', materialUsage: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.results.0.materialUsage', includesObject: { component: `${USAGE_ACTOR}.Probe`, usage: 'InstancedStaticMeshes' }, label: 'the instanced component, named by its actor' },
  ] },
  { scenario: 'Cleanup: the instances actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: USAGE_ACTOR }, expected: 'success' },
  { scenario: 'ACTION: validate_assets materialUsage folder', toolName: 'system_control', arguments: { action: 'validate_assets', path: TEST_FOLDER, recursive: false, materialUsage: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.results.0.materialUsageCount', gte: 0, label: 'the folder row counts the missing usage flags' }] },
  // === CONFIG ===
  { scenario: 'CONFIG: set_project_setting', toolName: 'system_control', arguments: { action: 'set_project_setting', section: PROJECT_SETTING_SECTION, key: PROJECT_SETTING_KEY, value: '1' }, expected: 'success' },
  { scenario: 'CONFIG: set_project_setting takes the class name alone', toolName: 'system_control', arguments: { action: 'set_project_setting', section: 'Engine', key: PROJECT_SETTING_KEY, value: '1' }, expected: 'success', assertions: [{ path: 'structuredContent.result.section', equals: PROJECT_SETTING_SECTION, label: 'the name resolves to the class path' }] },
  { scenario: 'ERROR: set_project_setting refuses a section that names no settings class', toolName: 'system_control', arguments: { action: 'set_project_setting', section: 'NoSuchSettingsClass', key: PROJECT_SETTING_KEY, value: '1' }, expected: 'error|No settings class' },
  { scenario: 'CONFIG: set_project_thumbnail draws the view square and writes <ProjectName>.png', toolName: 'system_control', arguments: { action: 'set_project_thumbnail', location: { x: 0, y: -900, z: 400 }, rotation: { pitch: -15, yaw: 90, roll: 0 }, fov: 70, size: 128 }, expected: 'success', assertions: [{ path: 'structuredContent.result.width', equals: 128, label: 'the square is size pixels across' }, { path: 'structuredContent.result.height', equals: 128, label: 'and as many down' }] },
  { scenario: 'INFO: configure_rendering reads the rendering methods', toolName: 'system_control', arguments: { action: 'configure_rendering' }, expected: 'success', captureResult: [{ key: 'render_globalIllumination', fromField: 'result.settings.globalIllumination' }, { key: 'render_reflections', fromField: 'result.settings.reflections' }, { key: 'render_shadows', fromField: 'result.settings.shadows' }, { key: 'render_antiAliasing', fromField: 'result.settings.antiAliasing' }, { key: 'render_hardwareRayTracing', fromField: 'result.settings.hardwareRayTracing' }, { key: 'render_meshDistanceFields', fromField: 'result.settings.meshDistanceFields' }, { key: 'render_megaLights', fromField: 'result.settings.megaLights', optional: true }, { key: 'render_bloom', fromField: 'result.settings.bloom' }, { key: 'render_autoExposure', fromField: 'result.settings.autoExposure' }, { key: 'render_motionBlur', fromField: 'result.settings.motionBlur' }] },
  { scenario: 'CONFIG: configure_rendering turns the default bloom off', toolName: 'system_control', arguments: { action: 'configure_rendering', bloom: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.settings.bloom', equals: false, label: 'bloom reads back off' }] },
  { scenario: 'CONFIG: configure_rendering puts every setting back as it read', toolName: 'system_control', arguments: { action: 'configure_rendering', globalIllumination: '${captured:render_globalIllumination}', reflections: '${captured:render_reflections}', shadows: '${captured:render_shadows}', antiAliasing: '${captured:render_antiAliasing}', hardwareRayTracing: '${captured:render_hardwareRayTracing}', meshDistanceFields: '${captured:render_meshDistanceFields}', megaLights: '${captured:render_megaLights}', bloom: '${captured:render_bloom}', autoExposure: '${captured:render_autoExposure}', motionBlur: '${captured:render_motionBlur}' }, expected: 'success' },
  { scenario: 'ACTION: execute_python', toolName: 'system_control', arguments: { action: 'execute_python', code: 'print("system-control-ok")' }, expected: 'success' },
  { scenario: 'Setup: create execute_python file', toolName: 'system_control', arguments: { action: 'execute_python', code: CREATE_PYTHON_FILE_CODE }, expected: 'success' },
  // This result is asserted on the returned MCP response, so it also catches
  // temp wrapper cleanup racing file execution before output/status are written.
  { scenario: 'ACTION: execute_python file', toolName: 'system_control', arguments: { action: 'execute_python', file: PYTHON_FILE_RELATIVE }, expected: 'success', assertions: [{ path: 'structuredContent.result.output', equals: 'system-control-file-ok:sibling-file-ok', label: 'python file has __file__ and synchronous output' }] },

  // === CLEANUP ===
  { scenario: 'Cleanup: delete execute_python file', toolName: 'system_control', arguments: { action: 'execute_python', code: DELETE_PYTHON_FILE_CODE }, expected: 'success' },
  { scenario: 'Cleanup: remove project setting', toolName: 'system_control', arguments: { action: 'execute_python', code: CLEANUP_PROJECT_SETTING_CODE }, expected: 'success' },
  { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
  // run_tests answers with each test's result; it used to say only "check the Output Log".
  { scenario: 'ACTION: run_tests', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'System.Core.Math', maxTests: 3, timeoutSeconds: 30 }, expected: 'success', assertions: [{ path: 'structuredContent.result.tests', minLength: 1, label: 'each test run answers with its result' }] },
  { scenario: 'ERROR: run_tests names a filter no test matches', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'No.Such.Test.Group' }, expected: 'error|NOT_FOUND' },
];

// === PERFORMANCE ACTIONS ===
{
  /**
   * system_control performance action integration tests
   * Covers all 20 actions with proper setup/teardown sequencing.
   */

  const ts = Date.now();
  const TEST_FOLDER = `/Game/MCPTest/UtilityAssets_${ts}`;
  const MERGE_PARENT_ACTOR = `ParentActor_${ts}`;
  const MERGE_CHILD_ACTOR = `ChildActor_${ts}`;
  const MERGED_ACTOR_ASSET = `${TEST_FOLDER}/SM_PerformanceMerged_${ts}`;
  const MERGED_ACTOR_PACKAGE_ASSET = `${TEST_FOLDER}/SM_PerformanceMergedPackage_${ts}`;
  const BUDGET_LIGHT = `BudgetLight_${ts}`;
  // fit_frame_budget's view: from behind the merge cubes, the suite's movable light over them.
  const BUDGET_VIEW = { location: { x: -800, y: 300, z: 300 }, rotation: { pitch: -15, yaw: 0, roll: 0 }, fov: 90 };

  testCases.push(
    // === SETUP ===
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'Setup: spawn merge parent actor', toolName: 'control_actor', arguments: { action: 'spawn_actor', classPath: '/Script/Engine.StaticMeshActor', meshPath: '/Engine/BasicShapes/Cube.Cube', actorName: MERGE_PARENT_ACTOR, location: { x: 0, y: 300, z: 120 } }, expected: 'success|already exists' },
    { scenario: 'Setup: spawn merge child actor', toolName: 'control_actor', arguments: { action: 'spawn_actor', classPath: '/Script/Engine.StaticMeshActor', meshPath: '/Engine/BasicShapes/Cube.Cube', actorName: MERGE_CHILD_ACTOR, location: { x: 160, y: 300, z: 120 } }, expected: 'success|already exists' },
    { scenario: 'Setup: a movable light casting shadows over the cubes', toolName: 'build_environment', arguments: { action: 'create_light', lightType: 'Point', name: BUDGET_LIGHT, location: { x: 80, y: 300, z: 400 }, properties: { castShadows: true, attenuationRadius: 2000 } }, expected: 'success' },

    // === ACTION ===
    { scenario: 'ACTION: start_profiling', toolName: 'system_control', arguments: {"action": "start_profiling", "duration": 1}, expected: 'success' },
    // === PLAYBACK ===
    { scenario: 'PLAYBACK: stop_profiling', toolName: 'system_control', arguments: {"action": "stop_profiling"}, expected: 'success' },
    { scenario: 'ACTION: start_profiling runs the CSV profiler', toolName: 'system_control', arguments: {"action": "start_profiling", "format": "csv"}, expected: 'success' },
    { scenario: 'PLAYBACK: stop_profiling stops the CSV profiler', toolName: 'system_control', arguments: {"action": "stop_profiling", "format": "csv"}, expected: 'success' },
    { scenario: 'PLAYBACK: a bare stop_profiling after the CSV stop stops the stats file, not the CSV profiler again', toolName: 'system_control', arguments: {"action": "stop_profiling"}, expected: 'success', assertions: [{ path: 'structuredContent.message', includes: 'Profiling stopped', label: 'no CSV capture is still counted as running' }] },
    { scenario: 'ERROR: read_profile names a capture that is not there', toolName: 'system_control', arguments: {"action": "read_profile", "file": "no-such-capture.csv", "top": 3, "hitchMs": 50}, expected: 'error|PROFILE_NOT_FOUND' },
    // === ACTION ===
    { scenario: 'ACTION: run_benchmark', toolName: 'system_control', arguments: {"action": "run_benchmark", "duration": 1, "type": "CPU"}, expected: 'success' },
    { scenario: 'ERROR: run_benchmark refuses an unknown type', toolName: 'system_control', arguments: {"action": "run_benchmark", "duration": 1, "type": "memory"}, expected: 'error|not a benchmark type' },
    { scenario: 'ACTION: show_fps', toolName: 'system_control', arguments: {"action": "show_fps"}, expected: 'success' },
    { scenario: 'ACTION: show_stats', toolName: 'system_control', arguments: {"action": "show_stats", "category": "Unit", "enabled": true}, expected: 'success' },
    { scenario: 'ACTION: generate_memory_report', toolName: 'system_control', arguments: {"action": "generate_memory_report", "detailed": true}, expected: 'success|already exists' },
    // === CONFIG ===
    { scenario: 'CONFIG: set_scalability', toolName: 'system_control', arguments: {"action": "set_scalability", "level": 1, "category": "ViewDistance"}, expected: 'success' },
    { scenario: 'CONFIG: set_resolution_scale', toolName: 'system_control', arguments: {"action": "set_resolution_scale", "scale": 75}, expected: 'success' },
    { scenario: 'CONFIG: set_resolution_scale 0 returns to the engine default', toolName: 'system_control', arguments: { action: 'set_resolution_scale', scale: 0 }, expected: 'success' },
    { scenario: 'ERROR: set_resolution_scale refuses a negative scale', toolName: 'system_control', arguments: { action: 'set_resolution_scale', scale: -10 }, expected: 'error|scale is required' },
    { scenario: 'CONFIG: set_vsync', toolName: 'system_control', arguments: {"action": "set_vsync", "enabled": true}, expected: 'success' },
    { scenario: 'CONFIG: set_vsync off again', toolName: 'system_control', arguments: { action: 'set_vsync', enabled: false }, expected: 'success' },
    { scenario: 'CONFIG: set_frame_rate_limit', toolName: 'system_control', arguments: {"action": "set_frame_rate_limit", "maxFPS": 60}, expected: 'success' },
    { scenario: 'CONFIG: set_frame_rate_limit 0 removes the cap', toolName: 'system_control', arguments: { action: 'set_frame_rate_limit', maxFPS: 0 }, expected: 'success' },
    { scenario: 'ERROR: set_frame_rate_limit refuses a negative cap', toolName: 'system_control', arguments: { action: 'set_frame_rate_limit', maxFPS: -5 }, expected: 'error|maxFPS is required' },
    // === TOGGLE ===
    { scenario: 'TOGGLE: enable_gpu_timing', toolName: 'system_control', arguments: {"action": "enable_gpu_timing"}, expected: 'success' },
    // === CONFIG ===
    { scenario: 'CONFIG: configure_texture_streaming', toolName: 'system_control', arguments: {"action": "configure_texture_streaming", "poolSize": 128}, expected: 'success' },
    { scenario: 'CONFIG: configure_texture_streaming back to the default pool, streaming on', toolName: 'system_control', arguments: { action: 'configure_texture_streaming', enabled: true, poolSize: -1 }, expected: 'success' },
    { scenario: 'ERROR: configure_texture_streaming refuses a 0 MB pool', toolName: 'system_control', arguments: { action: 'configure_texture_streaming', poolSize: 0 }, expected: 'error|poolSize is megabytes' },
    { scenario: 'CONFIG: configure_lod', toolName: 'system_control', arguments: {"action": "configure_lod", "forceLOD": -1, "lodBias": 0}, expected: 'success' },
    { scenario: 'ERROR: configure_lod refuses a call that sets nothing', toolName: 'system_control', arguments: { action: 'configure_lod' }, expected: 'error|Pass lodBias' },
    // === ACTION ===
    // Saved where the editor loads its scalability, so the suite ends on the performance (Low) profile.
    { scenario: 'ACTION: apply_baseline_settings', toolName: 'system_control', arguments: {"action": "apply_baseline_settings"}, expected: 'success' },
    { scenario: 'OPTIONAL: apply_baseline_settings with profile', toolName: 'system_control', arguments: { action: 'apply_baseline_settings', profile: 'performance' }, expected: 'success' },
    { scenario: 'ERROR: apply_baseline_settings refuses an unknown profile', toolName: 'system_control', arguments: { action: 'apply_baseline_settings', profile: 'fast' }, expected: 'error|not an allowed value' },
    { scenario: 'ACTION: optimize_draw_calls', toolName: 'system_control', arguments: {"action": "optimize_draw_calls", "enableInstancing": false, "enableBatching": true}, expected: 'success' },
    { scenario: 'ACTION: merge_actors', toolName: 'system_control', arguments: {"action": "merge_actors", "actors": [MERGE_PARENT_ACTOR, MERGE_CHILD_ACTOR], "replaceSourceActors": false, "outputPath": MERGED_ACTOR_ASSET}, expected: 'success' },
    { scenario: 'ACTION: merge_actors via packageName', toolName: 'system_control', arguments: {"action": "merge_actors", "actors": [MERGE_PARENT_ACTOR, MERGE_CHILD_ACTOR], "replaceSourceActors": false, "packageName": MERGED_ACTOR_PACKAGE_ASSET}, expected: 'success' },
    { scenario: 'ACTION: merge_actors with a packageName name placed in outputPath', toolName: 'system_control', arguments: { action: 'merge_actors', actors: [MERGE_PARENT_ACTOR, MERGE_CHILD_ACTOR], packageName: `PerformanceMergedName_${ts}`, outputPath: TEST_FOLDER }, expected: 'success' },
    { scenario: 'ERROR: merge_actors refuses an asset already at the path', toolName: 'system_control', arguments: { action: 'merge_actors', actors: [MERGE_PARENT_ACTOR, MERGE_CHILD_ACTOR], packageName: MERGED_ACTOR_PACKAGE_ASSET }, expected: 'error|ASSET_ALREADY_EXISTS' },
    { scenario: 'ERROR: merge_actors refuses a name that matches no actor', toolName: 'system_control', arguments: { action: 'merge_actors', actors: [MERGE_PARENT_ACTOR, `NoSuchMergeActor_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
    // === CONFIG ===
    { scenario: 'CONFIG: configure_occlusion_culling off', toolName: 'system_control', arguments: { action: 'configure_occlusion_culling', enabled: false }, expected: 'success' },
    { scenario: 'CONFIG: configure_occlusion_culling', toolName: 'system_control', arguments: {"action": "configure_occlusion_culling"}, expected: 'success' },
    // === ACTION ===
    { scenario: 'ACTION: optimize_shaders', toolName: 'system_control', arguments: {"action": "optimize_shaders"}, expected: 'success' },
    { scenario: 'OPTIONAL: optimize_shaders without forced recompile', toolName: 'system_control', arguments: { action: 'optimize_shaders', mode: 'changed', forceRecompile: false }, expected: 'success' },
    { scenario: 'ERROR: optimize_shaders refuses an unknown mode', toolName: 'system_control', arguments: { action: 'optimize_shaders', mode: 'material' }, expected: 'error|not an allowed value' },
    // === CONFIG ===
    { scenario: 'CONFIG: configure_nanite', toolName: 'system_control', arguments: {"action": "configure_nanite"}, expected: 'success' },
    { scenario: 'CONFIG: configure_world_partition', toolName: 'system_control', arguments: {"action": "configure_world_partition", "cellSize": 6400, "streamingDistance": 25600}, expected: { condition: 'success', errorPattern: 'WORLD_PARTITION_NOT_ENABLED' } },
    { scenario: 'CONFIG: configure_world_partition streaming switch', toolName: 'system_control', arguments: { action: 'configure_world_partition', enabled: true }, expected: { condition: 'success', errorPattern: 'WORLD_PARTITION_NOT_ENABLED' } },
    // fit_frame_budget measures each knob for real, so a budget it must reach depends on the machine: the suite checks a
    // dry run (nothing kept whatever it finds), a budget every view meets and the refusals; the knob picking is proven live.
    // The suite left the editor at Low, where no dynamic shadows are drawn and lights are not tried: shadows go up meanwhile.
    { scenario: 'Setup: shadows drawn for fit_frame_budget', toolName: 'system_control', arguments: { action: 'set_scalability', category: 'Shadow', level: 2 }, expected: 'success' },
    { scenario: 'OPTIONAL: fit_frame_budget dryRun measures the light and keeps nothing', toolName: 'system_control', arguments: { action: 'fit_frame_budget', budgetMs: 2, knobs: ['shadows'], dryRun: true, ...BUDGET_VIEW }, expected: 'success', timeoutMs: 30000, assertions: [
      { path: 'structuredContent.result.applied', equals: false, label: 'a dry run keeps nothing' },
      { path: 'structuredContent.result.cameraLocation.x', approximately: -800, tolerance: 1, label: 'measured from the view given' },
    ] },
    { scenario: 'ACTION: fit_frame_budget with a budget the view already meets', toolName: 'system_control', arguments: { action: 'fit_frame_budget', budgetMs: 100, knobs: ['shadows', 'draw_distance'] }, expected: 'success', timeoutMs: 30000, assertions: [
      { path: 'structuredContent.result.met', equals: true, label: 'within the budget' },
      { path: 'structuredContent.result.applied', equals: false, label: 'nothing to change' },
    ] },
    { scenario: 'ERROR: fit_frame_budget refuses a budget under 2 ms', toolName: 'system_control', arguments: { action: 'fit_frame_budget', budgetMs: 1 }, expected: 'error|OUT_OF_RANGE' },
    { scenario: 'Cleanup: shadows back to Low', toolName: 'system_control', arguments: { action: 'set_scalability', category: 'Shadow', level: 0 }, expected: 'success' },

    // === CLEANUP ===
    { scenario: 'Cleanup: delete the budget light', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [BUDGET_LIGHT] }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete merged mesh asset', toolName: 'manage_asset', arguments: { action: 'delete', path: MERGED_ACTOR_ASSET, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete packageName merged mesh asset', toolName: 'manage_asset', arguments: { action: 'delete', path: MERGED_ACTOR_PACKAGE_ASSET, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete merge actors', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [MERGE_PARENT_ACTOR, MERGE_CHILD_ACTOR] }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },

    // === PACKAGING === last, once the scene above is cleaned up, in a saved level made for it: a new level drops what is
    // unsaved in the open one (discardUnsaved), so no case above may come after it.
    { scenario: 'Setup: a level to package', toolName: 'manage_level', arguments: { action: 'create_level', levelPath: PACKAGE_LEVEL, levelName: PACKAGE_LEVEL.split('/').pop(), useWorldPartition: false, discardUnsaved: true }, expected: 'success' },
    { scenario: 'Setup: save the level to package', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
    { scenario: 'Setup: read the asset manager\'s scan rules', toolName: 'system_control', arguments: { action: 'get_project_settings', section: ASSET_MANAGER, key: 'PrimaryAssetTypesToScan' }, expected: 'success', captureResult: { key: 'scanRules', fromField: 'result.value' } },
    // The cook writes loose files: a Zen store needs a local Zen server, which an editor without one cannot start (the
    // cook ends in a fatal error in ZenStoreWriter).
    { scenario: 'Setup: read the packaging Zen store setting', toolName: 'system_control', arguments: { action: 'get_project_settings', section: '/Script/UnrealEd.ProjectPackagingSettings', key: 'bUseZenStore' }, expected: 'success', captureResult: { key: 'zenStore', fromField: 'result.value' } },
    { scenario: 'Setup: the cook writes loose files', toolName: 'system_control', arguments: { action: 'set_project_setting', section: '/Script/UnrealEd.ProjectPackagingSettings', key: 'bUseZenStore', value: 'False' }, expected: 'success' },
    { scenario: 'Setup: game feature data has its scan rule', toolName: 'system_control', arguments: { action: 'set_project_setting', section: ASSET_MANAGER, key: 'PrimaryAssetTypesToScan', value: SCAN_WITH_GAME_FEATURES }, expected: 'success' },
    { scenario: 'ACTION: package_project', toolName: 'system_control', arguments: { action: 'package_project', platform: PLATFORM, configuration: 'Development', archiveDirectory: `Saved/MCPTests/SystemControl-${PYTHON_TEST_ID}/Packaged`, maps: [PACKAGE_LEVEL], pak: true, build: false }, expected: 'success', timeoutMs: 1800000 },
    { scenario: 'ACTION: package_project cookOnly cooks without staging or packaging', toolName: 'system_control', arguments: { action: 'package_project', platform: PLATFORM, configuration: 'Development', maps: [PACKAGE_LEVEL], cookOnly: true, build: false }, expected: 'success', timeoutMs: 1800000 },
    // A package leaves its archive, the staged build and the cooked content: gigabytes a run must not leave behind.
    { scenario: 'DELETE: remove_build_output takes the archive away', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: `Saved/MCPTests/SystemControl-${PYTHON_TEST_ID}/Packaged` }, expected: 'success', assertions: [
      { path: 'structuredContent.result.removed', equals: true, label: 'removed' },
      { path: 'structuredContent.result.files', gte: 1, label: 'the packaged game\'s files' }] },
    { scenario: 'Cleanup: the staged build', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: 'Saved/StagedBuilds' }, expected: 'success' },
    { scenario: 'Cleanup: the cooked content', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: 'Saved/Cooked' }, expected: 'success' },
    { scenario: 'Cleanup: the Zen store setting as it was', toolName: 'system_control', arguments: { action: 'set_project_setting', section: '/Script/UnrealEd.ProjectPackagingSettings', key: 'bUseZenStore', value: '${captured:zenStore}' }, expected: 'success' },
    { scenario: 'Cleanup: the asset manager\'s scan rules as they were', toolName: 'system_control', arguments: { action: 'set_project_setting', section: ASSET_MANAGER, key: 'PrimaryAssetTypesToScan', value: '${captured:scanRules}' }, expected: 'success' },
  );
}

// A viewport screenshot and fit_frame_budget need a renderer (NO_RENDERER under -nullrhi), and play_sound an audio device
// (NOT_PLAYED in an editor with sound off): counted skipped there.
runToolTests('system-control', testCases, { absentOn: ['NO_RENDERER', 'NOT_PLAYED'] });

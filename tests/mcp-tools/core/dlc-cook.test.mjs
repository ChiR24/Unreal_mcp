#!/usr/bin/env node
/**
 * A DLC pack cooked against a release of the game, through package_project: the game is built, cooked and paked as a
 * named release for this platform, a content plugin with one Blueprint is checked as a pack (verify_ugc_pack finds
 * that release and answers the package_project arguments of its cook), and the pack is cooked as DLC on the release,
 * which writes only the pack's containers. Wrong release and DLC arguments are refused before UAT starts.
 * The cook writes loose files (bUseZenStore off), which needs no local Zen server.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const PACK = `DlcPack${ts}`;
// Higher than any release an earlier run made: the pack cooks against the newest.
const RELEASE = `1.${Math.floor(ts / 1000)}`;
const LEVEL = `/Game/DlcCook_${ts}/L_Base`;
const PLATFORM = process.platform === 'win32' ? 'Win64' : process.platform === 'darwin' ? 'Mac' : 'Linux';
const R = 'structuredContent.result';
const ASSET_MANAGER = '/Script/Engine.AssetManagerSettings';
// The engine's two scan rules (BaseGame.ini) and the one the GameFeatures plugin needs to cook (its editor module offers
// to add it): with that plugin on and no rule for GameFeatureData, the cook logs two errors for it and fails (UAT exit 25).
const SCAN_WITH_GAME_FEATURES = '((PrimaryAssetType="Map",AssetBaseClass="/Script/Engine.World",bHasBlueprintClasses=False,bIsEditorOnly=True,Directories=((Path="/Game/Maps")),Rules=(Priority=-1,ChunkId=-1,bApplyRecursively=True)),'
  + '(PrimaryAssetType="PrimaryAssetLabel",AssetBaseClass="/Script/Engine.PrimaryAssetLabel",bHasBlueprintClasses=False,bIsEditorOnly=True,Directories=((Path="/Game")),Rules=(Priority=-1,ChunkId=-1,bApplyRecursively=True)),'
  + '(PrimaryAssetType="GameFeatureData",AssetBaseClass="/Script/GameFeatures.GameFeatureData",bHasBlueprintClasses=False,bIsEditorOnly=False,Rules=(Priority=-1,ChunkId=-1,bApplyRecursively=True,CookRule=AlwaysCook)))';
const sys = (scenario, args, expected = 'success', extra = {}) => ({ scenario, toolName: 'system_control', arguments: args, expected, ...extra });
const pkg = (args) => ({ action: 'package_project', platform: PLATFORM, configuration: 'Development', ...args });
const poll = (scenario, key, assertions) => sys(scenario, { action: 'package_status', jobId: `\${captured:${key}}` }, 'success',
  { repeatWhile: { path: `${R}.status`, equals: 'running', pollMs: 15000 }, timeoutMs: 1800000, assertions });

const testCases = [
  sys('Setup: the cook writes loose files', { action: 'set_project_setting', section: '/Script/UnrealEd.ProjectPackagingSettings', key: 'bUseZenStore', value: 'False' }),
  sys('Setup: read the asset manager\'s scan rules', { action: 'get_project_settings', section: ASSET_MANAGER, key: 'PrimaryAssetTypesToScan' }, 'success', { captureResult: { key: 'scanRules', fromField: 'result.value' } }),
  sys('Setup: game feature data has its scan rule', { action: 'set_project_setting', section: ASSET_MANAGER, key: 'PrimaryAssetTypesToScan', value: SCAN_WITH_GAME_FEATURES }),
  // Without World Partition: the level stays open for the suites after this one, and a partitioned level streams their
  // scenes (placed far from the origin) out of a Play session.
  { scenario: 'Setup: a level for the release', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelPath: LEVEL, levelName: 'L_Base', useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: save it', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  sys('ERROR: a DLC with no release to cook against', pkg({ dlcName: PACK }), 'error|INVALID_ARGUMENT'),
  sys('ERROR: a DLC cook makes no release', pkg({ dlcName: PACK, basedOnReleaseVersion: RELEASE, releaseVersion: RELEASE }), 'error|INVALID_ARGUMENT'),
  sys('ERROR: a release name with a space', pkg({ releaseVersion: '1 0' }), 'error|INVALID_ARGUMENT'),
  sys('ERROR: a DLC of no project plugin', pkg({ dlcName: 'NoSuchPack', basedOnReleaseVersion: RELEASE }), 'error|PLUGIN_NOT_FOUND'),
  sys('ACTION: the game release', pkg({ releaseVersion: RELEASE, maps: [LEVEL], archiveDirectory: `Saved/DlcCook/${ts}/Release` }), 'success', {
    captureResult: { key: 'releaseJob', fromField: 'result.jobId' },
    assertions: [{ path: `${R}.commandLine`, includes: `-createreleaseversion=${RELEASE}`, label: 'a named release' }] }),
  poll('VERIFY: the release is built, cooked and paked', 'releaseJob', [
    { path: `${R}.status`, equals: 'succeeded', label: 'succeeded' },
    { path: `${R}.uatLog`, exists: true, label: 'its UAT log' },
    { path: `${R}.containers`, minLength: 1, label: 'the game\'s containers' }]),
  sys('Setup: the pack plugin', { action: 'create_plugin', pluginName: PACK }),
  { scenario: 'Setup: a Blueprint in the pack', toolName: 'manage_blueprint', arguments: { action: 'create_blueprint', name: 'BP_Tree', savePath: `/${PACK}`, parentClass: 'Actor' }, expected: 'success' },
  sys('VERIFY: the pack is ready and names its cook', { action: 'verify_ugc_pack', pluginName: PACK }, 'success', { assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.packageWith.action`, equals: 'package_project', label: 'a package_project cook' },
    { path: `${R}.packageWith.dlcName`, equals: PACK, label: 'of the pack' },
    { path: `${R}.packageWith.basedOnReleaseVersion`, equals: RELEASE, label: 'on the new release' }] }),
  sys('ACTION: the pack cooked as DLC on the release', pkg({ dlcName: PACK, basedOnReleaseVersion: RELEASE, build: false, archiveDirectory: `Saved/DlcCook/${ts}/Dlc` }), 'success', {
    captureResult: { key: 'dlcJob', fromField: 'result.jobId' },
    assertions: [{ path: `${R}.commandLine`, includes: `-dlcname=${PACK} -basedonreleaseversion=${RELEASE}`, label: 'a DLC cook' }] }),
  poll('VERIFY: the DLC pak holds the pack alone', 'dlcJob', [
    { path: `${R}.status`, equals: 'succeeded', label: 'succeeded' },
    { path: `${R}.containers.0.path`, includes: `Plugins/${PACK}/`, label: 'the pack\'s containers' }]),
  sys('Cleanup: the pack off', { action: 'disable_plugin', pluginName: PACK }),
  sys('Cleanup: the release and the DLC archives', { action: 'remove_build_output', directory: `Saved/DlcCook/${ts}` }),
  sys('Cleanup: the staged build', { action: 'remove_build_output', directory: 'Saved/StagedBuilds' }),
  sys('Cleanup: the cooked content', { action: 'remove_build_output', directory: 'Saved/Cooked' }),
  sys('Cleanup: the asset manager\'s scan rules as they were', { action: 'set_project_setting', section: ASSET_MANAGER, key: 'PrimaryAssetTypesToScan', value: '${captured:scanRules}' }),
  sys('Cleanup: the Zen store setting', { action: 'set_project_setting', section: '/Script/UnrealEd.ProjectPackagingSettings', key: 'bUseZenStore', value: 'True' }),
];

runToolTests('dlc-cook', testCases);

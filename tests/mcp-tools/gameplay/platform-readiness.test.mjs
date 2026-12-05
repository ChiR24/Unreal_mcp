#!/usr/bin/env node
/**
 * Platform and XR readiness integration tests: verify_platform reads the editor's own platform through its target
 * platform and Android through its preview platforms, compiles materials for each targeted shader platform (a material
 * using lightmap UVs compiles for desktop SM5 and fails on mobile ES3.1), finds the level's materials, and reports Lumen
 * set where the mobile shader platforms cannot run it. verify_xr judges a pawn whose camera does not follow the headset
 * and the stereo, motion blur, shading and anti-aliasing settings; configure_xr writes the XR template's choices.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/PlatformTest_${ts}`;
const UV = `${DIR}/M_LightmapUV.M_LightmapUV`;
const BASIC = '/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial';
const PAWN = `${DIR}/BP_XrPawn`;
const MODE = `${DIR}/GM_Xr`;
const ACTOR = `PlatformCube_${ts}`;
const R = 'structuredContent.result';
const renderer = (key, value) => ({ scenario: `Setup: ${key}=${value}`, toolName: 'system_control', arguments: { action: 'set_project_setting', section: '[/Script/Engine.RendererSettings]', key, value }, expected: 'success' });

const testCases = [
  { scenario: 'Setup: a material reading lightmap UVs (an SM5 node)', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_LightmapUV', path: DIR }, expected: 'success' },
  { scenario: 'Setup: its roughness from them', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: `${DIR}/M_LightmapUV`, operations: [{ edit: 'add_material_node', id: 'uv', nodeType: 'LightmapUVs' }, { edit: 'connect_nodes', from: '$uv', to: 'Main.Roughness' }] }, expected: 'success' },
  { scenario: 'Setup: a cube drawn with it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: ACTOR, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: its material', toolName: 'control_actor', arguments: { action: 'set_material', actorName: ACTOR, materialPath: UV }, expected: 'success' },

  // === verify_platform ===
  { scenario: 'VERIFY: the editor\'s own platform through its target platform', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Linux', compileMaterials: false }, expected: 'success', assertions: [
    { path: `${R}.targetPlatform`, equals: true, label: 'a target platform' },
    { path: `${R}.sdkInstalled`, equals: true, label: 'its SDK here' },
    { path: `${R}.shaderPlatforms`, includesObject: { name: 'VULKAN_SM5', targeted: true, canCompile: true }, label: 'Vulkan SM5 targeted' },
    { path: `${R}.materialsChecked`, equals: false, label: 'nothing compiled' }] },
  { scenario: 'VERIFY: Android from its preview platforms, a material failing only on mobile', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Android', materials: [UV, BASIC], timeoutSeconds: 600 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.targetPlatform`, exists: true, label: 'whether Android support is installed (some engine images ship it)' },
    { path: `${R}.shaderPlatforms`, includesObject: { name: 'VULKAN_ES3_1_ANDROID', targeted: true, mobile: true, nanite: false }, label: 'Vulkan ES3.1 targeted' },
    { path: `${R}.problems`, includesObject: { check: 'material_compile_error' }, label: 'material_compile_error' },
    { path: `${R}.materials`, includesObject: { material: UV, shaderPlatform: 'VULKAN_ES3_1_ANDROID', status: 'failed' }, label: 'fails on Vulkan ES3.1' },
    { path: `${R}.materials`, includesObject: { material: BASIC, shaderPlatform: 'VULKAN_ES3_1_ANDROID', status: 'compiled' }, label: 'the basic material compiles there' },
    { path: `${R}.materials`, length: 4, label: 'two materials on two shader platforms' }] },
  { scenario: 'VERIFY: the same material compiles for desktop SM5', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Linux', materials: [UV], timeoutSeconds: 600 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.materials`, includesObject: { material: UV, shaderPlatform: 'VULKAN_SM5', status: 'compiled' }, label: 'compiled on SM5' }] },
  { scenario: 'VERIFY: the level\'s materials by default', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Android', maxMaterials: 200, timeoutSeconds: 20 }, expected: 'success', assertions: [
    { path: `${R}.materials`, includesObject: { material: UV, shaderPlatform: 'VULKAN_ES3_1_ANDROID' }, label: 'the cube\'s material found' }] },
  { scenario: 'VERIFY: compiled at the low quality level', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Android', materials: [BASIC], qualityLevel: 'low', timeoutSeconds: 600 }, expected: 'success', assertions: [
    { path: `${R}.materials`, includesObject: { material: BASIC, shaderPlatform: 'VULKAN_ES3_1_ANDROID', status: 'compiled' }, label: 'compiled' }] },
  renderer('r.DynamicGlobalIlluminationMethod', '1'),
  { scenario: 'VERIFY: Lumen where mobile cannot run it, no built lighting', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Android', compileMaterials: false }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'lumen_unsupported' }, label: 'lumen_unsupported' },
    { path: `${R}.builtLighting`, equals: false, label: 'no built lighting' }] },
  { scenario: 'VERIFY: desktop SM5 runs Lumen', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Linux', compileMaterials: false }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' }] },
  renderer('r.DynamicGlobalIlluminationMethod', '0'),
  { scenario: 'ERROR: no web target in Unreal 5', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'WebGPU' }, expected: 'error|NO_WEB_PLATFORM' },
  { scenario: 'ERROR: an unknown platform', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'NoSuchPlatform' }, expected: 'error|PLATFORM_NOT_FOUND' },
  { scenario: 'ERROR: a material that does not load', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Linux', materials: [`${DIR}/M_None.M_None`] }, expected: 'error|ASSET_NOT_FOUND' },

  // === verify_xr / configure_xr ===
  { scenario: 'Setup: a pawn', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_XrPawn', savePath: DIR, blueprintType: 'Pawn' }, expected: 'success' },
  { scenario: 'Setup: its camera not following the headset', toolName: 'manage_blueprint', arguments: { action: 'add_scs_component', blueprintPath: PAWN, componentClass: 'CameraComponent', componentName: 'Head', properties: { bLockToHmd: false } }, expected: 'success' },
  { scenario: 'Setup: a game mode that plays it', toolName: 'manage_networking', arguments: { action: 'create_game_mode', name: 'GM_Xr', path: DIR, parentClass: '/Script/Engine.GameModeBase', defaultPawnClass: `${PAWN}.BP_XrPawn_C`, save: true }, expected: 'success' },
  { scenario: 'Setup: the level plays it', toolName: 'manage_level', arguments: { action: 'set_world_settings', gameMode: `${MODE}.GM_Xr_C` }, expected: 'success' },
  { scenario: 'VERIFY: a desktop headset', toolName: 'system_control', arguments: { action: 'verify_xr', platform: 'Linux' }, expected: 'success', assertions: [
    { path: `${R}.pawn`, equals: `${PAWN}.BP_XrPawn_C`, label: 'the level\'s pawn' },
    { path: `${R}.cameras`, equals: 1, label: 'one camera' },
    { path: `${R}.problems`, includesObject: { check: 'camera_not_locked_to_hmd', count: 1 }, label: 'camera_not_locked_to_hmd' },
    { path: `${R}.problems`, includesObject: { check: 'no_xr_runtime' }, label: 'no_xr_runtime' },
    { path: `${R}.problems`, includesObject: { check: 'stereo_two_passes', count: 1 }, label: 'two passes' },
    { path: `${R}.problems`, includesObject: { check: 'motion_blur_on' }, label: 'motion_blur_on' },
    { path: `${R}.notes`, includesObject: { check: 'no_motion_controllers' }, label: 'no_motion_controllers' },
    { path: `${R}.frameBudgetMs`, approximately: 11.11, tolerance: 0.01, label: '90 Hz' }] },
  { scenario: 'VERIFY: a stand-alone headset at 72 Hz', toolName: 'system_control', arguments: { action: 'verify_xr', platform: 'Android', refreshHz: 72 }, expected: 'success', assertions: [
    { path: `${R}.mobile`, equals: true, label: 'mobile' },
    { path: `${R}.problems`, includesObject: { check: 'stereo_two_passes', count: 1 }, label: 'multi-view off' },
    { path: `${R}.frameBudgetMs`, approximately: 13.89, tolerance: 0.01, label: '72 Hz' }] },
  { scenario: 'VERIFY: through the stand-alone OpenXR device profile', toolName: 'system_control', arguments: { action: 'verify_xr', platform: 'Android', deviceProfile: 'Android_OpenXR' }, expected: 'success', assertions: [
    { path: `${R}.deviceProfile`, equals: 'Android_OpenXR', label: 'that profile' },
    { path: `${R}.startInVR`, equals: true, label: 'the profile forces stereo at start' },
    { path: `${R}.settingSources`, exists: true, label: 'sources listed' },
    { path: `${R}.problems`, length: 3, label: 'multi-view on there: the runtime, the camera and motion blur left' }] },
  { scenario: 'ERROR: a device profile the platform does not have', toolName: 'system_control', arguments: { action: 'verify_xr', platform: 'Android', deviceProfile: 'NoSuchProfile' }, expected: 'error|DEVICE_PROFILE_NOT_FOUND' },
  { scenario: 'VERIFY: Android through its low profile', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Android', deviceProfile: 'Android_Low', compileMaterials: false }, expected: 'success', assertions: [
    { path: `${R}.deviceProfile`, equals: 'Android_Low', label: 'that profile' }] },
  { scenario: 'ERROR: verify_platform with a profile of another platform', toolName: 'system_control', arguments: { action: 'verify_platform', platform: 'Linux', deviceProfile: 'Android_Low', compileMaterials: false }, expected: 'error|DEVICE_PROFILE_NOT_FOUND' },
  { scenario: 'Setup: a HUD widget', toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', name: 'WBP_XrHud', path: DIR, parentClass: 'UserWidget' }, expected: 'success' },
  { scenario: 'Setup: the pawn adds a widget to the viewport', toolName: 'manage_blueprint', arguments: { action: 'build_graph', blueprintPath: PAWN, graphName: 'EventGraph', operations: [{ edit: 'create_node', id: 'show', nodeType: 'CallFunction', memberName: 'AddToViewport', memberClass: '/Script/UMG.UserWidget' }] }, expected: 'success' },
  { scenario: 'Setup: and carries a screen-space widget component', toolName: 'manage_blueprint', arguments: { action: 'add_scs_component', blueprintPath: PAWN, componentClass: 'WidgetComponent', componentName: 'Nameplate', properties: { Space: 'Screen' } }, expected: 'success' },
  { scenario: 'VERIFY: UI the headset never shows', toolName: 'system_control', arguments: { action: 'verify_xr', platform: 'Linux', maxBlueprints: 1000 }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'screen_space_ui' }, label: 'the viewport call and the screen-space component' },
    { path: `${R}.blueprintsScanned`, gte: 1, label: 'UMG Blueprints read' }] },
  { scenario: 'Setup: a hand', toolName: 'manage_blueprint', arguments: { action: 'add_scs_component', blueprintPath: PAWN, componentClass: 'MotionControllerComponent', componentName: 'LeftHand' }, expected: 'success' },
  { scenario: 'CREATE: the XR template\'s settings', toolName: 'system_control', arguments: { action: 'configure_xr', platform: 'Linux', forwardShading: true, msaa: true, startInVR: true, refreshHz: 120 }, expected: 'success', assertions: [
    { path: `${R}.frameBudgetMs`, approximately: 8.33, tolerance: 0.01, label: '120 Hz' },
    { path: `${R}.changed`, includesObject: { setting: 'vr.InstancedStereo', to: 'True' }, label: 'instanced stereo written' },
    { path: `${R}.changed`, includesObject: { setting: 'bStartInVR', to: 'True' }, label: 'Start in VR written' },
    { path: `${R}.restartRequired`, equals: true, label: 'restart' },
    { path: `${R}.motionControllers`, equals: 1, label: 'the hand' },
    { path: `${R}.problems`, length: 3, label: 'only the runtime, the camera and the screen-space UI left' },
    { path: `${R}.notes`, length: 1, label: 'only no headset left' }] },
  { scenario: 'VERIFY: Android reads the same lines', toolName: 'system_control', arguments: { action: 'verify_xr', platform: 'Android' }, expected: 'success', assertions: [
    { path: `${R}.problems`, length: 3, label: 'multi-view and motion blur fixed there too' }] },
  { scenario: 'CREATE: back to the engine defaults', toolName: 'system_control', arguments: { action: 'configure_xr', platform: 'Linux', oneEyePass: false, motionBlur: true, forwardShading: false, startInVR: false }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'stereo_two_passes' }, label: 'two passes again' }] },
  { scenario: 'CREATE: the OpenXR plugin on in the project', toolName: 'system_control', arguments: { action: 'configure_xr', enableOpenXR: true }, expected: 'success', assertions: [
    { path: `${R}.changed`, includesObject: { setting: 'OpenXR', to: 'enabled' }, label: 'enabled in the .uproject' }] },
  { scenario: 'CREATE: and off again', toolName: 'system_control', arguments: { action: 'configure_xr', oneEyePass: false, motionBlur: true, enableOpenXR: false }, expected: 'success', assertions: [
    { path: `${R}.changed`, includesObject: { setting: 'OpenXR', to: 'disabled' }, label: 'disabled' }] },
  renderer('r.AntiAliasingMethod', '4'),
  renderer('r.Mobile.AntiAliasing', '2'),
  { scenario: 'Cleanup: the level\'s game mode', toolName: 'manage_level', arguments: { action: 'set_world_settings', gameMode: '/Script/Engine.GameModeBase' }, expected: 'success' },
  { scenario: 'Cleanup: the cube', toolName: 'control_actor', arguments: { action: 'delete', actorName: ACTOR }, expected: 'success' },
  { scenario: 'Cleanup: the test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('platform-readiness', testCases);

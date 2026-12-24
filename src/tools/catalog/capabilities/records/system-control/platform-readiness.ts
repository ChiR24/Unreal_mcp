/**
 * Platform, XR and build distribution records (4 actions), answered by the EngineWireInfra domain pack
 * (plugins/EngineWire/Source/EngineWireInfra/Private/Platform/, Xr/ and Build/): verify_platform, verify_xr, configure_xr,
 * verify_build_distribution.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const PT = 'system_control';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const STRINGS = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const MAP = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const str = (description: string): JsonObject => ({ type: 'string', description });
const num = (description: string): JsonObject => ({ type: 'number', description });
const bool = (description: string): JsonObject => ({ type: 'boolean', description });

const PLATFORM_PROBLEMS = 'no_targeted_shader_platform, sdk_not_installed, material_compile_error, lumen_unsupported, lumen_forward_shading';
const PLATFORM_NOTES = 'no_platform_support, shader_format_missing, material_timed_out, lumen_uses_built_lighting, lumen_reflections_unsupported, virtual_shadows_unsupported, ray_tracing_unsupported, mobile_deferred, nanite_fallback';
const PLATFORM_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems', 'not_compiled'], description: 'ok: the project cooks for the platform and renders there as set. not_compiled: materials were asked for but this editor can compile none of the targeted shader platforms (shader_format_missing), or the time ran out on some materials (material_timed_out: raise timeoutSeconds), so not everything was proven.' },
  problems: ROWS(`Each problem: check (${PLATFORM_PROBLEMS}), count, text, at (shader platforms, materials as "<material> @ <shader platform>: <first error>", meshes).`),
  notes: ROWS(`Worth knowing: ${PLATFORM_NOTES}; check, count, text, at.`),
  platform: str('The platform judged.'),
  targetPlatform: bool('Whether this editor has a target platform for it (its platform support installed); false: its shader platforms come from its preview platforms.'),
  sdkInstalled: bool('Whether its SDK is installed on this machine (with a target platform only).'),
  sdkDocs: str('Where its SDK installation is documented, when the engine says.'),
  shaderPlatforms: ROWS('Each shader platform the platform has: name, format, featureLevel, targeted (the project builds for it), canCompile (this editor has its shader compiler), mobile, nanite, lumen, virtualShadows, rayTracing (what the engine\'s shader platform table says it supports).'),
  settings: MAP('The renderer settings as the platform\'s config has them, by console variable (r.DynamicGlobalIlluminationMethod, r.ReflectionMethod, r.Shadow.Virtual.Enable, r.RayTracing, r.Nanite.ProjectEnabled, r.AllowStaticLighting, r.Mobile.ShadingPath, r.ForwardShading).'),
  deviceProfile: str('The device profile the settings were read through (empty: none by that name).'),
  settingSources: MAP('Where each setting came from, by console variable: deviceProfile (the profile runs it, as the engine emulates the platform: its CVars, its parents\' and its scalability levels expanded), config (the platform\'s ini) or default.'),
  builtLighting: bool('Whether the editor level has built lighting.'),
  naniteMeshes: num('Nanite meshes the editor level uses.'),
  naniteFallbackTriangles: num('Their fallback meshes\' triangles together: what a platform without Nanite draws instead.'),
  materialsChecked: bool('Whether materials were compiled.'),
  materials: ROWS('Each material compiled for each targeted shader platform: material, shaderPlatform, status (compiled, failed, timed_out), errors, and when compiled samplers, pixelTextureSamples, vertexTextureSamples, pixelInstructions (the most of its pixel shaders; 0 where the shader compiler reports none).'),
};

const XR_PROBLEMS = 'no_xr_runtime, stereo_two_passes, motion_blur_on, camera_not_locked_to_hmd, screen_space_ui';
const XR_NOTES = 'native_hud, no_pawn, no_camera_on_pawn, no_motion_controllers, temporal_anti_aliasing, deferred_shading, lumen_at_xr_rate, not_start_in_vr, no_hmd_connected';
const XR_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: a headset can open the game, both eyes render in one pass and the view follows the head with nothing smearing it.' },
  problems: ROWS(`Each problem: check (${XR_PROBLEMS}), count, text, at (settings, cameras, "<Blueprint package>: <graph> calls AddToViewport", HUD classes, widget components).`),
  notes: ROWS(`Worth knowing: ${XR_NOTES}; check, count, text, at.`),
  platform: str('The platform judged.'),
  mobile: bool('Whether it renders through a mobile shader platform (stand-alone headsets): mobile multi-view and the mobile settings apply.'),
  xrPlugins: STRINGS('Enabled plugins of the Virtual Reality category.'),
  runtimes: STRINGS('Enabled XR runtime plugins: those with an HMD module (OpenXR, a vendor\'s).'),
  hmdConnected: bool('Whether an XR system runs in this editor (the engine starts one only with a headset found).'),
  activeXrSystem: str('The XR system running, when one does.'),
  startInVR: bool('Whether the game starts in VR.'),
  pawn: str('The player pawn class the editor level\'s game mode spawns.'),
  cameras: num('Its cameras.'),
  motionControllers: num('Its motion controller components.'),
  settings: MAP('The XR-relevant settings as the platform\'s config has them, by console variable (vr.InstancedStereo, vr.MobileMultiView, r.ForwardShading, r.AntiAliasingMethod, r.MSAACount, r.DefaultFeature.MotionBlur, r.Mobile.AntiAliasing, r.DynamicGlobalIlluminationMethod, r.Mobile.ShadingPath).'),
  refreshHz: num('The headset refresh rate judged for.'),
  blueprintsScanned: num('Project Blueprints using UMG read for screen-space UI calls.'),
  deviceProfile: str('The device profile the settings were read through (empty: the platform has none by that name).'),
  settingSources: MAP('Where each setting came from, by console variable: deviceProfile, config or default.'),
  frameBudgetMs: num('The frame time that rate allows (1000 / refreshHz).'),
};
const XR_IN: Record<string, JsonObject> = {
  platform: str('The platform to judge for (Windows for PC headsets, Android for stand-alone ones); left out, the one the editor runs on.'),
  refreshHz: num('The headset refresh rate (30-240, default 90).'),
  deviceProfile: str('The device profile to read the settings through (Android_High, Oculus_Quest2...); left out, the platform\'s base profile (named after it). One the platform does not have is refused DEVICE_PROFILE_NOT_FOUND.'),
  maxBlueprints: num('At most this many project Blueprints using UMG are read for screen-space UI (1-5000, default 500).'),
};

export const PLATFORM_READINESS_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: PT, action: 'verify_platform', domain: 'project', family: 'build',
    topics: ['platform readiness', 'mobile ship check', 'will it run on android', 'cross platform shader compile', 'materials fail on mobile', 'nanite lumen on mobile', 'console port check', 'webgpu wasm'],
    summary: 'Check the project for a target platform as its cook sees it. Its shader platforms (Android: Vulkan and OpenGL ES3.1, say) come from the editor\'s target platform for it, else from its preview platforms and the project\'s switches for them, each with what the engine\'s shader platform table says it supports (Nanite, Lumen, virtual shadow maps, ray tracing, its feature level). The renderer settings are read through the platform\'s own config and then a device profile of it (the base one unless named), as the engine emulates that device: its CVars, its parents\' and its scalability levels expanded, so Lumen set where a targeted shader platform cannot run it is a problem unless the level has built lighting, and virtual shadows, ray tracing and Nanite meshes that fall back there are noted with the fallback triangles drawn instead. Every material the editor level uses (or those named) is compiled for each targeted shader platform the way the cook compiles it, on the shader workers, and judged by its compile errors, with its samplers, texture samples and pixel shader instructions. Also problems: nothing targeted, the platform\'s SDK missing. A call still running at the transport\'s answer window is answered with its task (manage_tools get_task_result). Unreal Engine 5 has no web target (WebGPU or WebAssembly), so platform Web is refused NO_WEB_PLATFORM. Changes nothing.',
    whenToUse: ['Before porting or packaging for another platform (mobile, console, another desktop RHI): which materials fail to compile there and which rendering features it lacks.'],
    whenNotToUse: ['Budget checks per platform (audit_budgets); XR settings (verify_xr); packaging itself (package_project).'],
    inputProps: {
      platform: str('The platform (Android, IOS, Windows, Linux, Mac...), as the engine names it.'),
      deviceProfile: str('The device profile to read the settings through (Android_Low, Android_High...); left out, the platform\'s base profile (named after it). One the platform does not have is refused DEVICE_PROFILE_NOT_FOUND.'),
      compileMaterials: bool('Compile the materials for each targeted shader platform (default true); false judges features and settings only, at once.'),
      materials: STRINGS('Materials or material instances to compile, by path; left out, those the editor level draws with.'),
      maxMaterials: num('At most this many of the level\'s materials (1-200, default 25).'),
      qualityLevel: { type: 'string', enum: ['low', 'medium', 'high', 'epic'], description: 'The material quality level compiled (default high).' },
      timeoutSeconds: num('Time the compiles may take (5-900, default 180); those still running are reported as timed out.'),
    },
    required: ['platform'],
    outputProps: PLATFORM_OUT, outputRequired: ['verdict', 'platform', 'shaderPlatforms'],
    effect: 'read', costLatency: 'long-running', behavior: { longRunning: true },
    exampleInput: { action: 'verify_platform', platform: 'Android' },
    exampleOutput: { success: true, message: 'Platform Android checked (3 shader platforms, 24 material compiles): problems.', verdict: 'problems', platform: 'Android', shaderPlatforms: [{ name: 'VULKAN_ES3_1_ANDROID', format: 'SF_VULKAN_ES31_ANDROID', featureLevel: 'ES3_1', targeted: true, canCompile: true, mobile: true, nanite: false, lumen: false, virtualShadows: false, rayTracing: false }], problems: [{ check: 'material_compile_error', count: 1, text: 'Materials that fail to compile for a targeted shader platform: the cook fails them and the game draws the default material.', at: ['/Game/M_Water.M_Water @ VULKAN_ES3_1_ANDROID: Too many samplers'] }] },
  }),
  buildCoreRecord({
    parentTool: PT, action: 'verify_xr', domain: 'project', family: 'build',
    topics: ['vr readiness', 'xr check', 'openxr setup check', 'quest ready', 'instanced stereo', 'vr comfort settings', 'motion controllers on pawn'],
    summary: 'Check the project for a headset on a platform. Problems: no XR runtime plugin enabled (OpenXR or a vendor\'s, one carrying an HMD module), UI in screen space that a headset never shows (project Blueprints calling AddToViewport or AddToPlayerScreen, a HUD drawing on its canvas, screen-space widget components on the pawn; C++ calls are not read), stereo rendered in two passes where the platform\'s shader platforms can do one (instanced stereo on desktop, mobile multi-view on mobile), motion blur on (it smears against head motion), player pawn cameras not locked to the headset. Notes: no pawn, no camera or no motion controllers on it, temporal anti-aliasing (blurs in a headset), deferred shading (forward is cheaper per eye and what MSAA needs), Lumen at headset rates, Start in VR off, no XR system running here (no headset found when the editor started). Settings are read through the platform\'s config and a device profile of it (settingSources says which); frameBudgetMs is the frame the refresh rate allows. A platform this engine does not know is refused (PLATFORM_NOT_FOUND). Changes nothing.',
    whenToUse: ['Before shipping or testing a VR or XR game: is the project set up for a headset.'],
    whenNotToUse: ['Fixing the settings (configure_xr); other platforms\' readiness (verify_platform).'],
    inputProps: XR_IN,
    outputProps: XR_OUT, outputRequired: ['verdict', 'platform'],
    effect: 'read', costLatency: 'interactive',
    exampleInput: { action: 'verify_xr', platform: 'Android', refreshHz: 72 },
    exampleOutput: { success: true, message: 'XR checked for Android (1 runtimes): ok.', verdict: 'ok', platform: 'Android', mobile: true, runtimes: ['OpenXR'], frameBudgetMs: 13.89 },
  }),
  buildCoreRecord({
    parentTool: PT, action: 'configure_xr', domain: 'project', family: 'build',
    topics: ['set up vr project', 'enable openxr', 'turn on instanced stereo', 'vr msaa forward shading', 'start in vr'],
    summary: 'Set the XR template\'s choices in the project: stereo in one pass (vr.InstancedStereo and vr.MobileMultiView, oneEyePass default true) and motion blur off (motionBlur default false), always written, and on request forward shading, MSAA (4x; mobile MSAA too), Start in VR and the OpenXR plugin. The lines go to DefaultEngine.ini (renderer settings) and DefaultGame.ini (Start in VR), each written in place and read back; the plugin goes in the .uproject. Answers with verify_xr\'s checks read through the platform\'s config, so a platform ini overriding a line still shows, and changed. These take effect when the editor restarts (restartRequired). All or nothing: a write that fails puts back the files, config values and descriptor written before it. Refusals: PERSIST_FAILED (a file could not be written), PLUGIN_ENABLE_FAILED, PLATFORM_NOT_FOUND (a platform this engine does not know), PATH_NOT_PERMITTED (a path-restricted caller: the project config is outside its paths).',
    whenToUse: ['verify_xr reported settings to fix, or a project is being set up for VR or XR.'],
    whenNotToUse: ['Only checking (verify_xr).'],
    inputProps: {
      ...XR_IN,
      oneEyePass: bool('Render both eyes in one pass (default true; false writes it off).'),
      motionBlur: bool('Motion blur on by default (default false: written off).'),
      forwardShading: bool('Forward (true) or deferred (false) shading; left out, unchanged.'),
      msaa: bool('MSAA 4x as the anti-aliasing (desktop needs forward shading for it); left out, unchanged.'),
      startInVR: bool('Start the game in VR; left out, unchanged.'),
      enableOpenXR: bool('Enable (true) or disable (false) the OpenXR plugin in the project\'s .uproject; left out, unchanged.'),
    },
    outputProps: { ...XR_OUT, changed: ROWS('Each line set: setting, to.'), restartRequired: bool('Whether the editor must restart for them to apply.') },
    outputRequired: ['verdict', 'changed'],
    effect: 'write', costLatency: 'interactive',
    exampleInput: { action: 'configure_xr', forwardShading: true, msaa: true, startInVR: true, enableOpenXR: true },
    exampleOutput: { success: true, message: 'XR settings written for Windows (8 changed, restart to apply): ok.', verdict: 'ok', changed: [{ setting: 'vr.InstancedStereo', to: 'True' }], restartRequired: true },
  }),
  buildCoreRecord({
    parentTool: PT, action: 'verify_build_distribution', domain: 'project', family: 'build',
    topics: ['horde setup check', 'uba remote build', 'unreal build accelerator', 'distributed shader compile', 'why are shaders compiling locally', 'buildconfiguration.xml', 'xge fastbuild'],
    summary: 'Check where code builds and shader compiles run. UnrealBuildTool runs compile actions through the Unreal Build Accelerator (UBA), locally or on remote helpers a Horde server lends (or through XGE, FASTBuild, SN-DBS); the editor sends shader compiles to the best supported distributed build controller (UBA, then XGE, then any other). Both read the same UBA/Horde settings, resolved here as the engine resolves them and with where each value came from: BuildConfiguration.xml files (engine, ProgramData, AppData, LocalAppData, Documents, later ones winning; the project\'s file reaches UnrealBuildTool only), then the Engine ini ([UbaController] Providers naming a [Uba.Provider.Horde...] section with Enabled, ServerUrl, Pool...), then the command line. The Horde server named is asked for its info (GET /api/v1/server/info) to see it answers. Problems: horde_without_server, horde_unreachable, uba_controller_off (the plugin shaders reach Horde through), ubt_uba_off, ubt_remote_off, force_remote_without_helpers (bForceBuildAllRemote with no Horde: the build hangs). Notes: distribution_off, build_machines_only, shader_distribution_disabled, relay_implies_aes, deprecated_enabled_key, restart_to_apply (the engine reads these at start), project_xml_ubt_only. A Horde token is reported as set or not, never shown. Changes nothing.',
    whenToUse: ['Builds or shader compiles are slow and should use Horde or UBA helpers, or after setting up a Horde server: is it reached.'],
    whenNotToUse: ['Compiling or packaging itself (system_control build or package_project).'],
    inputProps: {
      probe: bool('Ask the Horde server named for its info (default true).'),
      timeoutSeconds: num('How long the probe may wait (1-30, default 5).'),
    },
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: nothing leaves distribution on but unable to help, or hangs a build.' },
      problems: ROWS('Each problem: check, count, text, at (the server, the file a setting came from).'),
      notes: ROWS('Worth knowing; check, count, text, at.'),
      hordeEnabled: bool('Whether the selected Horde provider is enabled (True, or BuildMachineOnly on a build machine).'),
      horde: MAP('The editor\'s UBA/Horde settings by name (Provider, Enabled, Server, Pool, Cluster, ConnectionMode, Encryption, MaxCores, MaxWorkers), each {value, source}: a BuildConfiguration.xml path, INI, CMD or default.'),
      tokenSet: bool('Whether a Horde token is configured (its value is never read out).'),
      buildMachine: bool('Whether this is a build machine (-BUILDMACHINE).'),
      ubt: MAP('UnrealBuildTool\'s settings from the XML files, by section.key (BuildConfiguration.bAllowUBAExecutor, bAllowXGE, bAllowFASTBuild, bAllowSNDBS, MaxParallelActions; UnrealBuildAccelerator.bDisableRemote, bForceBuildAllRemote, MaxWorkers, bDisableHorde, bLinkRemote; Horde.Server...), each {value, source}.'),
      xmlFiles: STRINGS('The BuildConfiguration.xml files read.'),
      controllers: ROWS('The distributed build controllers this editor registers: name, supported.'),
      shaderController: str('The controller shader compiles go to (empty: local workers only).'),
      ubaControllerPlugin: bool('Whether the UbaController plugin is enabled.'),
      probe: MAP('The Horde probe: probed, reachable, httpStatus, serverVersion, error.'),
    },
    outputRequired: ['verdict', 'hordeEnabled', 'horde'],
    effect: 'read', costLatency: 'interactive',
    exampleInput: { action: 'verify_build_distribution' },
    exampleOutput: { success: true, message: 'Build distribution checked (Horde enabled, shaders through UBA): problems.', verdict: 'problems', hordeEnabled: true, horde: { Server: { value: 'https://horde.studio.example', source: 'INI' } }, problems: [{ check: 'horde_unreachable', count: 1, text: 'The Horde server does not answer...', at: ['https://horde.studio.example'] }] },
  }),
];

// src/tools/catalog/capabilities/records/held-callers.ts
//
// What a caller held to content paths (a scoped token with AllowedPathPrefixes) may do with each capability, as
// policy.heldCallers. A capability that names a content path is held by the pre-queue gate's path checks, and what it
// changes in the open world by the held worlds and the write barrier. One that changes something and names no content
// path has nothing for those checks to see, so it declares here what it does:
//   - refused: it acts on the whole editor or project: settings, preferences and config files the project keeps,
//     plugins and the .uproject, code, tests, builds and processes, the editor itself, files outside content that other
//     callers share, the tools every caller sees, or the records of every caller's work. The gate refuses it to a held
//     caller (PATH_NOT_PERMITTED) before it is queued.
//   - confined: what it changes is the caller's own: actors and content the gate, the held worlds, the checked actor
//     finders and the write barrier keep to its paths, display settings the action itself names, and the viewport, or
//     state kept per caller.
//     `actions` and `params` name the folded actions, and the parameters, that still act on the whole editor or project.
// Every record that changes something and declares no content-path parameter must be listed (held-callers.test.ts
// holds the catalogue to it), and the gate refuses an unlisted one to a held caller (McpPrequeueRecordPolicy.cpp), so a
// new one cannot reach a held caller without saying which it is. So must a folded family one of whose variants declares
// none: the gate judges the variant a call runs, whose own parameters are all it reads, so a path another variant
// declares holds nothing of what this one does. A record that does declare one may be listed too, when it acts on the
// whole editor beside its path (remove_build_output, configure_iris) or reads what every caller did.

import type { CapabilityRecordSource } from '../model.js';

type Narrowed = { readonly actions?: readonly string[]; readonly params?: readonly string[] };

const REFUSED: readonly string[] = [
  // Settings and config files the project keeps (Default*.ini, the budget manifest, the project thumbnail).
  'system_control.set_project_setting', 'system_control.configure_rendering', 'system_control.configure_xr',
  'system_control.set_budgets', 'system_control.set_project_thumbnail', 'manage_networking.add_legacy_mapping',
  'manage_networking.remove_legacy_mapping', 'manage_networking.configure_online_services',
  'manage_networking.configure_session', 'manage_gas.register_gameplay_tags',
  // Its paths only choose the Blueprints its reply checks: it sets the replication system for every caller.
  'manage_networking.configure_iris',
  // Plugins and the .uproject.
  'system_control.enable_plugin', 'system_control.create_plugin', 'system_control.remove_plugin',
  'system_control.set_game_feature_active', 'system_control.make_ugc_pack',
  // Code, tests, builds and processes that reach every package and file the editor can.
  'system_control.execute_python', 'system_control.create_cpp_class', 'system_control.edit_cpp_class',
  'system_control.remove_cpp_class', 'system_control.check_reload', 'system_control.run_build',
  'system_control.launch_build', 'system_control.package_project', 'system_control.bundle_pipeline_cache',
  'system_control.start_session', 'control_editor.invoke_reflected_function', 'control_editor.call_editor_tool',
  'control_editor.call_editor_tool_destructive', 'control_editor.run_play_tests', 'manage_level_structure.build_hlods',
  'build_environment.bake_lightmap', 'build_environment.build_lighting', 'manage_networking.make_hotfix',
  // The editor itself: a restart discards every caller's unsaved work.
  'control_editor.restart_editor',
  // Files outside content that every caller shares: cost models, USD files, layout statistics, play tests, replays,
  // captures, looks, storefront shots, save games, recipes, build output, object snapshots.
  'asset.calibrate_material_costs', 'asset.open_usd_stage', 'asset.sync_usd_stage', 'control_actor.learn_layout_style',
  'control_editor.delete_play_test', 'control_editor.start_recording', 'control_editor.stop_video_capture',
  'inspect.capture_look', 'inspect.compile_store_shots', 'inspect.delete_look', 'system_control.edit_save_game',
  'system_control.save_recipe', 'system_control.remove_build_output', 'manage_sequence.verify_replay',
  'system_control.snapshot_objects',
  // The tools every caller sees.
  'manage_tools.enable_tools', 'manage_tools.disable_tools', 'manage_tools.enable_category',
  'manage_tools.disable_category', 'manage_tools.reset',
  // Reads of what every caller did: agents and their branches, the receipt ledger (its entries, proofs and size),
  // save games, package jobs, profiling captures, Python runs, the traces write contracts are mined from.
  'system_control.agent_changes', 'system_control.read_ledger', 'system_control.prove_ledger',
  'system_control.verify_ledger',
  'system_control.list_save_games', 'system_control.package_status',
  'system_control.read_profile', 'system_control.list_capability_gaps', 'system_control.mine_write_contracts',
];

const NARROWED: Readonly<Record<string, Narrowed>> = {
  // Kept looks, Play tests and proof frames are files every caller shares; saveToProject and persist write
  // DefaultEngine.ini.
  'build_environment.audit_measured_material': { params: ['framesDir'] },
  'build_environment.compile_glass': { params: ['keepLook'] },
  'build_environment.compile_lighting_mood': { params: ['keepLook', 'keepPlayTest'] },
  'build_environment.compile_measured_material': { params: ['framesDir'] },
  'build_environment.compile_toon_look': { params: ['keepLook'] },
  'build_environment.compile_volumetric_lighting': { params: ['keepLook', 'keepPlayTest'] },
  'build_environment.configure_lighting': { params: ['saveToProject'] },
  'build_environment.configure_upscaler': { params: ['persist'] },
  // A Lightmass build covers every level.
  'build_environment.configure_lightmass': { actions: ['build_lighting_quality'] },
  // The editor's preferences, and the window setting they are saved with.
  'control_editor.configure_editor': { actions: ['set_preferences', 'restore_editor_window'] },
  // Players in processes of their own start game processes that load the level and content from disk, so every
  // caller's unsaved package must be saved first: whether it may start, and what is left to save, are other teams'.
  'control_editor.play': { params: ['separateProcesses'] },
  // all pauses, resumes or stops every sound the editor and a running game play, other teams' actors' among them,
  // and counts them; soundPath alone covers the sounds play_sound started of the caller's own sound.
  'manage_audio.stop_sound': { params: ['all'] },
  // A saved scenario is a file every caller shares; join starts a game process.
  'manage_level_structure.generate_scenario': { params: ['saveAs', 'replaceSaved', 'scenarioFile'] },
  'manage_networking.test_matchmaking': { params: ['join'] },
  // makeDefault writes the project's default game mode to DefaultEngine.ini, not to the Blueprint such a call names.
  'manage_networking.configure_game_mode': { params: ['makeDefault'] },
  // Voice settings are project config, and a mute goes through the editor-wide online subsystem.
  'manage_networking.configure_voice': { actions: ['configure_voice_settings', 'mute_player'] },
  // Demo settings are written to the engine ini; a demo recording is a file every caller shares.
  'sequence.replay.configure_demo_settings': { actions: ['configure_demo_settings'] },
  'sequence.replay.play_demo': { actions: ['start_demo_recording'] },
  // Scalability and the baseline are saved to the user settings; optimize_shaders recompiles every shader.
  'system_control.configure_performance': { actions: ['set_scalability', 'apply_baseline_settings', 'optimize_shaders'] },
  // The profiler is the process's own: one capture, a file outside content; a memory report runs memreport.
  'system_control.profile_performance': { actions: ['start_profiling', 'stop_profiling', 'generate_memory_report'] },
  // Folded families whose other variants name content paths. Revision control is the editor's: its provider, its
  // repository, and a commit of every changed file.
  'asset.source_control': { actions: ['source_control_enable', 'source_control_init', 'source_control_commit_all'] },
  // The Fab import queue is the editor's one (an operation id cancels any caller's import); a download fills a cache
  // outside content that every caller shares.
  'asset.import_marketplace_asset': { actions: ['cancel_fab_import', 'download_fab_asset'] },
  // The game net driver's rates are written to its class defaults and the engine ini.
  'manage_networking.configure_replication': { actions: ['configure_net_driver'] },
  // The Take Recorder is one panel and one recording for the editor.
  'sequence.take.configure_take_recorder': { actions: ['create_take_recorder_panel', 'stop_recording'] },
};

const CONFINED: readonly string[] = [
  'animation_physics.cleanup', 'animation_physics.edit_morph_target', 'animation_physics.setup_ragdoll',
  'animation_physics.test_collapse', 'asset.caption_assets', 'build_environment.assemble_modules',
  'build_environment.build_lane_graph', 'build_environment.compile_archviz_views',
  'build_environment.compile_city_block', 'build_environment.compile_vegetation',
  'build_environment.configure_atmosphere', 'build_environment.configure_post_process',
  'build_environment.configure_ray_tracing', 'build_environment.configure_scene_capture',
  'build_environment.configure_spline_meshes', 'build_environment.configure_water',
  'build_environment.configure_weather', 'build_environment.create_atmosphere_actor',
  'build_environment.create_buoyancy_component', 'build_environment.create_capture_actor',
  'build_environment.create_light', 'build_environment.create_lighting_setup',
  'build_environment.create_procedural_terrain', 'build_environment.create_sky_light',
  'build_environment.create_spline', 'build_environment.delete', 'build_environment.edit_spline',
  'build_environment.fit_buoyancy', 'build_environment.remove_spline_point', 'build_environment.set_light_channel',
  'control_actor.add_tag', 'control_actor.align_actors', 'control_actor.apply_force',
  'control_actor.arrange_by_relations', 'control_actor.attach', 'control_actor.call_actor_function',
  'control_actor.delete', 'control_actor.detach', 'control_actor.distribute_actors', 'control_actor.duplicate',
  'control_actor.edit_component', 'control_actor.fix_coplanar', 'control_actor.fix_placement',
  'control_actor.group_actors', 'control_actor.lock_actors', 'control_actor.randomize_transforms',
  'control_actor.rename', 'control_actor.set_actor_collision', 'control_actor.set_blueprint_variables',
  'control_actor.set_transform', 'control_actor.set_visibility', 'control_actor.settle_physics',
  'control_actor.snap_to_grid', 'control_actor.spawn', 'control_editor.console_command',
  'control_editor.create_bookmark', 'control_editor.explore_level', 'control_editor.play_through',
  'control_editor.playtest', 'control_editor.set_game_speed', 'control_editor.set_selected_actors', 'control_editor.simulate_input',
  'control_editor.undo', 'inspect.add_tag', 'inspect.create_snapshot', 'inspect.delete_object',
  'inspect.set_component_property', 'manage_ai.configure_navigation', 'manage_ai.create_nav_actor',
  'manage_ai.measure_racing_car', 'manage_ai.run_bot_playtest', 'manage_audio.control_sound_mix',
  'manage_audio.create_audio_actor', 'manage_audio.fade_sound', 'manage_audio.set_music_state',
  'manage_character.tune_gameplay_camera', 'manage_character.verify_gameplay_camera', 'manage_combat.apply_damage',
  'manage_effect.activate', 'manage_effect.advance_simulation', 'manage_effect.cleanup',
  'manage_effect.create_dynamic_light', 'manage_effect.create_effect', 'manage_effect.debug_shape',
  'manage_geometry.array_mesh', 'manage_geometry.boolean_mesh', 'manage_geometry.configure_mesh_collision',
  'manage_geometry.configure_mesh_lods', 'manage_geometry.create_primitive', 'manage_geometry.deform_mesh',
  'manage_geometry.edit_dynamic_mesh', 'manage_geometry.edit_uvs', 'manage_geometry.mirror',
  'manage_geometry.model_mesh', 'manage_geometry.optimize_mesh', 'manage_level.create_light',
  'manage_level_structure.configure_level_streaming', 'manage_level_structure.create_level_structure',
  'manage_level_structure.create_volume', 'manage_level_structure.generate_dungeon',
  'manage_level_structure.remove_volume', 'manage_level_structure.set_volume_properties',
  'manage_networking.add_local_player', 'manage_networking.configure_player_start', 'manage_networking.host_lan_server',
  'manage_networking.remove_local_player', 'manage_networking.set_owner', 'manage_networking.test_corrections',
  'manage_networking.test_rollback', 'manage_pcg.edit_pcg_graph', 'manage_sequence.bind_live_link_subject',
  'manage_sequence.fix_replay_coverage', 'manage_sequence.verify_photo_mode', 'manage_tools.cancel_task',
  'manage_tools.revoke_consent_window', 'sequence.cinematic.configure_cinematic', 'sequence.mrq.cancel_render',
  'sequence.mrq.configure_render_job', 'sequence.mrq.create_render_job', 'sequence.planner.frame_shot',
  'system_control.allocate_budgets', 'system_control.branch', 'system_control.configure_display',
  'system_control.console_command', 'system_control.create_widget', 'system_control.fit_frame_budget',
  'system_control.lease', 'system_control.lumen_update_scene', 'system_control.rollback_agent',
  'system_control.run_recipe', 'system_control.run_script', 'system_control.subscribe',
];

// The keys the gate reads as content paths (Foundation/McpCapabilityPathScan.cpp, IsPathParameterKey); the unit test
// path_gate_whole_editor_contracts.test.ts holds the two lists equal.
export const CONTENT_PATH_KEYS: readonly string[] = [
  'path', 'paths', 'folder', 'folderpath', 'packagepath', 'packagename', 'assetpath', 'assetpaths', 'assetfolder',
  'sourcepath', 'sourceassetpath', 'sourcefolder', 'sourcedirectory', 'destinationpath', 'destinationassetpath',
  'destinationfolder', 'destinationdirectory', 'destpath', 'destfolder', 'targetpath', 'targetfolder', 'targetdirectory',
  'savepath', 'savedirectory', 'directory', 'directorypath', 'parentpath', 'contentpath', 'contentfolder', 'outputpath',
  'outputfolder', 'outputdirectory', 'exportpath', 'importpath', 'basepath', 'rootpath', 'newpath', 'oldpath', 'frompath',
  'topath', 'blueprintpath', 'blueprintassetpath', 'widgetpath', 'levelpath', 'levelassetpath', 'sublevelpath', 'worldpath',
  'mappath', 'hlodlayerpath', 'datalayerassetpath', 'materialpath', 'meshpath', 'staticmeshpath', 'skeletalmeshpath',
  'skeletonpath', 'physicsassetpath', 'animationpath', 'animpath', 'texturepath', 'rendertargetpath', 'sequencepath',
  'audiopath', 'soundpath', 'niagarapath', 'curvepath', 'datatablepath', 'structpath', 'enumpath', 'wheelclasspath',
  'soundclasspath', 'parentconfigpath',
];
export const NOT_CONTENT_PATH_KEYS: readonly string[] = [
  'propertypath', 'objectpath', 'objectpaths', 'classpath', 'componentpath', 'actorpath', 'trackpath', 'categorypath',
  'filepath', 'filepaths', 'configpath', 'cpppath', 'headerpath', 'logpath', 'projectpath', 'buildpath', 'indexpath',
  'heightmappath', 'imagepath', 'screenshotpath', 'snapshotpath', 'reportpath', 'subpath', 'externalpath', 'subfolder',
];

/** Whether the gate reads the key as a content path, as IsPathParameterKey does. */
export function isContentPathKey(key: string): boolean {
  const lower = key.toLowerCase();
  if (CONTENT_PATH_KEYS.includes(lower)) return true;
  if (!/(?:path|paths|folder)$/u.test(lower)) return false;
  return !NOT_CONTENT_PATH_KEYS.some((suffix) => lower.endsWith(suffix));
}

/**
 * Whether a record changes something and what can run names no content path: then it must say what a held caller may
 * do. A folded family runs one variant, which reads only the parameters it declares (routing.dispatchBy.declaredBy), so
 * one variant naming no content path is enough, as the gate judges the variant a call dispatches
 * (McpPrequeueRecordPolicy.cpp, DispatchedParams).
 */
export function needsHeldStance(source: CapabilityRecordSource): boolean {
  const { requiredScope } = source.policy;
  if (requiredScope === 'admin' || (source.behavior.effect === 'read' && requiredScope === 'read')) return false;
  const properties = source.schemas.input.properties;
  const keys = properties !== null && typeof properties === 'object' ? Object.keys(properties) : [];
  const dispatchBy = source.routing.dispatchBy;
  const declaredBy = dispatchBy?.declaredBy;
  if (!dispatchBy || !declaredBy || Object.keys(declaredBy).length === 0) return !keys.some(isContentPathKey);
  return Object.keys(dispatchBy.actions).some((variant) =>
    !keys.some((key) => isContentPathKey(key) && (declaredBy[key] === undefined || declaredBy[key].includes(variant))));
}

const STANCES: ReadonlyMap<string, { stance: 'confined' | 'refused' } & Narrowed> = (() => {
  const map = new Map<string, { stance: 'confined' | 'refused' } & Narrowed>();
  const add = (id: string, entry: { stance: 'confined' | 'refused' } & Narrowed): void => {
    if (map.has(id)) throw new TypeError(`${id} is listed twice in records/held-callers.ts`);
    map.set(id, entry);
  };
  for (const id of REFUSED) add(id, { stance: 'refused' });
  for (const [id, narrowed] of Object.entries(NARROWED)) add(id, { stance: 'confined', ...narrowed });
  for (const id of CONFINED) add(id, { stance: 'confined' });
  return map;
})();

/** The record with policy.heldCallers (and its refused actions and parameters) from this table. */
export function withHeldCallers(source: CapabilityRecordSource): CapabilityRecordSource {
  const entry = STANCES.get(source.id);
  if (!entry) return source;
  return {
    ...source,
    policy: {
      ...source.policy,
      heldCallers: entry.stance,
      ...(entry.actions ? { heldRefusedActions: entry.actions } : {}),
      ...(entry.params ? { heldRefusedParams: entry.params } : {}),
    },
  };
}

/** Every id the table names, for the test that holds each to a record. */
export const HELD_CALLER_IDS: readonly string[] = [...STANCES.keys()];

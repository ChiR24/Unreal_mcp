// src/tools/catalog/capabilities/records/intents.ts
//
// The intent families: the 12 verbs a request reduces to (world.query, verify.prove, ...), one per capability record
// as discovery.intent. search groups its page by them and filters on them, and describe lists them first, so a caller
// (a small model above all) first picks one of 12 verbs and then an action inside it, while every action keeps its own
// id and call. The family is derived here, from what a record does, so the 1,600-odd authored actions need no edit and
// a new action gets one by the same rules; a record that the rules place wrongly names its own in
// INTENT_BY_CAPABILITY.
//
// The rules, in order, the first that applies deciding:
//   1. INTENT_BY_CAPABILITY, for the records the rules below would misplace.
//   2. An action that proves something about the project (audit_, verify_, prove_, validate_, lint_, check_, test_,
//      a playtest) and changes nothing the project keeps is verify.prove, whatever its parent: a read, or a call that
//      runs only in Play, whose changes are to the running game and end with it.
//   3. The record's parent, split by family or action where one parent spans two verbs (animation_physics holds both
//      rigs and physics simulation; manage_asset holds both assets and materials).
//   4. A read under a parent whose verb is world.compile is world.query: it reads the world those actions build.

import type { CapabilityRecordSource } from '../model.js';
import { INTENT_FAMILIES, type IntentFamily } from '../constants.js';

/** Actions that verify: one named so that changes nothing the project keeps is verify.prove under any parent. */
const VERIFIER_ACTION = /^(?:audit|verify|prove|validate|lint|check|test)_|^run_map_check$|_playtest$/u;

/** Records the parent and verifier rules would misplace. */
const INTENT_BY_CAPABILITY: Readonly<Record<string, IntentFamily>> = {
  // Running the game to see a change hold is how a change is proved.
  'control_editor.play': 'verify.prove',
  'control_editor.playtest': 'verify.prove',
  'control_editor.fuzz_blueprint': 'verify.prove',
  'control_editor.explore_level': 'verify.prove',
  'control_editor.simulate_input': 'verify.prove',
  'control_editor.set_game_speed': 'verify.prove',
  'control_editor.start_recording': 'verify.prove',
  // A look captured, diffed, compared or deleted, and the Play tests a change leaves, prove what a change did to the game.
  'inspect.capture_look': 'verify.prove',
  'inspect.diff_look': 'verify.prove',
  'inspect.compare_images': 'verify.prove',
  'inspect.delete_look': 'verify.prove',
  'control_editor.run_play_tests': 'verify.prove',
  'control_editor.list_play_tests': 'verify.prove',
  'control_editor.delete_play_test': 'verify.prove',
  // Raw editor commands and reflected calls apply a change the catalog has no action for.
  'control_editor.console_command': 'patch.apply',
  'control_editor.call_editor_tool': 'patch.apply',
  'control_editor.call_editor_tool_destructive': 'patch.apply',
  'control_editor.invoke_reflected_function': 'patch.apply',
  'control_editor.configure_editor': 'session.commit',
  // Saving, undo, restarts and editor state the session keeps.
  'control_editor.save_all': 'session.commit',
  'control_editor.undo': 'session.commit',
  'control_editor.restart_editor': 'session.commit',
  'control_editor.close_asset': 'session.commit',
  'control_editor.open_level': 'session.commit',
  'control_editor.create_bookmark': 'session.commit',
  'control_editor.set_selected_actors': 'session.commit',
  'manage_level.save': 'session.commit',
  'inspect.create_snapshot': 'session.commit',
  'control_actor.create_snapshot': 'session.commit',
  'asset.source_control': 'session.commit',
  // A property write answers with its diff (the M3 patch receipts): the generic way to patch any object.
  'inspect.set_property': 'patch.apply',
  'inspect.set_component_property': 'patch.apply',
  'control_actor.call_actor_function': 'patch.apply',
  'inspect.add_tag': 'world.compile',
  'inspect.delete_object': 'world.compile',
  // Forces and settling simulate physics.
  'control_actor.apply_force': 'sim.compile',
  'control_actor.settle_physics': 'sim.compile',
  // Long operations run as MCP tasks: their status and result.
  'manage_tools.get_task_result': 'job.poll',
  'manage_tools.cancel_task': 'job.poll',
  'manage_tools.get_status': 'job.poll',
  'system_control.package_status': 'job.poll',
  'system_control.get_trace_status': 'job.poll',
  // Scripts, recipes, Python and console commands apply a whole change in one call.
  'system_control.run_script': 'patch.apply',
  'system_control.run_recipe': 'patch.apply',
  'system_control.save_recipe': 'patch.apply',
  'system_control.propose_recipe': 'patch.apply',
  'system_control.list_recipes': 'patch.apply',
  'system_control.execute_python': 'patch.apply',
  'system_control.console_command': 'patch.apply',
  // Rendering, display and scalability settings, and fitting a frame budget by them.
  'system_control.configure_rendering': 'render.compile',
  'system_control.configure_display': 'render.compile',
  'system_control.configure_performance': 'render.compile',
  'system_control.fit_frame_budget': 'render.compile',
  'system_control.lumen_update_scene': 'render.compile',
  'system_control.merge_actors': 'world.compile',
  'system_control.play_sound': 'audio.compile',
  // Reading the editor, its logs, traces and profiles.
  'system_control.screenshot': 'world.query',
  'system_control.read_log': 'world.query',
  'system_control.subscribe': 'world.query',
  'system_control.analyze_crashes': 'world.query',
  'system_control.start_session': 'world.query',
  'system_control.profile_performance': 'world.query',
  'system_control.read_profile': 'world.query',
  'system_control.list_output_files': 'world.query',
  'system_control.get_project_settings': 'world.query',
  'system_control.list_plugins': 'world.query',
  'system_control.get_plugin_info': 'world.query',
  'system_control.list_game_features': 'world.query',
  'system_control.list_save_games': 'world.query',
  // Project configuration, budgets and output files the session commits.
  'system_control.set_project_setting': 'session.commit',
  'system_control.set_project_thumbnail': 'session.commit',
  'system_control.get_budgets': 'session.commit',
  'system_control.set_budgets': 'session.commit',
  'system_control.delete_output_file': 'session.commit',
  'system_control.enable_plugin': 'session.commit',
  'system_control.remove_plugin': 'session.commit',
  // Materials and textures live under manage_asset; the plan's render.compile covers materials.
  'asset.edit_material_instance': 'render.compile',
  'asset.create_render_target': 'render.compile',
};

/** animation_physics actions that build a physics simulation rather than a rig or animation. */
const SIMULATION_ACTIONS: ReadonlySet<string> = new Set([
  'setup_physics_simulation', 'setup_ragdoll', 'create_physical_material', 'configure_vehicle', 'edit_physics_asset',
  'bind_cloth_to_skeletal_mesh',
]);

/** The verb of each parent tool's actions, where one verb covers them (rule 3). */
const INTENT_BY_PARENT: Readonly<Record<string, IntentFamily>> = {
  inspect: 'world.query',
  control_actor: 'world.compile',
  manage_level: 'world.compile',
  manage_level_structure: 'world.compile',
  manage_pcg: 'world.compile',
  build_environment: 'world.compile',
  manage_asset: 'asset.compile',
  manage_geometry: 'asset.compile',
  animation_physics: 'rig.compile',
  manage_character: 'rig.compile',
  manage_effect: 'render.compile',
  manage_sequence: 'render.compile',
  manage_audio: 'audio.compile',
  manage_blueprint: 'logic.compile',
  manage_ai: 'logic.compile',
  manage_gas: 'logic.compile',
  manage_combat: 'logic.compile',
  manage_inventory: 'logic.compile',
  manage_interaction: 'logic.compile',
  manage_networking: 'logic.compile',
  system_control: 'logic.compile',
  control_editor: 'world.query',
  manage_tools: 'session.commit',
};

const actionOf = (source: CapabilityRecordSource): string => source.id.slice(source.id.lastIndexOf('.') + 1);

/** A read, or a call that runs only in Play: what it changes is the running game, which ends with Play. */
const keepsNothing = (source: CapabilityRecordSource): boolean =>
  source.behavior.effect === 'read'
  || (source.availability.editorStates.length > 0 && source.availability.editorStates.every((state) => state === 'pie'));

/** The intent family the rules give a record (see the file header). */
export function deriveIntent(source: CapabilityRecordSource): IntentFamily {
  const explicit = INTENT_BY_CAPABILITY[source.id];
  if (explicit) return explicit;
  const action = actionOf(source);
  const parent = source.routing.parentTool;
  if (keepsNothing(source) && VERIFIER_ACTION.test(action)) return 'verify.prove';
  if (parent === 'animation_physics' && SIMULATION_ACTIONS.has(action)) return 'sim.compile';
  if (parent === 'manage_asset' && source.discovery.family === 'authoring') return 'render.compile';
  const byParent = INTENT_BY_PARENT[parent];
  if (!byParent) throw new TypeError(`${source.id}: parent ${parent} has no intent family (records/intents.ts)`);
  if (byParent === 'world.compile' && source.behavior.effect === 'read') return 'world.query';
  return byParent;
}

/** The record with discovery.intent set: its own when it declares one, else what deriveIntent gives. */
export function withIntent(source: CapabilityRecordSource): CapabilityRecordSource {
  const declared = source.discovery.intent;
  if (declared !== undefined && !(INTENT_FAMILIES as readonly string[]).includes(declared)) {
    throw new TypeError(`${source.id}: discovery.intent ${declared} is not one of the ${INTENT_FAMILIES.length} intent families`);
  }
  return { ...source, discovery: { ...source.discovery, intent: declared ?? deriveIntent(source) } };
}

/** The records each explicit entry names, for the test that holds every entry to a record. */
export const INTENT_OVERRIDE_IDS: readonly string[] = Object.keys(INTENT_BY_CAPABILITY);

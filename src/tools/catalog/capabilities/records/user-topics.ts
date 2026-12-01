// The words a user asks with, for records whose builder takes no topics of their own: without them a record is found
// only by its action name and its prose, and a request in plain words ("delete a folder of assets") never reaches it.
// Each entry names what the record does, in a user's words; a record that declares topics of its own keeps them, and
// these are added after. A record that only repeats another (an alias such as manage_level create_light) takes none,
// so the request finds the one that owns it. records/user-topics.test.ts holds each entry to a record that exists.

import type { CapabilityRecordSource } from '../model.js';

const USER_TOPICS: Readonly<Record<string, readonly string[]>> = {
  'asset.bulk_delete': ['delete a long list of assets', 'delete many assets in one call'],
  'asset.nanite_rebuild_mesh': ['turn on nanite for a mesh', 'enable nanite', 'nanite triangle percent', 'nanite on many meshes'],
  'blueprint.delete_animation': ['delete a widget animation', 'remove a ui animation'],
  'blueprint.probe_handle': ['does a blueprint exist', 'check a blueprint path', 'blueprint class without loading'],
  'blueprint.remove_function': ['delete a blueprint function', 'remove a function from a blueprint'],
  'blueprint.remove_scs_component': ['delete a component from a blueprint', 'remove a blueprint component'],
  'blueprint.remove_variable': ['delete a blueprint variable', 'remove a variable from a blueprint'],
  'blueprint.set_font': ['font size', 'change the font', 'text size in a widget', 'widget margin', 'padding of a widget slot'],
  'build_environment.bake_lightmap': ['bake lightmaps', 'build static lighting at preview quality', 'lightmass bake'],
  'build_environment.create_foliage_type': ['create a foliage type', 'new foliage asset for a mesh', 'foliage type for grass or trees'],
  'build_environment.create_landscape_asset': ['landscape layer info', 'create a paint layer for a landscape'],
  'build_environment.create_lighting_setup': ['new lit level', 'basic sun and sky lighting', 'starter lighting for a level'],
  'build_environment.create_procedural_terrain': ['procedural terrain mesh', 'terrain from noise', 'grid mesh terrain'],
  'build_environment.create_weather_system': ['weather emitter', 'rain particle emitter in the level', 'set up a weather actor'],
  'build_environment.export_heightmap': ['export landscape heights', 'heightmap export', 'save the terrain as a raw file'],
  'build_environment.paint_foliage_instances': ['paint foliage', 'scatter foliage with a brush', 'place grass in an area'],
  'build_environment.remove_spline_point': ['delete a spline point', 'remove a point from a spline'],
  'build_environment.set_light_channel': ['lighting channels', 'light only some objects', 'light channel on a mesh'],
  'control_actor.create_snapshot': ['remember an actor\'s transform', 'save an actor position to restore later'],
  'control_actor.find_by_tag': ['find actors by tag', 'actors with a tag', 'which actors have this tag'],
  'control_editor.close_asset': ['close an asset editor', 'close the open editor window for an asset'],
  'control_editor.invoke_reflected_function': ['call a ufunction on a plugin object', 'run a function on a live bridge object'],
  'control_editor.set_viewport_resolution': ['game window resolution', 'set the screen resolution in play'],
  'control_editor.start_recording': ['record a replay of play', 'record gameplay', 'demo recording'],
  'datatable.delete_data_table_row': ['delete a data table row', 'remove a row from a table', 'clear every row of a data table'],
  'enum.delete_enum': ['delete an enum', 'remove an enum value'],
  'manage_ai.set_ai_movement': ['ai walk speed', 'enemy movement speed', 'ai turn rate', 'ai avoidance'],
  'manage_character.setup_movement': ['character walk speed', 'character run speed', 'character acceleration'],
  'manage_effect.remove_niagara_node': ['delete a niagara module', 'remove a node from a niagara script'],
  'manage_geometry.convert_to_nanite': ['bake a dynamic mesh to nanite', 'dynamic mesh to nanite static mesh'],
  'manage_geometry.get_vertex_position': ['vertex position', 'read a vertex of a dynamic mesh'],
  'manage_level.export_level': ['export a level', 'level to t3d or fbx'],
  'manage_level.import_level': ['copy a level map', 'import a level from another path'],
  'manage_level.set_metadata': ['level metadata', 'write key value tags on a map'],
  'manage_networking.add_legacy_mapping': ['legacy input mapping', 'bind a key in project input settings', 'old style action or axis mapping'],
  'manage_networking.remove_legacy_mapping': ['legacy input mapping removal', 'unbind a key in the old project input settings'],
  'manage_networking.remove_local_player': ['remove a split screen player', 'drop a local player'],
  'manage_networking.set_owner': ['actor owner', 'set who owns an actor', 'network owner of an actor'],
  'manage_tools.disable_category': ['turn off a tool category', 'disable world or gameplay tools'],
  'manage_tools.disable_tools': ['turn off tools', 'disable a tool by name'],
  'manage_tools.enable_category': ['turn on a tool category', 'enable gameplay tools'],
  'manage_tools.enable_tools': ['turn tools back on', 'enable a tool by name'],
  'manage_tools.reset': ['reset all tools', 'turn every tool back on'],
  'material.compile_material': ['recompile a material', 'compile shaders for a material'],
  'material.configure_layer_blend': ['landscape layer blend', 'paint layers in a landscape material', 'blend terrain layers'],
  'material.delete_node': ['delete a material node', 'remove a node from a material graph'],
  'material.disconnect_nodes': ['disconnect material nodes', 'unplug a wire in a material'],
  'sequence.replay.configure_demo_settings': ['replay recording settings', 'demo replay options', 'replay frame rate'],
  'sequence.set_metadata': ['sequence metadata', 'tag a level sequence'],
  'struct.delete_struct': ['delete a struct', 'remove a blueprint struct field'],
  'system_control.lumen_update_scene': ['refresh lumen', 'reset the lumen surface cache', 'lumen lighting looks stale'],
  'system_control.screenshot': ['take a screenshot', 'capture the viewport as png'],
};

/** The record with its user topics added after its own, each once. */
export function withUserTopics(source: CapabilityRecordSource): CapabilityRecordSource {
  const extra = USER_TOPICS[source.id];
  if (!extra) return source;
  const topics = [...source.discovery.topics];
  for (const topic of extra) if (!topics.includes(topic)) topics.push(topic);
  return { ...source, discovery: { ...source.discovery, topics } };
}

/** The records the table names, for the test that holds every entry to a record. */
export const USER_TOPIC_IDS: readonly string[] = Object.keys(USER_TOPICS);

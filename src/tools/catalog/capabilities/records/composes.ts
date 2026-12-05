// src/tools/catalog/capabilities/records/composes.ts
//
// discovery.composes: the lower-level capabilities an engine plans and applies as one job. compile_interior solves a
// room's layout and then spawns and moves every piece, the work of a hundred spawn and set_transform calls; a caller
// that has not found the engine phrases its request as the step it would take by hand ("set actor transform"), and
// search's row for that step names the engines that do the whole job (planners), as does its describe. The gateway
// reads the links back the other way (FMcpCapabilityStore: each record's PlannedBy).
//
// A link says the engine's own result is made of the primitive's effect: what it spawns, moves, sculpts, paints or
// writes is what the primitive would, many times over. Every link is checked (validateComposes): both ends exist, the
// engine is in a compile intent family, the primitive changes something, and an engine names no primitive twice.

import type { CapabilityRecord, CapabilityRecordSource } from '../model.js';

const SPAWN = 'control_actor.spawn';
const MOVE = 'control_actor.set_transform';
const FOLIAGE = ['build_environment.add_foliage', 'build_environment.paint_foliage_instances'];
const GRAPH = ['blueprint.edit_graph', 'blueprint.write_graph_from_code'];
const TRACKS = 'sequence.edit_sequence_tracks';

const COMPOSES_BY_CAPABILITY: Readonly<Record<string, readonly string[]>> = {
  // Layouts solved from relations: each actor placed where the relations hold.
  'control_actor.arrange_by_relations': [MOVE],
  'control_actor.align_actors': [MOVE],
  'control_actor.distribute_actors': [MOVE],
  'build_environment.compile_interior': [SPAWN, MOVE],
  // Whole structures and levels spawned from a solved layout.
  'build_environment.assemble_modules': [SPAWN],
  'build_environment.compile_building': [SPAWN],
  'build_environment.compile_city_block': [SPAWN],
  'manage_level_structure.generate_dungeon': [SPAWN],
  'manage_level_structure.generate_scenario': [SPAWN],
  'manage_ai.build_parkour_course': [SPAWN],
  'build_environment.place_decals': [SPAWN],
  'build_environment.compile_weathering': ['build_environment.place_decals'],
  // Cameras placed by a view search.
  'build_environment.compile_archviz_views': [SPAWN, MOVE],
  'sequence.planner.frame_shot': [SPAWN, MOVE],
  // Plants grown by a model rather than painted by hand.
  'build_environment.compile_vegetation': FOLIAGE,
  'manage_pcg.compile_biome': FOLIAGE,
  // Ground and water shaped from landforms and drainage.
  'build_environment.compile_terrain': ['build_environment.sculpt', 'build_environment.edit_landscape'],
  'build_environment.generate_rivers': ['build_environment.create_water_body'],
  'build_environment.compile_weather_cycle': ['build_environment.configure_weather'],
  // Graphs written whole from a system's rules.
  'blueprint.compile_wanted_system': GRAPH,
  'blueprint.compile_vertical_slice': GRAPH,
  'blueprint.compile_digital_twin': GRAPH,
  // Layouts of widgets, clips and shots solved, then keyed.
  'blueprint.arrange_widgets': ['blueprint.set_widget_layout'],
  'animation_physics.auto_blend_space': ['animation_physics.edit_blend_space'],
  'sequence.planner.fly_through': [TRACKS],
  'sequence.planner.auto_edit': [TRACKS],
};

/** The engines that declare composes links, for the tests. */
export const COMPOSING_IDS: readonly string[] = Object.keys(COMPOSES_BY_CAPABILITY);

/** The source with its composes links, when it is an engine that has any. */
export function withComposes(source: CapabilityRecordSource): CapabilityRecordSource {
  const composes = COMPOSES_BY_CAPABILITY[source.id];
  if (composes === undefined || source.discovery.composes !== undefined) return source;
  return { ...source, discovery: { ...source.discovery, composes: [...composes] } };
}

/** Every composes link of the catalog, checked across records; throws on the first that does not hold. */
export function validateComposes(records: readonly CapabilityRecord[]): void {
  const byId = new Map<string, CapabilityRecord>(records.map((record) => [record.id, record]));
  for (const id of COMPOSING_IDS) {
    if (!byId.has(id)) throw new TypeError(`composes: ${id} is no capability`);
  }
  for (const record of records) {
    const composes = record.discovery.composes;
    if (composes === undefined) continue;
    if (!(record.discovery.intent ?? '').endsWith('.compile')) {
      throw new TypeError(`composes: ${record.id} is in ${record.discovery.intent}, not a compile intent family`);
    }
    if (new Set(composes).size !== composes.length) throw new TypeError(`composes: ${record.id} names a capability twice`);
    for (const id of composes) {
      const target = byId.get(id);
      if (target === undefined) throw new TypeError(`composes: ${record.id} names ${id}, which is no capability`);
      if (id === record.id) throw new TypeError(`composes: ${record.id} names itself`);
      if (target.behavior.effect === 'read') throw new TypeError(`composes: ${record.id} names ${id}, which is a read`);
    }
  }
}

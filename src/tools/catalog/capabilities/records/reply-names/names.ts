// src/tools/catalog/capabilities/records/reply-names/names.ts
//
// One name for one thing in every reply. Each entry is a value replies carried under several names, found by
// matching the replies of every live suite: values of the same kind
// that callers pass back in the same parameter. The canonical name is that parameter: actors found by label flow into
// actorName, a level-blueprint node's GUID into nodeId. withReplyNames (apply.ts) declares it in each member's output
// schema with "x-aliases", so the gateway fills it from the old name, and marks a declared old name "deprecated"; the old
// name keeps answering either way.
//
// 'keep' marks an old name that is itself the parameter a family of calls takes (blueprintPath for Blueprint calls,
// widgetPath for widget calls, sequencePath for sequence calls): the record's declared canonical property, which the
// handler left empty, is filled from it, and the old name stays current. A Blueprint path is never renamed to assetPath:
// 97 records take it as blueprintPath and the replies' paths flow back there.
//
// A member names a record and where its handler answers the old name: `blueprintPath` is a field of the handler's reply,
// `actors[].label` a field of each item of the declared actors list, `details.members[].guid` a field of each item of a
// list the handler answers outside the declared properties (so in details).

export type ReplyName = {
  readonly canonical: string;
  readonly description: string;
  readonly members: readonly (readonly [capability: string, at: string, keep?: 'keep'])[];
};

export const REPLY_NAMES: readonly ReplyName[] = [
  {
    canonical: 'assetPath',
    description: 'Path of the asset the call made or acted on: the path asset calls take as assetPath.',
    members: [
      ['manage_level.save', 'savedAssetPath'],
      ['blueprint.edit_graph', 'blueprintPath', 'keep'],
      ['blueprint.get_blueprint', 'blueprintPath', 'keep'],
      ['manage_networking.create_framework_class', 'blueprintPath', 'keep'],
      ['manage_ai.edit_eqs_query', 'queryPath', 'keep'],
      ['manage_audio.configure_sound_attenuation', 'path'],
    ],
  },
  {
    canonical: 'actorName',
    description: 'Label of the actor in the level: the name actor calls take as actorName.',
    members: [
      ['control_actor.find', 'actors[].label'],
      ['control_actor.find_by_tag', 'actors[].label'],
      ['control_actor.spawn', 'results[].name'],
      ['inspect.inspect_object', 'actorLabel'],
      ['inspect.query_object', 'actors[].label'],
      ['inspect.query_object', 'actorLabel'],
      ['manage_level_structure.create_level_structure', 'actorLabel'],
      ['sequence.edit_sequence_bindings', 'actorLabel'],
      ['manage_geometry.edit_dynamic_mesh', 'name'],
      ['sequence.edit_sequence_bindings', 'results[].name'],
      ['sequence.get_properties', 'bindings[].name'],
    ],
  },
  {
    canonical: 'componentName',
    description: 'Name of the component: the name component calls take as componentName.',
    members: [
      ['control_actor.find', 'actors[].components[].name'],
      ['control_actor.get_components', 'components[].name'],
      ['control_actor.set_material', 'details.components[].name'],
      ['inspect.inspect_object', 'components[].name'],
    ],
  },
  {
    canonical: 'nodeId',
    description: 'GUID of the graph node: the id node calls take as nodeId.',
    members: [
      ['blueprint.add_function', 'nodeGuid'],
      ['blueprint.edit_graph', 'nodeGuid'],
      ['manage_level_structure.edit_level_blueprint', 'nodeGuid'],
      ['blueprint.edit_timeline', 'nodeGuid'],
    ],
  },
  {
    canonical: 'morphTargetName',
    description: 'Name of the morph target: the name morph target calls take as morphTargetName.',
    members: [
      ['animation_physics.edit_morph_target', 'imported[].name'],
      ['animation_physics.get_skeleton_info', 'morphTargets[].name'],
    ],
  },
  {
    canonical: 'memberName',
    description: 'Name of the member: the name member calls take as memberName.',
    members: [['datatable.edit_data_table', 'details.members[].name']],
  },
  {
    canonical: 'varGuid',
    description: 'GUID of the struct member: the id member calls take as varGuid.',
    members: [['struct.get_struct', 'details.members[].guid']],
  },
  {
    canonical: 'durationType',
    description: 'How long the effect lasts (Instant, Infinite or HasDuration): the value effect calls take as durationType.',
    members: [
      ['manage_gas.configure_gameplay_effect', 'durationPolicy'],
      ['manage_gas.get_gas_info', 'durationPolicy'],
    ],
  },
  {
    canonical: 'variableName',
    description: 'Name of the variable: the name variable calls take as variableName.',
    members: [['blueprint.edit_variable', 'variable.name']],
  },
];

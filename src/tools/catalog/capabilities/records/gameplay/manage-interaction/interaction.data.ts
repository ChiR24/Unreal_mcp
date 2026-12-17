/**
 * manage_interaction records. Action order is the canonical record sequence the
 * generated parent action enum is assembled from.
 *
 * The create_* actions place their asset with `folder`, not `path`, matching
 * the GetJsonStringField(Payload, TEXT("folder"), ...) reads in the native shards.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { NP, interactionRecord } from './schema.js';

export const INTERACTION_RECORDS: readonly CapabilityRecordSource[] = [
  interactionRecord({
    action: 'configure_chest_properties',
    summary: 'Configure persistent chest properties.',
    whenToUse: ['An existing chest needs its locked state, lid open angle, open time or loot table path changed; fields left out keep their value.'],
    whenNotToUse: [
      'The Blueprint does not exist yet or lacks the components its create step adds (use manage_interaction.create_interactable).',
      'One placed actor needs its own values, not the Blueprint default (use control_actor.set_blueprint_variables).',
    ],
    inputProps: {
      chestPath: NP.chestPath,
      locked: NP.locked,
      openAngle: NP.openAngle,
      openTime: NP.openTime,
      lootTablePath: NP.lootTablePath,
    },
    required: ['chestPath'],
    exampleInput: {
      action: 'configure_chest_properties',
      chestPath: '/Game/Interactables/BP_Chest',
      locked: false,
      openAngle: 90,
    },
  }),
  interactionRecord({
    action: 'configure_door_properties',
    summary: 'Configure persistent door properties, or make the door follow a switch.',
    whenToUse: [
      'An existing door needs a new open angle, open time or locked state; fields left out keep their value.',
      'A door must open and shut with a switch or lever (switchPath); each placed door then gets its placed switch as LinkedSwitch (control_actor.set_blueprint_variables).',
    ],
    whenNotToUse: [
      'The Blueprint does not exist yet or lacks the components its create step adds (use manage_interaction.create_interactable).',
      'One placed actor needs its own values, not the Blueprint default (use control_actor.set_blueprint_variables).',
    ],
    inputProps: {
      doorPath: NP.doorPath,
      openAngle: NP.openAngle,
      openTime: NP.openTime,
      locked: NP.locked,
      switchPath: { ...NP.switchPath, description: 'The switch, lever or trigger Blueprint (from create_interactable) the door follows: on when switched on, shut when off. The door is then locked against opening when a pawn walks up, unless locked is given.' },
    },
    required: ['doorPath'],
    exampleInput: {
      action: 'configure_door_properties',
      doorPath: '/Game/Interactables/BP_Door',
      openAngle: 90,
      openTime: 0.5,
    },
  }),
  interactionRecord({
    action: 'configure_interaction_trace',
    summary: 'Configure persistent interaction trace data.',
    whenToUse: [
      'The trigger of an interactable Blueprint must be resized: every sphere gets radius traceDistance, every box gets extent traceDistance by traceRadius.',
      'Give traceDistance, traceRadius and traceType together, since an omitted one resets to 200, 50 or sphere; traceType only stores a name.',
    ],
    whenNotToUse: [
      'The Blueprint has no sphere or box component to resize (add one with manage_interaction.create_interactable, kind=component).',
      'Only one of several sphere or box components should change, since every one is resized (use blueprint.edit_scs).',
    ],
    inputProps: {
      blueprintPath: NP.blueprintPath,
      traceType: NP.traceType,
      traceDistance: NP.traceDistance,
      traceRadius: NP.traceRadius,
    },
    required: ['blueprintPath'],
    exampleInput: {
      action: 'configure_interaction_trace',
      blueprintPath: '/Game/Blueprints/BP_Player',
      traceType: 'sphere',
      traceDistance: 200,
    },
  }),
  interactionRecord({
    action: 'configure_switch_properties',
    summary: 'Change a switch or lever Blueprint made by create_interactable: switchType (button or lever flip per press, pressure_plate holds while stood on; a new type rewrites the switch logic), canToggle and resetTime (Blueprint variables). Only the fields sent change, and the Blueprint is saved; one with neither a SwitchMesh (switch) nor a LeverHandle (lever) component is refused.',
    whenToUse: ['An existing switch needs a different type (a pressure_plate is on while stood on, a button or lever flips per press), a toggle-back rule or a reset delay; fields left out keep their value.'],
    whenNotToUse: [
      'The Blueprint does not exist yet or lacks the components its create step adds (use manage_interaction.create_interactable).',
      'One placed actor needs its own values, not the Blueprint default (use control_actor.set_blueprint_variables).',
    ],
    inputProps: {
      switchPath: NP.switchPath,
      switchType: NP.switchType,
      canToggle: NP.canToggle,
      resetTime: NP.resetTime,
    },
    required: ['switchPath'],
    exampleInput: {
      action: 'configure_switch_properties',
      switchPath: '/Game/Interactables/BP_Switch',
      switchType: 'button',
      canToggle: true,
    },
  }),
  interactionRecord({
    action: 'create_chest_actor',
    summary: 'Create a chest actor Blueprint asset whose lid opens when a pawn comes near.',
    whenToUse: ['A chest Blueprint is needed with a base mesh, a lid mesh on a pivot, a trigger sphere and an optional locked state; its lid swings open (pitch, over openTime) while a pawn overlaps the trigger and the chest is unlocked.'],
    whenNotToUse: [
      'An actor must be placed in the level from an existing Blueprint (use control_actor.spawn).',
      'An existing door, chest or switch only needs new settings (use manage_interaction.configure_interactable).',
    ],
    inputProps: {
      name: NP.name,
      folder: NP.folder,
      locked: NP.locked,
      openAngle: NP.openAngle,
      openTime: NP.openTime,
      autoClose: NP.autoClose,
      autoCloseDelay: NP.autoCloseDelay,
    },
    required: ['name'],
    exampleInput: {
      action: 'create_chest_actor',
      name: 'BP_Chest',
      folder: '/Game/Interactables',
      locked: false,
    },
  }),
  interactionRecord({
    action: 'create_door_actor',
    topics: ['door', 'new door', 'door actor', 'openable door', 'door that opens', 'add a puzzle with switches or levers'],
    summary: 'Create a door actor Blueprint asset that opens when a pawn comes near.',
    whenToUse: ['A door Blueprint is needed with a pivot, a door mesh and a trigger box, plus open-angle, timing, lock and key variables; the door swings open (yaw, over openTime) while a pawn overlaps the trigger and it is unlocked, and autoClose shuts it autoCloseDelay seconds after the last pawn leaves. Calling it again on an existing door adds that opening logic.'],
    whenNotToUse: [
      'An actor must be placed in the level from an existing Blueprint (use control_actor.spawn).',
      'An existing door, chest or switch only needs new settings (use manage_interaction.configure_interactable).',
    ],
    inputProps: {
      name: NP.name,
      folder: NP.folder,
      openAngle: NP.openAngle,
      openTime: NP.openTime,
      autoClose: NP.autoClose,
      autoCloseDelay: NP.autoCloseDelay,
      requiresKey: NP.requiresKey,
      locked: NP.locked,
    },
    required: ['name'],
    exampleInput: {
      action: 'create_door_actor',
      name: 'BP_Door',
      folder: '/Game/Interactables',
      openAngle: 90,
      autoClose: true,
    },
  }),
  interactionRecord({
    action: 'create_interactable_interface',
    summary: 'Create an interactable Blueprint interface asset.',
    whenToUse: ['A Blueprint interface is needed that defines Interact, CanInteract and GetInteractionPrompt for actors to implement.'],
    whenNotToUse: ['A normal actor Blueprint is needed, not an interface (use blueprint.create).'],
    inputProps: { name: NP.name, folder: NP.folder },
    required: ['name'],
    exampleInput: {
      action: 'create_interactable_interface',
      name: 'BPI_Interactable',
      folder: '/Game/Interfaces',
    },
  }),
  interactionRecord({
    action: 'create_interaction_component',
    summary: 'Add an interaction component to a Blueprint asset.',
    whenToUse: ['An existing Blueprint, such as a player, needs a named overlap sphere whose radius is the interaction range.'],
    whenNotToUse: ['A component other than an overlap sphere is needed (use blueprint.edit_scs).'],
    inputProps: {
      blueprintPath: NP.blueprintPath,
      componentName: NP.componentName,
      traceDistance: NP.traceDistance,
    },
    required: ['blueprintPath'],
    exampleInput: {
      action: 'create_interaction_component',
      blueprintPath: '/Game/Blueprints/BP_Player',
      componentName: 'InteractionComponent',
      traceDistance: 200,
    },
  }),
  interactionRecord({
    action: 'create_lever_actor',
    summary: 'Create a lever actor Blueprint asset.',
    // Same whenToUse line as create_switch_actor on purpose: the fold merges them, and a seventh
    // distinct line would push create_interaction_component's out of the six a folded list keeps.
    whenToUse: ['A switch, button or lever needs an actor Blueprint with mesh parts and an overlap sphere as its trigger; a pawn walking into it switches it and OnSwitchChanged(bActivated) fires, which a door can follow (configure_interactable setting door, switchPath).'],
    whenNotToUse: [
      'An actor must be placed in the level from an existing Blueprint (use control_actor.spawn).',
      'Switch type, toggle and reset settings must be editable later, which only a switch Blueprint allows.',
    ],
    inputProps: { name: NP.name, folder: NP.folder },
    required: ['name'],
    exampleInput: { action: 'create_lever_actor', name: 'BP_Lever', folder: '/Game/Interactables' },
  }),
  interactionRecord({
    action: 'create_switch_actor',
    summary: 'Create a switch actor Blueprint (name in folder, default /Game/Interactables): a mesh and an overlap sphere that a pawn walking in switches, firing OnSwitchChanged(bActivated). switchType button (the default) or lever flips per press, pressure_plate holds while stood on; another type is refused.',
    whenToUse: ['A switch, button or lever needs an actor Blueprint with mesh parts and an overlap sphere as its trigger; a pawn walking into it switches it and OnSwitchChanged(bActivated) fires, which a door can follow (configure_interactable setting door, switchPath).'],
    whenNotToUse: [
      'An actor must be placed in the level from an existing Blueprint (use control_actor.spawn).',
      'An existing door, chest or switch only needs new settings (use manage_interaction.configure_interactable).',
    ],
    inputProps: { name: NP.name, folder: NP.folder, switchType: NP.switchType },
    required: ['name'],
    exampleInput: {
      action: 'create_switch_actor',
      name: 'BP_Switch',
      folder: '/Game/Interactables',
      switchType: 'button',
    },
  }),
  interactionRecord({
    action: 'create_trigger_actor',
    summary: 'Create a trigger actor Blueprint asset.',
    whenToUse: ['A reusable overlap-volume Blueprint is needed with a box, sphere or capsule as its root shape; it is on while a pawn is inside and fires OnSwitchChanged(bActivated), which a door can follow.'],
    whenNotToUse: [
      'An actor must be placed in the level from an existing Blueprint (use control_actor.spawn).',
      'A single trigger volume is wanted in the level with no Blueprint asset (use manage_level_structure.create_volume).',
    ],
    inputProps: { name: NP.name, folder: NP.folder, triggerShape: NP.triggerShape },
    required: ['name'],
    exampleInput: {
      action: 'create_trigger_actor',
      name: 'BP_Trigger',
      folder: '/Game/Triggers',
      triggerShape: 'box',
    },
  }),
  interactionRecord({
    action: 'get_interaction_info',
    summary: 'Read a door, switch, chest, trigger or other interaction Blueprint: its components and editable property defaults. With actorName, an editor-world actor\'s name and class only.',
    topics: ['door settings', 'switch and chest', 'trigger properties', 'interactable defaults'],
    whenToUse: [
      'The components and default values of a door, switch, chest or trigger Blueprint must be checked, for example after configuring it.',
      'The class of a named actor in the level must be confirmed.',
    ],
    whenNotToUse: [
      'The components or properties of a placed actor are needed (use inspect.inspect_object).',
      'Functions, events, graph node counts or component transforms of a Blueprint are needed (use inspect.get_blueprint_details).',
    ],
    read: true,
    // projectCanonicalOutput keeps ONLY declared fields, so while the shared
    // {assetPath} default was the whole contract every metadata field the
    // native reader emits was stripped and this read answered {}. Bounded
    // union of exactly what HandleInteractionInfoAction emits.
    outputProps: {
      assetType: { type: 'string', description: 'Resolved kind: Blueprint, Actor, Door, Switch, Chest or Trigger.' },
      blueprintName: { type: 'string', description: 'Blueprint asset name, when the target resolved to a Blueprint.' },
      blueprintPath: NP.blueprintPath,
      actorName: NP.actorName,
      actorClass: { type: 'string', description: 'Class name of the resolved editor-world actor.' },
      doorPath: NP.doorPath,
      switchPath: NP.switchPath,
      chestPath: NP.chestPath,
      triggerPath: NP.triggerPath,
    },
    inputProps: {
      blueprintPath: NP.blueprintPath,
      actorName: NP.actorName,
      doorPath: NP.doorPath,
      switchPath: NP.switchPath,
      chestPath: NP.chestPath,
      triggerPath: NP.triggerPath,
    },
    // The reader needs one target to resolve; without this the schema advertised
    // `required: []` and a bare call was refused by the handler instead.
    requiredOneOf: ['blueprintPath', 'actorName', 'doorPath', 'switchPath', 'chestPath', 'triggerPath'],
    exampleInput: { action: 'get_interaction_info', blueprintPath: '/Game/Blueprints/BP_Player' },
  }),
  interactionRecord({
    action: 'verify_dialogue',
    summary: 'Prove a branching conversation sound by playing it every way: nodes inline (nodes[]) or a Data Table\'s rows (dataTable, one node a row), each {id (or name), speaker, line, end, choices[]}, a choice {text, next (a node id or end), requires[], forbids[], sets[], clears[]} over flags. startNode (default the first node), startFlags true at the start, and freeFlags that the rest of the game may have set either way. Reports nodes no play reaches, dead ends (a node with no choice open that is not an end, with the play that reaches one), a loop the player cannot leave (trapPlay), endings no play reaches, and with maxLineChars the lines longer than that. 1 to 2000 nodes. Read-only.',
    topics: ['dialogue', 'conversation', 'dialogue dead end', 'branching dialogue', 'unreachable ending', 'model checking'],
    whenToUse: ['A dialogue tree must be checked for lines nobody hears, choices that strand the player, loops with no way out, or endings no choice leads to.'],
    whenNotToUse: ['Quest progression across conversations (use manage_ai.verify_quests).'],
    inputProps: {
      nodes: { type: 'array', description: 'The nodes inline: {id, speaker, line, end, choices: [{text, next, requires[], forbids[], sets[], clears[]}]}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      dataTable: { type: 'string', description: 'A Data Table whose rows are the nodes (the row name is the id unless a column gives one), instead of nodes.' },
      startNode: { type: 'string', description: 'The node the conversation opens on (default the first).' },
      startFlags: { type: 'array', items: { type: 'string' }, description: 'Flags set when the conversation begins.' },
      freeFlags: { type: 'array', items: { type: 'string' }, description: 'Flags the rest of the game may have left set or not: both are played.' },
      maxLineChars: { type: 'number', description: 'Report lines longer than this many characters (default 0: no cap).' },
      maxStates: { type: 'number', description: 'Most states the search visits (1000 to 4000000, default 1000000); past it the verdict is inconclusive.' },
    },
    requiredOneOf: ['nodes', 'dataTable'],
    read: true,
    outputProps: {
      verdict: { type: 'string', description: 'sound, issues, or inconclusive (maxStates reached first).' },
      unreached: { type: 'array', items: { type: 'string' }, description: 'Node ids no play reaches.' },
      deadEnds: { type: 'number', description: 'Dead-end states found.' },
      deadEndNode: { type: 'string', description: 'A node where a play gets stuck.' },
      deadEndPlay: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'The play that reaches it: {node, choice} steps, and {assume} for a free flag taken one way.' },
      trapPlay: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'A play into a loop the player cannot leave.' },
      endings: { type: 'array', items: { type: 'string' }, description: 'End nodes some play reaches.' },
      unreachedEndings: { type: 'array', items: { type: 'string' }, description: 'End nodes no play reaches.' },
      longLines: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Lines over maxLineChars: {node, chars, text}.' },
      states: { type: 'number', description: 'States visited.' },
      exhausted: { type: 'boolean', description: 'Whether the search finished.' },
    },
    exampleInput: {
      action: 'verify_dialogue',
      nodes: [{ id: 'Hello', line: 'Need a hand?', choices: [{ text: 'Yes', next: 'Bye' }] }, { id: 'Bye', line: 'Good luck.', end: true }],
    },
  }),
];

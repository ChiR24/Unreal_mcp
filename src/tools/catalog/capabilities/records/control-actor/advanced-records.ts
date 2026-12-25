/**
 * Attachment and advanced records: attach/attach_actor, detach/detach_actor,
 * set_blueprint_variables, create_snapshot, set_actor_collision,
 * call_actor_function, settle_physics.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { DOMAIN, P } from './properties.js';
import { bool, str, vec3 } from '../shared/schema-props.js';

const FAMILY_ATTACH = 'attachment';
const FAMILY_BLUEPRINT = 'blueprint';
const FAMILY_SNAPSHOT = 'snapshot';
const FAMILY_COLLISION = 'collision';
const FAMILY_FUNCTION = 'function';
const FAMILY_PHYSICS = 'physics';

export const ADVANCED_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'attach',
    domain: DOMAIN,
    family: FAMILY_ATTACH,
    topics: ['attach actor', 'parent actor', 'attach to actor', 'child actor', 'attach to socket', 'set actor parent'],
    summary: 'Attach a child actor to a parent actor in the scene hierarchy, or to a bone or socket of one of its components (a weapon or a case to a hand). Both must stand in one level, as the editor requires: across levels neither level could be saved again, so the call is refused with DIFFERENT_LEVELS (manage_level move_actors_to_level moves one first).',
    whenToUse: ['An actor must follow another actor transform.', 'Many actors must be grouped under one parent (childActors).', 'A prop must ride a character\'s hand, head or other bone: socketName with snapToTarget, then tune the grip with relativeLocation/relativeRotation.'],
    whenNotToUse: ['The actor should remain independent (use detach).'],
    inputProps: {
      childActor: P.childActor, parentActor: P.parentActor,
      childActors: { type: 'array', items: { type: 'string' }, minItems: 1, maxItems: 1000, description: 'Many children onto parentActor in one call and one undo step, in place of childActor (a street\'s houses under Buildings): each is attached as childActor would be; failed lists those that were not.' },
      componentName: str('Component of the parent actor to attach to (default its root): on a character built from several meshes, the mesh that owns the bone.'),
      socketName: str('Bone or socket on that component to attach to (hand_r, weapon_r, head). Refused with SOCKET_NOT_FOUND when the component has neither.'),
      snapToTarget: bool('Snap the child onto the bone or socket instead of keeping its current world placement (default false).'),
      relativeLocation: vec3('With snapToTarget: offset from the bone or socket in its own space, as [x, y, z].'),
      relativeRotation: vec3('With snapToTarget: rotation relative to the bone or socket, as [pitch, yaw, roll] in degrees.'),
    },
    required: ['parentActor'],
    requiredOneOf: ['childActor', 'childActors'],
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'attach', childActor: 'Sword', parentActor: 'Knight' },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'detach',
    domain: DOMAIN,
    family: FAMILY_ATTACH,
    summary: 'Detach an actor from its parent, keeping where it stands in the world (KeepWorldTransform) and clearing its owner, in one undo step. An actor attached to nothing answers success with detached false. While Play In Editor runs it detaches the playing copy, not the editor actor.',
    whenToUse: ['An actor must stop following its parent (a picked-up item dropped, a part taken off a vehicle).'],
    whenNotToUse: ['The actor is attached to nothing: the call answers detached false.'],
    inputProps: { actorName: P.actorName },
    required: ['actorName'],
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    costLatency: 'interactive',
    exampleInput: { action: 'detach', actorName: 'Sword' },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_blueprint_variables',
    aliases: ['manage_blueprint.set_blueprint_variables'],
    topics: ['actor variable'],
    domain: DOMAIN,
    family: FAMILY_BLUEPRINT,
    summary: 'Set Blueprint variables on one placed actor (actorName, the playing copy during Play) from variables {name: value}, or on many actors with actors, each with its own; an actor reference takes an actor\'s name. Every name is checked first: one the class lacks refuses the call (PROPERTY_NOT_FOUND, listing its variables) and nothing is set. The construction script reruns, as a Details panel edit does, and the call is one undo step (a batch too). A value a variable will not take fails with VARIABLE_NOT_SET naming it (VARIABLE_BATCH_INCOMPLETE for actors); updated lists what was set.',
    whenToUse: ['Instance variables on a Blueprint actor must be configured.', 'Several actors each need their own variable values (actors).'],
    whenNotToUse: ['The actor is not a Blueprint instance (variables are undefined).'],
    inputProps: {
      actorName: P.actorName,
      variables: {
        ...P.variables,
        description: 'Blueprint variable name to value map. A name the actor does not have refuses the whole call before anything is set; the error lists the variables it does have. An actor variable takes the other actor by label, name or path. A value that does not take (an object path that loads nothing) fails the call, naming it; the variables that did take are listed under updated.',
      },
      actors: {
        type: 'array',
        items: { type: 'object', properties: { actorName: P.actorName, variables: P.variables }, required: ['actorName', 'variables'], additionalProperties: false },
        description: 'Many actors in one call, each {actorName, variables} with its own values; every actor is reported, the actors that took a variable come back under affectedActors (which the receipt lists as changes, with an actor handle each), and the call fails naming any that did not take all of its variables.',
      },
    },
    required: [],
    requiredOneOf: ['actorName', 'actors'],
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    costLatency: 'interactive',
    outputProps: {
      actorName: { type: 'string', description: 'One actor: its label.' },
      updated: { type: 'array', items: { type: 'string' }, description: 'One actor: the variables that took their value.' },
      updatedActors: { type: 'number', description: 'actors: how many took every value.' },
      affectedActors: { type: 'array', items: { type: 'string' }, description: 'actors: those that took a variable.' },
      results: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'actors: one row each, {actorName, success, updated, error}.' },
    },
    exampleInput: { action: 'set_blueprint_variables', actorName: 'Lamp1', variables: { Brightness: 2.0 } },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'create_snapshot',
    domain: DOMAIN,
    family: FAMILY_SNAPSHOT,
    summary: 'Remember an actor\'s transform (location, rotation and scale only) under snapshotName, in editor memory, to put back later (inspect create_snapshot with snapshotOp restore). A name used again replaces the old snapshot; snapshots last until the editor closes.',
    whenToUse: ['An actor\'s placement must be kept before trying a move, to put it back exactly.'],
    whenNotToUse: ['Other state (properties, visibility, tags) must come back too: only the transform is kept.', 'A recorded change should be reverted: control_editor undo takes it back.'],
    inputProps: { actorName: P.actorName, snapshotName: P.snapshotName },
    required: ['actorName', 'snapshotName'],
    effect: 'read',
    exampleInput: { action: 'create_snapshot', actorName: 'Cube1', snapshotName: 'before_move' },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_actor_collision',
    domain: DOMAIN,
    family: FAMILY_COLLISION,
    summary: 'Turn collision on or off for an actor, give its components a collision preset (BlockAll blocks everything, OverlapAllDynamic overlaps what moves, NoCollision...), or set how they answer one channel (Pawn Ignore lets a character walk through, Pawn Block stops it); many actors at once with actorNames, as one undoable step.',
    topics: ['collision preset', 'collision response', 'walk through', 'block the player', 'ignore collision with player'],
    whenToUse: [
      'Actor collision must be toggled.',
      'Many actors must have collision toggled together (actorNames does them in one call).',
      'A character must walk through an actor or be stopped by it (responses {"Pawn": "Ignore"} or {"Pawn": "Block"}), or the actor must only report overlaps, as a trigger does (profile OverlapAllDynamic).',
    ],
    whenNotToUse: [
      'A mode other than on and off (QueryOnly, PhysicsOnly): use edit_component (edit set_properties) with CollisionEnabled, which takes the ECollisionEnabled names.',
      'Every placed copy of a class must change: use edit_scs set_property on its component with CollisionProfileName or CollisionResponses.',
    ],
    inputProps: {
      actorName: P.actorName,
      actorNames: { type: 'array', items: { type: 'string' }, description: 'Several actors to change in one call and one undo step, in place of actorName; names not found are listed back under missing, and the actors changed under affectedActors (which the receipt lists as changes, with an actor handle each).' },
      collisionEnabled: { ...P.collisionEnabled, description: 'Turn collision on (true) or off (false). Omitted with profile or responses, the mode stays as the preset sets it.' },
      profile: str('A collision preset of the project (BlockAll, BlockAllDynamic, OverlapAll, OverlapAllDynamic, NoCollision, Pawn, Trigger, PhysicsActor...); an unknown name is refused with the list. The reply reads the preset back.'),
      responses: {
        type: 'object',
        description: 'How the components answer each named channel, {"Pawn": "Ignore", "Visibility": "Block"}: an engine channel (WorldStatic, WorldDynamic, Pawn, Visibility, Camera, PhysicsBody, Vehicle, Destructible) or one the project added, by its name; each Block, Overlap or Ignore. Applied after profile, so the preset then reads Custom; the reply reads each channel back.',
        additionalProperties: true,
        'x-unreal-reflection-boundary': true,
      },
      componentName: str('Only the primitive component of this name (the capsule of a character, not its mesh); every primitive component of the actor otherwise.'),
    },
    required: [],
    requiredOneOf: ['actorName', 'actorNames'],
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_actor_collision', actorName: 'Cube1', collisionEnabled: true },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'call_actor_function',
    aliases: ['control_actor.call_function'],
    // Recorded runs searched "activate gameplay ability" four times and got the GAS asset editors.
    topics: ['activate gameplay ability', 'try activate ability', 'activate an ability by its tag', 'call function on component'],
    editorStates: ANY_EDITOR_STATE,
    domain: DOMAIN,
    family: FAMILY_FUNCTION,
    summary:
      'Call a named function on an actor, or while Play In Editor runs on the game\'s GameInstance, GameMode or another framework object, with optional arguments; normalizes to call_function. A console (exec) function such as the player controller\'s ServerExec is refused (CONSOLE_FUNCTION): run it with system_control console_command.',
    whenToUse: [
      'A Blueprint or native function on an actor must be invoked.',
      'A function of the running game\'s GameInstance (save, score, reset) must be called during Play In Editor: actorName GameInstance.',
      'A function of one of the actor\'s components must be called (a body\'s GetCenterOfMass, a movement component\'s StopMovementImmediately): componentName.',
      'A gameplay ability must be activated during Play: componentName the actor\'s ability system component (as get_components lists it), functionName TryActivateAbilitiesByTag or TryActivateAbilityByClass.',
    ],
    whenNotToUse: ['The function has side effects that cannot be undone.'],
    inputProps: {
      actorName: {
        ...P.actorName,
        description:
          'Target actor name in the current level; while Play In Editor runs, GameInstance, GameMode, GameState, PlayerController, PlayerPawn, PlayerState or HUD names that object of the running game (the GameInstance is no actor).',
      },
      componentName: str('Call the function on this component of the actor instead of on the actor itself (refused with COMPONENT_NOT_FOUND when the actor has none of that name).'),
      functionName: P.functionName,
      arguments: P.arguments,
    },
    required: ['actorName', 'functionName'],
    outputProps: { value: P.value },
    outputRequired: [],
    effect: 'destructive',
    policyOverride: { consent: 'elevated' },
    costLatency: 'interactive',
    exampleInput: { action: 'call_actor_function', actorName: 'Lamp1', functionName: 'ToggleLight' },
    exampleOutput: { success: true, message: 'Called ToggleLight on Lamp1', value: true },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'settle_physics',
    domain: DOMAIN,
    family: FAMILY_PHYSICS,
    // No "rest", "simulate", "crate" or "scatter" in a topic: with the domain's "actor" they would name every word of
    // "what does each actor rest on", "simulate physics", "make the crate fall" and "scatter rocks", which other records answer.
    topics: ['settle physics', 'let props fall into place', 'drop props onto the floor', 'is this stack stable', 'pile of boxes that settles'],
    summary: 'Let actors fall under physics and keep where they come to rest, in one undo step: a pile of crates, rocks scattered on a slope, a toppled chair, a stack whose stability is in doubt. The editor\'s own Simulate runs for up to the seconds asked (of physics time), each named actor\'s root body simulating; it stops early once every body sleeps. The reply says, for each actor, where it ended up, how far it moved and turned, whether it came to rest or was still moving, whether it fell (more than fallCm below where it started, or out of the world), and its peak speed (a body launched by starting inside another reads high). With dryRun nothing is kept: a stability check. Answers after Simulate has ended, in about 2-10 s. A run that cannot finish keeps nothing: SIMULATE_STOPPED (Simulate stopped in the editor mid-run), SIMULATE_TIMEOUT, SETTLE_RUNNING (another settle is simulating), NO_LEVEL_VIEWPORT.',
    whenToUse: [
      'Props must rest naturally on what is under them (a heap of crates, rocks on uneven ground, books on a shelf), without computing each pose.',
      'Checking whether a stack or a pile is stable before the game runs: dryRun, then read each actor\'s moved and turned (a piece that toppled moved and turned far, though it lies at rest) and unstable.',
      'After spawning loose props above the ground, dropping them into place in one call.',
    ],
    whenNotToUse: [
      'Only lifting a sunk actor or lowering a floating one onto the surface under it, keeping its turn: use fix_placement, which needs no simulation.',
      'Placing actors by relations (on, nextTo, facing): use arrange_by_relations.',
      'While Play or Simulate runs or is starting: it refuses (PIE_ACTIVE), since it runs a Simulate session of its own.',
      'In a level whose game pauses itself in Simulate (a title screen, a pause menu): nothing falls, so it answers GAME_PAUSED and keeps nothing; give the level a plain game mode first (manage_level set_world_settings gameMode).',
    ],
    inputProps: {
      actorNames: { type: 'array', minItems: 1, maxItems: 64, items: { type: 'string' }, description: 'The actors to settle, by exact name (1-64). Each needs a root that is a body with physics collision (a static mesh with simple collision: the engine cubes and most props); a floor or landscape, an actor with Lock Actor Movement, an attached actor, or one whose root is no body comes back under skipped with the reason and stays put. A name that matches no actor refuses with ACTOR_NOT_FOUND (missing lists them); when none of them can fall it refuses with NOTHING_TO_SETTLE. Everything else in the level takes part in the simulation as it is (static actors are what the bodies land on).' },
      seconds: { type: 'number', description: 'At most this much physics time (0.5-10, default 3): the run stops sooner once every body sleeps. A body still moving at the end comes back under unstable with its pose at that moment, which is kept.' },
      fallCm: { type: 'number', description: 'A body that ends more than this many cm below its START height fell (10-100000, default 500), measured from where it started, not from the floor: its old pose is kept rather than one under the floor, and it is listed under unstable. Dropping props from higher than 5 m onto the floor needs a larger fallCm.' },
      dryRun: { type: 'boolean', description: 'Simulate and report only: nothing is kept (default false). Use it to check whether a stack stands.' },
    },
    required: ['actorNames'],
    outputProps: {
      actors: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each actor simulated as {actorName, to [x, y, z], rotation [pitch, yaw, roll], moved (cm), turned (degrees), resting (asleep at the end), fell, peakSpeed (cm/s)}.' },
      unstable: { type: 'array', items: { type: 'string' }, description: 'Actors still moving when the run ended, or that fell: empty when everything came to rest.' },
      skipped: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Actors named that never fall, as {actorName, reason}; physics also refuses a mesh without simple collision once Simulate has started.' },
      kept: { type: 'number', description: 'How many resting poses were written to the level (0 under dryRun); control_editor undo takes them all back in one step.' },
      endedBecause: { type: 'string', description: 'rested (every body asleep), fell (every body asleep but those that fell, whose poses are not kept), seconds (the physics time asked for ran out) or deadline (the call had to answer before every body rested).' },
      physicsSeconds: { type: 'number', description: 'Physics time simulated.' },
      fps: { type: 'number', description: 'Editor frames per second during the run; physics steps at most 1/30 s a frame, so a low rate makes the run take longer, never fall short.' },
      dryRun: { type: 'boolean', description: 'Present and true when nothing was kept because dryRun was set.' },
    },
    outputRequired: [],
    effect: 'write', behavior: { longRunning: true },
    costLatency: 'long-running', // Simulate starts, settles and ends: 2-26 s
    costResources: 'high',
    exampleInput: { action: 'settle_physics', actorNames: ['Crate_1', 'Crate_2', 'Crate_3'] },
    exampleOutput: { success: true, message: 'Simulated 3 actor(s) for 1.2 s of physics: 3 resting, 0 still moving or fell; 3 resting pose(s) kept as one undo step.', actors: [{ actorName: 'Crate_3', to: [120, 40, 150], rotation: [0, 12, 0], moved: 38, turned: 12, resting: true, fell: false, peakSpeed: 270 }], unstable: [], kept: 3, endedBecause: 'rested', physicsSeconds: 1.2, fps: 58 },
  }),
];

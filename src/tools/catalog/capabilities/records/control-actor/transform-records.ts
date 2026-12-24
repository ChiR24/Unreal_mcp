/**
 * Transform and physics records: set_transform and its five aliases
 * (teleport_actor, set_actor_location, set_actor_rotation, set_actor_scale,
 * set_actor_transform), get_transform and its alias (get_actor_transform),
 * apply_force, randomize_transforms and align_actors.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { DOMAIN, P, PLACEMENT_FACTS } from './properties.js';

const FAMILY_TRANSFORM = 'transform';
const FAMILY_PHYSICS = 'physics';

// Raising a 16-part castle by 600 took 16 absolute locations, each read first.
const OFFSET = {
  type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3,
  description: 'Move by [dx, dy, dz] from where the actor stands now, instead of to an absolute location; give one or the other.',
} as const;

const TRANSFORM_INPUT = {
  actorName: P.pieActorName,
  walkCheck: { type: 'boolean', description: 'With actors or actorNames: check that a person can still walk up to each moved solid (default true).' },
  access: {
    type: 'object', additionalProperties: { type: 'string', enum: ['front', 'side', 'wall', 'shape'] },
    description: 'With actors or actorNames: how moved pieces are used, by label: front (walked up to at its front, +X), side (at a side beside it, as a stool at a bar table or a chair at a desk), wall (a wall of the room it stands in, walked to never, as a low partition), or shape (clears it). Declared on the actor, so this and later walk checks, and compile_interior and audit_interior reading a roomActor\'s walls, judge it so: a piece declared front or side is never taken for a wall, one declared wall always is. compile_interior declares each piece it lays, the dungeon builder its walls. A piece with none is judged by its shape.',
  },
  location: P.location,
  offset: OFFSET,
  rotation: P.rotation,
  scale: P.scale,
  actors: {
    type: 'array',
    items: {
      type: 'object',
      properties: { actorName: P.actorName, location: P.location, offset: OFFSET, rotation: P.rotation, scale: P.scale },
      required: ['actorName'],
      additionalProperties: false,
    },
    description: 'Many actors in one call (at most 500), each {actorName, location? or offset?, rotation?, scale?} with its own values; a part an item leaves out takes the call\'s own location, offset, rotation or scale when given, else keeps its current value. Every actor is reported, and the call fails naming any that did not move.',
  },
  actorNames: {
    type: 'array', items: { type: 'string' }, minItems: 1, maxItems: 500,
    description: 'Many actors given the same change: the location, offset, rotation or scale beside it (forty frost caps rescaled by one scale, a group raised by one offset). Reported as actors is.',
  },
  report: {
    type: 'string', enum: ['all', 'failures'],
    description: 'With actors or actorNames: which items results lists, all (default) or only those that failed or look misplaced (placementWarning); movedActors counts every actor either way.',
  },
};

// The receipt is evidence, not an ack: the handler reads the transform back off
// the actor after writing it and reports that, so a caller can see an attached,
// simulating or otherwise constrained actor keeping its old orientation instead
// of being told "updated" and finding out at play time.
const TRANSFORM_OUTPUT = {
  success: true,
  message: 'Actor transform updated',
  actorName: 'Cube1',
  location: [10, 20, 30],
  rotation: [0, 90, 0],
  scale: [1, 1, 1],
};

// The example above is only honest if the schema admits the fields it shows.
// These four are what the handler writes back (ControlActor/..._ControlActorTransform.cpp
// sets actorName plus a read-back location/rotation/scale array on every reply),
// so declaring them keeps the receipt's evidence inside the contract instead of
// smuggling it through `details`.
const TRANSFORM_OUTPUT_PROPS = {
  actorName: { type: 'string', description: 'Label of the actor whose transform was written.' },
  location: {
    type: 'array', items: { type: 'number' },
    description: 'World location [x, y, z] read back off the actor after the write.',
  },
  rotation: {
    type: 'array', items: { type: 'number' },
    description: 'World rotation [pitch, yaw, roll] read back off the actor after the write.',
  },
  scale: {
    type: 'array', items: { type: 'number' },
    description: 'World scale [x, y, z] read back off the actor after the write.',
  },
  results: {
    type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
    description: 'actors or actorNames: one entry per actor (actorName, success, read-back location/rotation/scale, placementWarning, coplanarFaces, error), its placement checked once every actor in the call has moved; report failures keeps only the failed and misplaced ones.',
  },
  movedActors: { type: 'number', description: 'actors or actorNames: how many actors took their transform.' },
  report: { type: 'string', description: 'Echoes report when it narrowed results.' },
  ...PLACEMENT_FACTS,
  affectedActors: {
    type: 'array', items: { type: 'string' },
    description: 'actors or actorNames: the actors that took their transform, each by name and once; the receipt lists them as changes, with an actor handle each.',
  },
  accessNotMoved: {
    type: 'array', items: { type: 'string' },
    description: 'Labels in access that name no actor this call moved; nothing was declared on them.',
  },
  walk: {
    type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
    description: 'actors or actorNames moving two or more solids: whether a person walking in from 6 m round them can still walk up to the middle of the front (+X) of each floor piece moved or standing among them (a piece whose access is declared side, or, declaring none, one pulled up to a larger one no taller than 110 cm, its front within 30 cm, as a chair at a table, at a side), on a nav mesh built apart from the level for its own agent (for a caller held to path prefixes, pieces in levels outside them stand in it but are neither judged nor named): {checked, reached, declared (pieces judged by their declared access, not their shape), cutOff (labels), agentRadius, buildMs, judged, from, why, cutOffWhy (label: why), fix, fixCall (the build_environment.compile_interior call, to run as it is, that lays those pieces again in the room under them with every one walked to and what the layout holds kept: place wall for a piece at a wall, access side and facing and near for a piece pulled up to another (a chair at a table), facing for a piece whose front looks at another, near for pieces 30 cm or less apart, on for one standing on another; its doors read from the gaps in the walls)}.',
  },
} as const;

export const TRANSFORM_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_transform',
    editorStates: ANY_EDITOR_STATE,
    domain: DOMAIN,
    family: FAMILY_TRANSFORM,
    topics: ['move actor', 'set actor location', 'set position', 'rotate actor', 'set rotation', 'scale actor', 'teleport actor', 'translate'],
    aliases: ['control_actor.move', 'control_actor.move_actor'],
    summary: 'Move, rotate or scale an actor by setting its world transform (location, rotation, scale) or moving it by an offset, or many actors in one call: actors gives each its own, actorNames gives all the same. A move of several solids is walk-checked: walk names any floor piece moved or among them whose front (+X) a person walking in from round them cannot walk up to on the level\'s nav agent, with fixCall, the build_environment.compile_interior call to run as it is, which lays them again in their room all walked to and keeps what the layout holds (walkCheck false skips it); to furnish a room so every piece is walked to, build_environment.compile_interior lays and proves it.',
    whenToUse: ['An actor must be moved, rotated, or rescaled in one call.', 'Several actors each need their own new location, rotation or scale (actors).', 'A group of actors must shift, turn or rescale by the same amount (actorNames with offset, rotation or scale).'],
    whenNotToUse: ['Only the transform needs to be read (use get_transform).'],
    inputProps: TRANSFORM_INPUT,
    required: [],
    requiredOneOf: ['actorName', 'actors', 'actorNames'],
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_transform', actorName: 'Cube1', location: [10, 20, 30], rotation: [0, 90, 0], scale: [1, 1, 1] },
    outputProps: TRANSFORM_OUTPUT_PROPS,
    exampleOutput: TRANSFORM_OUTPUT,
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'teleport_actor',
    editorStates: ANY_EDITOR_STATE,
    domain: DOMAIN,
    family: FAMILY_TRANSFORM,
    summary: 'Alias of set_transform. The bridge dispatches both names to the same handler.',
    whenToUse: ['Preferred when callers use the teleport_actor verb.'],
    whenNotToUse: ['Use set_transform to avoid alias normalization.'],
    inputProps: TRANSFORM_INPUT,
    required: [],
    requiredOneOf: ['actorName', 'actors', 'actorNames'],
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'teleport_actor', actorName: 'Cube1', location: [5, 5, 5] },
    outputProps: TRANSFORM_OUTPUT_PROPS,
    exampleOutput: TRANSFORM_OUTPUT,
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_actor_location',
    editorStates: ANY_EDITOR_STATE,
    domain: DOMAIN,
    family: FAMILY_TRANSFORM,
    summary: 'Alias of set_transform (location-only intent); normalizes to set_transform.',
    whenToUse: ['An actor must be moved to a new location.'],
    whenNotToUse: ['Use set_transform for the full transform verb.'],
    inputProps: TRANSFORM_INPUT,
    required: [],
    requiredOneOf: ['actorName', 'actors', 'actorNames'],
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_actor_location', actorName: 'Cube1', location: [100, 0, 0] },
    outputProps: TRANSFORM_OUTPUT_PROPS,
    exampleOutput: TRANSFORM_OUTPUT,
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_actor_rotation',
    editorStates: ANY_EDITOR_STATE,
    domain: DOMAIN,
    family: FAMILY_TRANSFORM,
    summary: 'Alias of set_transform (rotation-only intent); normalizes to set_transform.',
    whenToUse: ['An actor must be rotated.'],
    whenNotToUse: ['Use set_transform for the full transform verb.'],
    inputProps: TRANSFORM_INPUT,
    required: [],
    requiredOneOf: ['actorName', 'actors', 'actorNames'],
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_actor_rotation', actorName: 'Cube1', rotation: [0, 45, 0] },
    outputProps: TRANSFORM_OUTPUT_PROPS,
    exampleOutput: TRANSFORM_OUTPUT,
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_actor_scale',
    editorStates: ANY_EDITOR_STATE,
    domain: DOMAIN,
    family: FAMILY_TRANSFORM,
    summary: 'Alias of set_transform (scale-only intent); normalizes to set_transform.',
    whenToUse: ['An actor must be rescaled.'],
    whenNotToUse: ['Use set_transform for the full transform verb.'],
    inputProps: TRANSFORM_INPUT,
    required: [],
    requiredOneOf: ['actorName', 'actors', 'actorNames'],
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_actor_scale', actorName: 'Cube1', scale: [2, 2, 2] },
    outputProps: TRANSFORM_OUTPUT_PROPS,
    exampleOutput: TRANSFORM_OUTPUT,
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'get_transform',
    editorStates: ANY_EDITOR_STATE,
    domain: DOMAIN,
    family: FAMILY_TRANSFORM,
    topics: ['actor location', 'read actor location', 'actor position', 'actor rotation', 'where is the actor'],
    summary: 'Read the world transform (location, rotation, scale) of an actor.',
    whenToUse: ['The current transform of an actor must be inspected.'],
    whenNotToUse: ['The transform should be changed (use set_transform).'],
    inputProps: { actorName: P.pieActorName },
    // A group of one is required actorName. The fold with sample_motion keeps a group only when every member
    // has one, so this keeps the folded record refusing a call with neither actorName nor spawnOf.
    required: [],
    requiredOneOf: ['actorName'],
    outputProps: { location: P.location, rotation: P.rotation, scale: P.scale },
    outputRequired: [],
    effect: 'read',
    exampleInput: { action: 'get_transform', actorName: 'Cube1' },
    exampleOutput: { success: true, message: 'Transform for Cube1', location: [0, 0, 0], rotation: [0, 0, 0], scale: [1, 1, 1] },
  }),
  // One call that watches an actor over GAME time in PIE. Proving a jump, a
  // spring launch or a patrol used to be a sleep-and-poll loop whose samples
  // landed wherever the editor's frame rate put them, so a death between two
  // polls read as a teleport back to the start.
  {
    ...buildCoreRecord({
      parentTool: 'control_actor',
      action: 'sample_motion',
      editorStates: ANY_EDITOR_STATE,
      domain: DOMAIN,
      family: FAMILY_TRANSFORM,
      topics: ['sample motion', 'record trajectory', 'track actor over time', 'watch actor move', 'jump height', 'foot sliding', 'bone position over time', 'watch spawned actor', 'track projectile', 'what touched or overlapped an actor in play', 'player leaves the screen', 'camera loses the player'],
      summary: 'Watch an actor over game time in Play-In-Editor and return its location, velocity, rotation and chosen properties at every interval, plus start/end and min/max extents, in one call; it can also follow points on the actor (bones, sockets, components) with their height over the ground, press keys at exact game times (inputs), wait for another actor\'s property to change before it starts (startWhen), and judge the run by clauses (judge: always, ever, at a time, at the end, after an event), each ok, failed or unknown. The warnings say what the game logged while it ran, and a Blueprint runtime error names the node, graph and Blueprint that raised it.',
      whenToUse: [
        'A jump, spring launch, moving platform, enemy patrol or fall must be proven in PIE without a sleep-and-poll loop.',
        'The peak height, landing point or path of a moving actor is needed.',
        'An input must land at an exact moment (jump when a platform appears): inputs and startWhen run the whole timeline inside one call, so the caller\'s own delay between calls cannot shift it.',
        'Feet must be proven to plant without sliding, sinking or floating, or a hand or muzzle must be followed: points with groundTrace measure it per point.',
        'A pawn dies, or a trigger fires, and what touched it is unknown: overlaps names every actor that began touching it, sample by sample.',
        'An actor that does not exist yet must be watched from its first frame (a projectile, a thrown or dropped object, an enemy of a wave): spawnOf names its class, and the first one the game spawns after the call is watched.',
        'The player must stay on screen (a long fall the camera lags behind, a dash past its edge): judge {"expect": "outOfPicture < 0.15"}, and leftPicture says when it left, for how long and past which edge.',
        'A behaviour must be proven, not just watched: judge states what has to hold over the run (it rises 100-200 cm within 0.6 s of the key; it never falls through the floor) and judgeVerdict says whether it did.',
      ],
      whenNotToUse: ['Only the current transform is needed (use get_transform).', 'The camera itself is to be judged over standard moves (walking, turning, looking about): manage_character verify_gameplay_camera.', 'Nothing is playing and startPlay is not set: the editor world does not simulate (pass startPlay true, or start PIE with control_editor.play).'],
      inputProps: {
        actorName: P.pieActorName,
        spawnOf: { type: 'string', description: 'In place of actorName, for an actor the game has not spawned yet: its class (a Blueprint as BP_Thing or its _C path, a native class by its short name; a subclass counts too). The call waits for the first one spawned after it and watches it from its first frame; actorName in the reply names it.' },
        spawnWaitSeconds: { type: 'number', description: 'With spawnOf: game seconds to wait for the spawn (default 10, at most 30); nothing spawned ends with endedBecause spawnTimeout and no samples. The wait comes out of maxRealSeconds, so the wait and the run still answer inside it. With actorName PlayerPawn while the player has no pawn yet (Play has just begun, a menu\'s button opened a level): seconds to wait for one, ACTOR_NOT_FOUND after them.' },
        durationSeconds: { type: 'number', description: 'Game seconds to watch (default 2, at most 30). Game time, so a clock slowed with set_game_speed still covers the same span of play; a run that needs more wall-clock time than maxRealSeconds stops there (endedBecause realTimeCap).' },
        intervalSeconds: { type: 'number', description: 'Game seconds between samples (default 0.05; 0 samples every frame). At most 400 samples are kept.' },
        startPlay: { type: 'boolean', description: 'With no Play In Editor running, start one for this run of actorName (not spawnOf) and end it after, so one call plays, samples (and judges) and stops; a Play already running is used and left running. The reply says playStarted and playEnded.' },
        fps: { type: 'number', minimum: 10, maximum: 240, description: 'A fixed step for the run: the engine advances exactly 1/fps game seconds a frame until the run ends, then goes back to how it ran, so the same inputs give the same samples on any machine (60 for most games; 20 shows what a slow frame rate does to the mechanic).' },
        propertyNames: { type: 'array', items: { type: 'string' }, description: 'Actor properties read at every sample, each as JSON (a number, true or false, the name of an enum value, the path of an object, or an array of them), e.g. ["bDead", "HP"], or a component\'s as "Component.Property" ("Visual.RelativeScale3D" catches a squash on landing), the component by its name or by the actor property that holds it ("CharacterMovement.MaxWalkSpeed"); a gameplay attribute of the actor\'s ability system by its name ("Health", or "AS_Hero.Health" when two attribute sets have one) is read as its current value, a number; a name that resolves to nothing is listed under missingProperties.' },
        maxRealSeconds: { type: 'number', description: 'Wall-clock cap (default 25, at most 50): the run stops here and reports how much game time it covered, so a long run or an editor throttled to 3 fps still answers before a client that gives up at 30 s. Raise it only for a client that waits longer.' },
        inputs: {
          type: 'array',
          items: {
            type: 'object',
            properties: {
              key: { type: 'string', description: 'Key name as simulate_input takes it: SpaceBar, D, A, Left, Enter.' },
              atSeconds: { type: 'number', description: 'Game seconds after the run starts to press it (default 0).' },
              holdSeconds: { type: 'number', description: 'Game seconds to hold it (default 0.1).' },
            },
            required: ['key'],
            additionalProperties: false,
          },
          description: 'Keys pressed and released at exact game times during the run (at most 32), e.g. [{"key":"D","atSeconds":0,"holdSeconds":2},{"key":"SpaceBar","atSeconds":0.6,"holdSeconds":0.2}]. A key still held when the run ends is released. Keys go to the game only (a focused game widget, else its viewport and player), never to an editor panel: a key no play session takes is sent nowhere and marked routedToPIE false, and a release after Play stopped is dropped. Pressing keys acts on the game (Escape stops Play), so a call that sends inputs needs the write scope as well as read, unlike watching alone, and is not safe to retry: a retry presses them again.',
        },
        points: {
          type: 'array', items: { type: 'string' }, maxItems: 8,
          description: 'Places on the actor sampled with it (at most 8): a component by its name (LegL), a bone or socket of any of its components (foot_l, hand_r), or a component\'s own socket as Component.Socket (Weapon.Muzzle). Each sample\'s points gives each one\'s world location [x, y, z]; a name the actor lacks is refused with the names it has. Fewer samples are kept with points: 400 x 2 / (2 + points).',
        },
        groundTrace: { type: 'boolean', description: 'With points: each sample\'s aboveGround gives each point\'s height over the first surface below it that blocks Visibility (the actor and what is attached to it ignored), negative when the point is inside that surface, and pointStats sums up its contact.' },
        contactCm: { type: 'number', description: 'With groundTrace: how far above its own lowest height a point still counts as planted (default 2 cm), so an ankle bone that never reaches the floor still counts as down when the foot is.' },
        overlaps: { type: 'boolean', description: 'Also watch which actors overlap the watched one, checked every frame: a sample names those that began (overlapsBegan) or stopped (overlapsEnded) touching it since the sample before, and overlapped lists every actor it touched. Finds what killed a pawn, what a pickup or trigger fired on, or an enemy wandering into a spawn point.' },
        picture: { type: 'boolean', description: 'Also watch whether the actor stays in the player\'s picture: each sample\'s outOfPicture is the game seconds since any of its body (its meshes, not its effects) was inside (0 while some is), and leftPicture lists each time it left. A judge clause that reads outOfPicture turns this on. It tells where the actor is, not what stands in front of it, and a death, a respawn or a cutscene camera leaves the picture on purpose: judge the stretch that counts (after, withinSeconds). Needs a player looking, which Simulate has not.' },
        feel: { type: 'boolean', description: 'Also sum up how the move feels, in feel: the run samples every frame (unless intervalSeconds is given, so durations past about 6 s at 60 fps hit the 400-sample cap) and reads the jump (takeoffAt, height, timeToApex, airTime, fallOverRise: the fall\'s time against the rise\'s, landingSpeed), the run across the ground (topSpeed, timeTo90 to reach 90% of it, and once the last key is up stopTime and stopDistance), each input key\'s latency to the first frame whose motion differs from the frame it went down in (latency, latencyFrames, moved false when nothing moved), and the player camera\'s peakJerk and meanJerk (m/s3: a camera that snaps instead of easing reads high). A rise under 20 cm is no jump; a top speed under 30 cm/s no run. Times are game seconds since the run started, as inputs take them.' },
        startWhen: {
          type: 'object',
          properties: {
            actorName: { type: 'string', description: 'Actor whose property starts the run.' },
            propertyName: { type: 'string', description: 'That actor\'s property, as propertyNames reads it: bActorEnableCollision, or a component\'s as Component.Property (CharacterMovement.MovementMode starts the run on a landing when equals is MOVE_Walking).' },
            equals: { description: 'Value that starts the run, as samples show it (true, false, 3, "Walking").' },
            waitForChange: { type: 'boolean', description: 'Default true: start only when the value BECOMES equals (a platform appearing), not while it already is.' },
            maxWaitSeconds: { type: 'number', description: 'Game seconds to wait before giving up with endedBecause startWhenTimeout (default 10, at most 30).' },
          },
          required: ['actorName', 'propertyName', 'equals'],
          additionalProperties: false,
          description: 'Hold the run (samples and inputs) until another actor\'s property takes a value, so the timeline starts on a game event instead of whenever the call arrived.',
        },
        calls: {
          type: 'array',
          minItems: 1,
          maxItems: 16,
          items: {
            type: 'object',
            properties: {
              atSeconds: { type: 'number', description: 'Game seconds after the run starts to make the call (default 0).' },
              actorName: { type: 'string', description: 'The actor in the running game, or GameInstance, GameMode, GameState, PlayerController, PlayerPawn, PlayerState or HUD, as call_actor_function takes it.' },
              componentName: { type: 'string', description: 'Call it on this component of the actor instead.' },
              functionName: { type: 'string', description: 'The function to call, as call_actor_function takes it.' },
              arguments: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Its arguments by parameter name, as call_actor_function takes them.' },
            },
            required: ['actorName', 'functionName'],
            additionalProperties: false,
          },
          description: 'Functions called at exact game times inside the run (at most 16), as inputs press keys: an event no key reaches (activate an ability by tag, tell a door to open) lands on the same timeline the samples and judge read. Each call is call_actor_function\'s, so a call that sends calls needs its elevated consent grant and destructive scope: describe with param calls gives the grant. callsApplied says when each ran and what it returned. Every actor, component and function is checked before the run starts; a console (exec) function is refused, as call_actor_function refuses it.',
        },
        watch: {
          type: 'array',
          minItems: 1,
          maxItems: 4,
          items: {
            type: 'object',
            properties: {
              actorName: { type: 'string', description: 'Another actor in the running game, sampled beside the watched one.' },
              propertyNames: { type: 'array', items: { type: 'string' }, description: 'Its properties read at every sample, as propertyNames reads them.' },
            },
            required: ['actorName'],
            additionalProperties: false,
          },
          description: 'Other actors sampled with the watched one (at most 4): each sample\'s watched gives each one\'s location, rotation and its propertyNames, under the name given, so judge can say what one must do while the other moves ("Door.bOpen == true", "Crate.location.z in 0..10").',
        },
        judge: {
          type: 'array',
          minItems: 1,
          maxItems: 16,
          items: {
            type: 'object',
            properties: {
              expect: { type: 'string', description: 'What a sample must show: location.x/y/z, velocity.x/y/z, rotation.pitch/yaw/roll, outOfPicture (seconds: see picture), a name from propertyNames, or a watched actor\'s as <actorName>.location.z, <actorName>.rotation.yaw or <actorName>.<property>, compared with >, >=, <, <=, == or != to a number (or a word for == and !=), or "in low..high"; terms joined with and, each optionally not: "location.z in 120..220", "not bDead == true".' },
              when: { type: 'string', enum: ['always', 'ever', 'atEnd', 'at'], description: 'always (default): every sample in the window; ever: at least one; atEnd: the last sample; at: the first sample at or after atSeconds.' },
              atSeconds: { type: 'number', description: 'With when at: game seconds into the run (or after after first held).' },
              after: {
                type: 'object',
                properties: { expect: { type: 'string', description: 'What must hold first, in the same form; the first sample where it does opens the window.' } },
                required: ['expect'],
                additionalProperties: false,
                description: 'Judge only from the first sample where this holds (the key went down, a door opened); one that never holds fails a full run.',
              },
              withinSeconds: { type: 'number', description: 'With after: how many game seconds the window stays open.' },
            },
            required: ['expect'],
            additionalProperties: false,
          },
          description: 'Clauses the run is judged by once it ends, each over the samples (1-16): "pressing Jump lifts the pawn 100-200 cm within 0.6 s" is [{"after": {"expect": "velocity.z > 0"}, "expect": "location.z in 150..250", "when": "ever", "withinSeconds": 0.6}]. Each gets ok, failed (the time and the values read) or unknown (the run ended before it could be judged, or a value it names is in no sample); judgeVerdict sums them up.',
        },
      },
      required: [],
      requiredOneOf: ['actorName', 'spawnOf'],
      outputProps: {
        actorName: { type: 'string', description: 'The actor watched.' },
        samples: {
          type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
          description: 'One entry per sample: t (game seconds since the start), location [x, y, z], velocity [x, y, z] (cm/s: the movement or physics velocity, or for an actor moved by setting its location, the one its positions show since the sample before), rotation [pitch, yaw, roll] in degrees (on the first sample and on each one where it changed, so a sample without it still has the last one written), properties, with points their world locations (points) and heights over the ground (aboveGround, with groundTrace; a point with nothing below it within 10 m is left out), and with overlaps the actors that began or stopped touching it since the sample before (overlapsBegan, overlapsEnded), with picture outOfPicture, and with watch each watched actor\'s location, rotation and properties under its name (watched).',
        },
        overlapped: { type: 'array', items: { type: 'string' }, description: 'With overlaps: every actor that touched the watched one during the run, first touch first; empty when nothing did.' },
        leftPicture: {
          type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
          description: 'With picture: one entry for each time all of the actor left the player\'s picture, empty when it never did: from (game seconds since the start, when any of it was last inside, or the first look when none was), seconds (from then to the last sample it was still out), edge (left, right, top, bottom, or behind the camera), location (where it was at the first sample outside) and camera (the actor the player looked through, so a cutscene\'s camera shows).',
        },
        passedThrough: {
          type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
          description: 'Surfaces the actor went through between two frames while its collision was on, checked every frame, at most three: t, actorName and componentName of the surface, location and speed (cm/s). A fast physics body crosses a thin surface (a Plane has no thickness) between physics steps; a warning says so.',
        },
        sampleCount: { type: 'number', description: 'How many samples were taken.' },
        gameSeconds: { type: 'number', description: 'Game time covered.' },
        realSeconds: { type: 'number', description: 'Wall-clock time the run took.' },
        endedBecause: { type: 'string', description: 'duration, realTimeCap, sampleCap, actorDestroyed (the actor was destroyed while its level kept running), levelChanged (the game loaded a level and PIE runs on in it: a death that reloads the level, or travel to the next one), worldEnded (PIE stopped), startWhenTimeout (startWhen never happened within maxWaitSeconds), spawnTimeout (spawnOf: nothing of the class spawned within spawnWaitSeconds) or gamePaused (game time stood still for 3 s: a title or pause menu holds the game; the warning says how to get past it).' },
        inputsApplied: {
          type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
          description: 'One entry per input: key, at, hold, and down/up, the game seconds since the start when it was pressed and released (up is when the run ended for a key still held); routedToPIE false when no play session took the key, which then went nowhere.',
        },
        waitedSeconds: { type: 'number', description: 'Game seconds spent waiting for startWhen before the run began, or for a spawnOf spawn that never came.' },
        start: { type: 'array', items: { type: 'number' }, description: 'First sampled location.' },
        end: { type: 'array', items: { type: 'number' }, description: 'Last sampled location.' },
        min: { type: 'array', items: { type: 'number' }, description: 'Smallest x, y and z sampled (the lowest point is min[2]).' },
        max: { type: 'array', items: { type: 'number' }, description: 'Largest x, y and z sampled (the peak height is max[2]).' },
        missingProperties: { type: 'array', items: { type: 'string' }, description: 'propertyNames the actor\'s class does not have.' },
        pointStats: {
          type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
          description: 'Per point: min and max [x, y, z] over the run; with groundTrace also minAboveGround and maxAboveGround (a negative minimum means it sank into the surface, a large one that it never touched it), contactSeconds (time spent planted) and contactSlip (cm it moved across the ground while planted: a planted foot that slides shows here).',
        },
        feel: {
          type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
          description: 'With feel: frames and frameMs (the mean frame time, so latencyFrames can be read as time), then, each only where it applies, jump {takeoffAt, height, timeToApex, landed, airTime, fallOverRise, landingSpeed}, run {topSpeed, timeTo90, stopTime, stopDistance}, keys [{key, downAt, moved, latency, latencyFrames}] and camera {peakJerk, peakJerkAt, meanJerk}.',
        },
        windowRestored: { type: 'boolean', description: 'True when the editor window was minimized and put back on screen, without taking focus, for the run only: for picture and for points on a bone or socket, which need the game drawn, and before UE 5.1 for every run. The game runs at full speed for the run wherever the window is.' },
        judge: {
          type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
          description: 'With judge: one verdict per clause, in order: clause (its index), verdict (ok, failed or unknown), atSeconds (the sample that decided it), read (the values that sample held) and why (for an unknown, or an after that never held).',
        },
        callsApplied: {
          type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
          description: 'With calls: one entry per call: functionName, atSeconds, calledAt (game seconds since the start; null when the run ended first) and its outputs, or error.',
        },
        judgeVerdict: { type: 'string', enum: ['ok', 'failed', 'unknown'], description: 'With judge: ok when every clause is ok, failed when any failed, else unknown. Unknown is never a pass.' },
        fixedFps: { type: 'number', description: 'With fps: the fixed step the run used (fps held to 10-240).' },
        playStarted: { type: 'boolean', description: 'With startPlay: true when this call started the Play it ran in (it then ended it).' },
        playEnded: { type: 'boolean', description: 'With startPlay: whether that Play had ended when the reply was sent (false after 20 s).' },
      },
      outputRequired: [],
      effect: 'read',
      // Watching is a read; pressing keys acts on the game, and a retry presses them again. A call runs a function as
      // call_actor_function does, so it carries that capability's destructive scope and elevated consent.
      // startPlay starts and ends a Play, as control_editor play does with write scope.
      policyOverride: { raisedBy: { inputs: 'write', calls: 'destructive', startPlay: 'write' }, consentRaisedBy: { calls: 'elevated' } },
      behavior: { idempotency: 'non-idempotent', safeToRetry: false },
      costLatency: 'interactive',
      exampleInput: { action: 'sample_motion', actorName: 'PlayerPawn', durationSeconds: 1.5, propertyNames: ['bDead'] },
      exampleOutput: {
        success: true, message: '31 samples of BP_Hero_C_0 over 1.50 game seconds (duration)',
        actorName: 'BP_Hero_C_0', sampleCount: 31, gameSeconds: 1.5, realSeconds: 3.2, endedBecause: 'duration',
        samples: [{ t: 0, location: [8500, 0, 56.1], velocity: [0, 0, 0], rotation: [0, 90, 0], properties: { bDead: false } }],
        start: [8500, 0, 56.1], end: [9310, 0, 130.2], min: [8500, 0, 56.1], max: [9310, 0, 302.4],
      },
    }),
  },
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'apply_force',
    topics: ['push actor', 'apply impulse', 'add impulse', 'kick a physics object in play'],
    editorStates: ['pie', 'simulate'],
    domain: DOMAIN,
    family: FAMILY_PHYSICS,
    summary: 'Push a physics object in the running game with one impulse; the reply gives the mass it moved and the speed the push gave it.',
    whenToUse: ['A physics object in the running game must be pushed, knocked or launched, to see that it slides, rolls or flies as meant.'],
    whenNotToUse: [
      'The game is not running: the editor world never steps physics (start it with control_editor play).',
      'An actor must fall or tumble from the start: set bSimulatePhysics on its mesh component (control_actor edit_component).',
    ],
    inputProps: { actorName: P.pieActorName, force: P.force },
    required: ['actorName', 'force'],
    effect: 'write',
    costLatency: 'interactive',
    outputProps: {
      massKg: { type: 'number', description: 'Mass of the body pushed: the root when it is a physics body, else a part that simulates, else the first mesh.' },
      velocityChange: { type: 'array', items: { type: 'number' }, description: 'Speed [x, y, z] in cm/s the push gave it (force / massKg); friction and gravity act on it from the next frame.' },
    },
    exampleInput: { action: 'apply_force', actorName: 'Crate1', force: [30000, 0, 0] },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'randomize_transforms',
    domain: DOMAIN,
    family: FAMILY_TRANSFORM,
    topics: ['randomize rotation', 'random scale', 'randomize the rotation of the trees', 'vary the rocks so no two look the same'],
    summary: 'Give placed actors seeded random turns, tilts, sizes and nudges around where they stand, so scattered rocks, trees and props do not look set by hand: yaw turned by up to yaw degrees either way, pitch and roll by up to tilt, scale multiplied by a factor between scale[0] and scale[1], location moved by up to offset cm along X and Y. The same seed and the same actors in the same order give the same result. Every name is found before anything is touched; one undo step, and where each actor ends up is checked like any move.',
    whenToUse: ['Copies of a prop (rocks, trees, crates, barrels) placed in a row or a grid look repeated and should vary.'],
    whenNotToUse: ['Exact values are wanted: use set_transform.', 'Actors should rest on the ground afterwards: run fix_placement.'],
    inputProps: {
      actorNames: { type: 'array', minItems: 1, maxItems: 1000, items: { type: 'string' }, description: 'The actors, by label or name.' },
      yaw: { type: 'number', minimum: 0, maximum: 180, description: 'Most degrees each actor turns about Z, either way (180 faces it anywhere; default 0).' },
      tilt: { type: 'number', minimum: 0, maximum: 90, description: 'Most degrees pitch and roll each change, either way (default 0).' },
      scale: { type: 'array', items: { type: 'number' }, minItems: 2, maxItems: 2, description: '[min, max]: each actor\'s scale is multiplied by a factor between them (default [1, 1]; 0 < min <= max, else INVALID_ARGUMENT).' },
      offset: { type: 'number', minimum: 0, description: 'Most cm each actor moves along X and along Y (default 0). A call that varies nothing is INVALID_ARGUMENT.' },
      seed: { type: 'integer', description: 'The random seed (default 1): the same seed gives the same result.' },
    },
    required: ['actorNames'],
    outputProps: {
      actors: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each actor as {actor, location [x, y, z], rotation [pitch, yaw, roll], scale [x, y, z]}, read back.' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: the changes are one step.' },
    },
    outputRequired: [],
    effect: 'write',
    costLatency: 'instant',
    costResources: 'low',
    exampleInput: { action: 'randomize_transforms', actorNames: ['Rock_1', 'Rock_2', 'Rock_3'], yaw: 180, scale: [0.8, 1.25], seed: 7 },
    exampleOutput: { success: true, message: 'Randomized 3 actor(s).', actors: [{ actor: 'Rock_1', location: [0, 0, 0], rotation: [0, 112.4, 0], scale: [1.13, 1.13, 1.13] }] },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'align_actors',
    domain: DOMAIN,
    family: FAMILY_TRANSFORM,
    topics: ['align actors', 'line up the actors', 'align the tops of the shelves', 'square up a row of crates', 'make the fronts flush', 'line up fence posts or pillars in a row'],
    summary: 'Line actors up on one axis, as a level designer squares up a row of crates, the tops of shelves or the fronts of buildings: each actor moves along axis only, so the edge it is aligned by (the min, max or center of its bounds, or its pivot) lands on the first actor\'s, or on value. Every name is found before anything moves (ACTOR_NOT_FOUND changes nothing); the moves are one undo step (none when nothing moves), dryRun reports them without moving, and where an actor lands is checked like any move.',
    whenToUse: ['A row of props placed by hand should stand on one line.', 'Shelves, walls or buildings should share a top, a bottom or a front.'],
    whenNotToUse: ['The gaps between them should be even: use distribute_actors.', 'Positions should land on a grid: use snap_to_grid.', 'Actors should rest on the floor: use fix_placement.'],
    inputProps: {
      actorNames: { type: 'array', minItems: 1, maxItems: 500, items: { type: 'string' }, description: 'The actors, by label or name; the first is the one the others line up with, unless value is given (then one is enough, else INVALID_ARGUMENT).' },
      axis: { type: 'string', enum: ['x', 'y', 'z'], description: 'The axis they line up on: each actor moves along it only (z lines up tops or bottoms).' },
      edge: { type: 'string', enum: ['min', 'max', 'center', 'pivot'], description: 'What lines up: the low side of the bounds (min), the high side (max: the tops on z), their center (default), or the actor\'s pivot.' },
      value: { type: 'number', description: 'The coordinate in cm the edge lands on, in place of the first actor\'s.' },
      dryRun: { type: 'boolean', description: 'Report where each would go; nothing moves (default false).' },
    },
    required: ['actorNames', 'axis'],
    outputProps: {
      actors: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each actor as {actor, from [x, y, z], to [x, y, z], movedCm}.' },
      line: { type: 'number', description: 'The coordinate the edges were lined up on.' },
      moved: { type: 'number', description: 'Actors that moved (or would, under dryRun).' },
      dryRun: { type: 'boolean', description: 'Whether nothing was moved.' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: the moves are one step. Absent under dryRun and when nothing moved.' },
    },
    outputRequired: [],
    effect: 'write',
    costLatency: 'instant',
    costResources: 'low',
    exampleInput: { action: 'align_actors', actorNames: ['Shelf_1', 'Shelf_2', 'Shelf_3'], axis: 'z', edge: 'max' },
    exampleOutput: { success: true, message: 'Aligned 2 of 3 actor(s): their max on z = 210.0.', actors: [{ actor: 'Shelf_2', from: [300, 0, 95], to: [300, 0, 105], movedCm: 10 }], line: 210, moved: 2, dryRun: false },
  }),
];

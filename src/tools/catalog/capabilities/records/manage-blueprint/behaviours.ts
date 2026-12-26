/**
 * Gameplay behaviours written into an Actor Blueprint from the plugin's recipe files
 * (McpBlueprintBehaviour::Author): health, damage on touch, pickups, sprint, shooting, chasing, patrolling, a turret, a stomp, an explosive, a moving platform, player controls, respawning, a goal, a launch pad, a teleporter, a falling platform, a time limit, a spawner, a dash, a sound or a cutscene on walking in, a health bar and counters on screen, a hint on screen, and a game over. Folded
 * into blueprint.add_behaviour (selector behaviour). Every one is all or nothing,
 * re-runnable (a second run replaces the first), compiled and saved.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { P } from './properties.js';

const BEHAVIOUR_OUTPUT = {
  compiled: { type: 'boolean', description: 'The Blueprint compiled with the behaviour.' },
  saved: { type: 'boolean', description: 'The Blueprint was saved.' },
  variables: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'The variables it uses: {name, status added, redefaulted or kept}.' },
  functions: { type: 'array', items: { type: 'string' }, description: 'Functions it added, which other logic can call.' },
  dispatchers: { type: 'array', items: { type: 'string' }, description: 'Event dispatchers it added, which other logic can bind.' },
} as const;

const SOUND_PATH = { type: 'string', description: 'Sound asset played at the actor: where a pickup was collected, a goal when the player reaches it, a pad on each launch, where a teleported pawn arrives, or an explosive blows up; for sound_trigger (required there), the sound a player hears on walking in.' } as const;
const COOLDOWN = { type: 'number', description: 'Seconds before it works again: before a Character can dash again, or before a teleporter takes a pawn after one arrived on it (default 1).' } as const;
// Sound and sequence triggers share it: a folded family keeps one description per shared parameter.
const ONCE = { type: 'boolean', description: 'Play only the first time a player walks in: the sound of sound_trigger (default false: every time), the cutscene of sequence_trigger (default true).' } as const;

// A folded family keeps one description per shared parameter, so the key-driven behaviours share these texts.
const KEY = { type: 'string', description: 'The key that drives it: held to sprint (default LeftShift), pressed to shoot (default LeftMouseButton) or to dash (default Q). Any key name works: SpaceBar, Gamepad_RightTrigger, Gamepad_FaceButton_Right.' } as const;
const INPUT_ACTION = { type: 'string', description: 'An Input Action to use instead of the one the behaviour makes next to the Blueprint (IA_Sprint, IA_Shoot, IA_Dash).' } as const;
const MAPPING_CONTEXT = { type: 'string', description: 'The Input Mapping Context its keys go in (the project\'s own); default the one the pawn already registers, else /Game/Input/IMC_MCP.' } as const;

// The HUD behaviours share these: a folded family keeps one description per shared parameter and output.
const WIDGET_PATH = { type: 'string', description: 'A Widget Blueprint to show instead of the one made next to the Blueprint under UI/ (WBP_HealthBar, WBP_<variable>Counter, WBP_GameOver, WBP_Hint). One without the bar or the text gets it: the health bar HUD piece (add_game_widget), a text at the top right, a full-screen shade with the message, or a dark box at the bottom with the hint.' } as const;
const TEXT_NAME = { type: 'string', description: 'The TextBlock in the widget that the behaviour writes: the count of counter_hud (default <variable>Counter), or the message of game_over (default GameOver_Text) or of a hint (default Hint_Text). A text named here must already be in the widget.' } as const;
const MESSAGE = { type: 'string', description: 'The text shown: a game over\'s message (default GAME OVER), or the hint itself (required for hint).' } as const;
const HUD_OUTPUT = {
  ...BEHAVIOUR_OUTPUT,
  widgetPath: { type: 'string', description: 'The Widget Blueprint shown.' },
  createdAssets: { type: 'array', items: { type: 'string' }, description: 'The Widget Blueprint this call made; it stays if the Blueprint is rolled back.' },
} as const;

// Shoot and turret share these: a folded family keeps one description per shared parameter.
const PROJECTILE_CLASS = { type: 'string', description: 'The projectile it shoots: a Blueprint path (/Game/Weapons/BP_Fireball) or class path.' } as const;
const PROJECTILE_SPEED = { type: 'number', description: 'Launch speed, units per second (default 3000).' } as const;
const FIRE_RATE = { type: 'number', description: 'Most shots a minute (default 300 for shoot, 60 for turret).' } as const;

// Chase and patrol share these: a pawn patrols and chases with one behaviour, and both read the same variables.
const CHASE_RANGE = { type: 'number', description: 'Distance within which the pawn chases the player, in units: chase defaults to 2000, and a patrol chases only when given one (default 0, or the range of a chase it takes over).' } as const;
const STOP_DISTANCE = { type: 'number', description: 'How close it gets to the player before it stops, in units (default 100).' } as const;
// Patrol and moving platform share these: a folded family keeps one description per shared parameter.
const ROUTE_POINTS = { type: 'array', items: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 }, description: 'The route: [x, y, z] offsets from where the actor starts, in world axes, visited in turn and looped (default [[500, 0, 0], [0, 0, 0]], back and forth). Each placed copy keeps its own route (PatrolPoints or PlatformPoints is instance editable).' } as const;
const WAIT_TIME = { type: 'number', description: 'Seconds it waits at each point (default 1).' } as const;
const REPLACED = { type: 'array', items: { type: 'string' }, description: 'Behaviours this one took over and removed first: a patrol takes over a chase (Chase), a stomp a damage on touch (DamageOnTouch).' } as const;
const USE_PATHFINDING = { type: 'boolean', description: 'Follow the navigation mesh (default true; the level needs a NavMeshBoundsVolume, from manage_level_structure create_volume); false heads straight for the player or the next point.' } as const;

const OVERLAP_NOTE = 'It fires on overlap, so the actor needs a component that overlaps pawns (a sphere or box with the Trigger or OverlapAllDynamic profile).';

const BEHAVIOUR = {
  family: 'behaviour',
  effect: 'write',
  behavior: { idempotency: 'idempotent' },
  latency: 'interactive',
  resources: 'medium',
  outputProps: BEHAVIOUR_OUTPUT,
} as const;

export const BEHAVIOURS_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    action: 'add_health',
    ...BEHAVIOUR,
    topics: ['health', 'take damage', 'player health', 'enemy health', 'die when health is zero', 'invincible after getting hit', 'health of a castle, a base or a building', 'make the enemy die when shot or hit'],
    summary: 'Give an actor health: Health and MaxHealth variables, damage from any source (ApplyDamage, a pain causing volume, a projectile) lowers it and negative damage heals, a Heal function, OnHealthChanged and OnDied dispatchers, and optional destroy on death.',
    whenToUse: ['A player, enemy or breakable object must take damage and die; behaviour health_hud shows it on screen.'],
    whenNotToUse: ['The project uses the Gameplay Ability System for attributes (use manage_gas).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      maxHealth: { type: 'number', description: 'Starting and largest health (default 100).' },
      destroyOnDeath: { type: 'boolean', description: 'Destroy the actor when its health reaches 0 (default false; OnDied fires either way).' },
      invulnerableTime: { type: 'number', description: 'Seconds after a hit during which further damage is ignored, so one touch costs one hit (default 0, none); heals still count.' },
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_health', blueprintPath: '/Game/Blueprints/BP_Enemy', maxHealth: 50, destroyOnDeath: true },
  }),
  buildRecord({
    action: 'add_damage_on_touch',
    ...BEHAVIOUR,
    topics: ['damage on touch', 'hazard', 'spikes', 'spike trap', 'spikes kill the player', 'lava kills the player', 'player dies in lava', 'hurts the player on contact', 'knockback', 'knock the player back', 'push back whoever touches or hits it'],
    summary: `Make an actor damage whatever touches it: ApplyDamage with TouchDamage on each overlap, which an actor with health loses (a negative amount heals); with knockback a touching Character is also launched away from it. ${OVERLAP_NOTE}`,
    whenToUse: ['Spikes, lava, an enemy body or a fire must hurt what touches it.'],
    whenNotToUse: ['A whole area must hurt or kill (use manage_level_structure create_volume with a pain causing or kill Z volume).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      damage: { type: 'number', description: 'Damage on each touch (default 10; negative heals).' },
      knockback: { type: 'number', description: 'Speed a touching Character is launched away from the actor at, in units per second (default 0, none).' },
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_damage_on_touch', blueprintPath: '/Game/Blueprints/BP_Spikes', damage: 25 },
  }),
  buildRecord({
    action: 'add_pickup',
    ...BEHAVIOUR,
    topics: ['pickup', 'health pickup', 'collectible', 'coin', 'collect coins', 'item pickup', 'pick up a key', 'heal the player', 'add a health potion or a health pack'],
    summary: `Make an actor a pickup: a pawn that touches it collects it, which heals the pawn (heal) or adds to a number variable of the collector class (coins, keys, ammo), plays a sound and destroys the pickup. ${OVERLAP_NOTE}`,
    whenToUse: ['A health pack, coin, key or ammo box must be collected by walking into it.'],
    whenNotToUse: ['The item must go into an inventory system (use manage_inventory).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      heal: { type: 'number', description: 'Health given to the pawn that collects it; it reaches an actor with health (add_health) as negative damage.' },
      collectorClass: { type: 'string', description: 'Instead of heal: the class that collects it (a Blueprint path such as /Game/Blueprints/BP_Player), whose variableName goes up by amount.' },
      variableName: { type: 'string', description: 'With collectorClass: the collector\'s Int or Float variable (Coins).' },
      amount: { type: 'number', description: 'With collectorClass: added each time (default 1).' },
      soundPath: SOUND_PATH,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_pickup', blueprintPath: '/Game/Blueprints/BP_Coin', collectorClass: '/Game/Blueprints/BP_Player', variableName: 'Coins', amount: 1 },
  }),
  buildRecord({
    action: 'add_sprint',
    ...BEHAVIOUR,
    topics: ['sprint', 'hold shift to sprint', 'sprint key', 'faster while a key is held'],
    summary: 'Give a Character a sprint: while the key is held its MaxWalkSpeed is sprintSpeed, and on release the walk speed it had at BeginPlay comes back. The key gets an Input Action and a mapping, registered when the character is possessed.',
    whenToUse: ['The player must run faster while holding a key.'],
    whenNotToUse: ['The walk speed itself must change (use manage_character configure_character walkSpeed).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      sprintSpeed: { type: 'number', description: 'MaxWalkSpeed while sprinting, cm/s (default 1000).' },
      key: KEY,
      inputActionPath: INPUT_ACTION,
      mappingContextPath: MAPPING_CONTEXT,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_sprint', blueprintPath: '/Game/Blueprints/BP_Player', sprintSpeed: 900 },
  }),
  buildRecord({
    action: 'add_shoot',
    ...BEHAVIOUR,
    topics: ['shoot', 'player shoots', 'fire projectiles', 'shoot fireballs', 'click to shoot', 'make bullets or projectiles hurt enemies'],
    summary: 'Give a pawn a key that shoots: each press spawns projectileClass in front of it, facing its way and owned by it, and launches it at projectileSpeed, at most fireRate shots a minute. The key gets an Input Action and a mapping, registered when the pawn is possessed.',
    whenToUse: ['The player (or any possessed pawn) must shoot projectiles with a key; a projectile from manage_combat create_combat_asset damages what it hits and never hits its shooter.'],
    whenNotToUse: ['A weapon actor the pawn holds must do the shooting (use manage_combat configure_projectile for its Fire function).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      projectileClass: PROJECTILE_CLASS,
      projectileSpeed: PROJECTILE_SPEED,
      fireRate: FIRE_RATE,
      key: KEY,
      inputActionPath: INPUT_ACTION,
      mappingContextPath: MAPPING_CONTEXT,
    },
    required: ['blueprintPath', 'projectileClass'],
    exampleInput: { action: 'add_shoot', blueprintPath: '/Game/Blueprints/BP_Player', projectileClass: '/Game/Weapons/BP_Fireball', key: 'LeftMouseButton' },
  }),
  buildRecord({
    action: 'add_chase',
    ...BEHAVIOUR,
    topics: ['chase the player', 'enemy chases the player', 'enemy follows the player', 'follow the player', 'make the enemy attack the player'],
    summary: 'Make a pawn chase the player: every quarter second, while the player is within chaseRange, its AI controller moves it toward the player and stops stopDistance away; out of range it stops. The pawn is set to be possessed by an AI controller when placed or spawned.',
    whenToUse: ['An enemy or creature must run after the player; with usePathfinding (default) the level needs a NavMeshBoundsVolume (manage_level_structure create_volume), without it the pawn heads straight for the player.'],
    whenNotToUse: ['The pawn walks a route too (behaviour patrol, which chases with chaseRange; chase refuses a pawn that patrols).', 'Senses, cover or decisions beyond chasing (use manage_ai with a Behavior Tree or State Tree).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      chaseRange: CHASE_RANGE,
      stopDistance: STOP_DISTANCE,
      usePathfinding: USE_PATHFINDING,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_chase', blueprintPath: '/Game/Blueprints/BP_Enemy', chaseRange: 1500, stopDistance: 120 },
  }),
  buildRecord({
    action: 'add_patrol',
    ...BEHAVIOUR,
    topics: ['patrol', 'ai patrol', 'enemy patrol', 'patrol between points', 'guard patrol', 'patrol route', 'walk back and forth', 'patrol and chase the player', 'waypoints', 'walk between waypoints', 'enemy follows a path', 'guard an area', 'npc walks around'],
    summary: 'Make a pawn patrol: its AI controller walks it to each of points in turn (offsets from where it starts), it waits waitTime at each and the route loops; with chaseRange it chases the player who comes that close and goes back to its route after. A chase the pawn already has is taken over. The pawn is set to be possessed by an AI controller when placed or spawned.',
    whenToUse: ['An enemy or guard must walk a route, and may chase the player who comes close.'],
    whenNotToUse: ['Senses, cover or decisions beyond walking a route and chasing (use manage_ai with a Behavior Tree or State Tree).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      points: ROUTE_POINTS,
      waitTime: WAIT_TIME,
      chaseRange: CHASE_RANGE,
      stopDistance: STOP_DISTANCE,
      usePathfinding: USE_PATHFINDING,
    },
    required: ['blueprintPath'],
    outputProps: { ...BEHAVIOUR_OUTPUT, replaced: REPLACED },
    exampleInput: { action: 'add_patrol', blueprintPath: '/Game/Blueprints/BP_Guard', points: [[600, 0, 0], [600, 400, 0], [0, 0, 0]], chaseRange: 1200 },
  }),
  buildRecord({
    action: 'add_moving_platform',
    ...BEHAVIOUR,
    topics: ['moving platform', 'elevator', 'lift', 'platform that moves back and forth', 'platform that moves up and down', 'move an actor over time'],
    summary: 'Make an actor a moving platform or an elevator: it travels to each of points in turn (offsets from where it starts) at speed, waits waitTime at each, and loops; a Character standing on it rides along. Its root must be movable (a Blueprint made with manage_blueprint create is).',
    whenToUse: ['A platform, lift or elevator must travel a route by itself, every placed copy of a Blueprint alike (each copy keeps its own PlatformPoints).'],
    whenNotToUse: ['One placed actor must spin or travel (control_actor edit_component with a RotatingMovement or InterpToMovement component).', 'A pawn must walk a route (behaviour patrol).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      points: ROUTE_POINTS,
      speed: { type: 'number', description: 'Units per second it travels between points (default 200).' },
      waitTime: WAIT_TIME,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_moving_platform', blueprintPath: '/Game/Blueprints/BP_Lift', points: [[0, 0, 400], [0, 0, 0]], speed: 250, waitTime: 2 },
  }),
  buildRecord({
    action: 'add_stomp',
    ...BEHAVIOUR,
    topics: ['stomp', 'jump on enemies', 'enemy dies when jumped on', 'jump on enemies to kill them', 'bounce off enemies'],
    summary: 'Make an enemy the player defeats by landing on it: a player-controlled Character that lands on top of the actor bounces up at bounceSpeed and the actor dies (with the health behaviour it takes damage enough to die, else it is destroyed); one that bumps it from the side or below takes sideDamage, at most once a second.',
    whenToUse: ['A platformer enemy must die when the player jumps on it, and hurt the player who walks into it. A damage_on_touch the actor has is taken over (it would hurt the stomping player too); its damage becomes sideDamage when none is given.'],
    whenNotToUse: ['A hazard must hurt whatever touches it, from above too (behaviour damage_on_touch).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      bounceSpeed: { type: 'number', description: 'Upward speed the stomping Character bounces off at, units per second (default 600).' },
      sideDamage: { type: 'number', description: 'Damage to a player Character that bumps it from the side or below, at most once a second (default 0, none, or the damage of a damage_on_touch it takes over).' },
    },
    required: ['blueprintPath'],
    outputProps: { ...BEHAVIOUR_OUTPUT, replaced: REPLACED },
    exampleInput: { action: 'add_stomp', blueprintPath: '/Game/Blueprints/BP_Walker', sideDamage: 20 },
  }),
  buildRecord({
    action: 'add_explosive',
    ...BEHAVIOUR,
    topics: ['explosive barrel', 'explosion', 'blow up', 'barrel that explodes', 'explode when destroyed', 'chain reaction'],
    summary: 'Make an actor with health explode when it dies: every actor within explosionRadius with a clear line to it takes up to explosionDamage (less with distance), effectPath plays and soundPath sounds at the spot, and the actor is gone. An explosive the blast kills explodes in turn.',
    whenToUse: ['A barrel, crate or mine must blow up when shot or hit, hurting what stands near; it needs the health behaviour, so damage from any source sets it off.'],
    whenNotToUse: ['Damage must happen on touch (behaviour damage_on_touch).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      explosionDamage: { type: 'number', description: 'Damage at the centre of the blast, less toward its edge (default 50).' },
      explosionRadius: { type: 'number', description: 'Radius of the blast in units (default 400); walls between it and an actor shield that actor.' },
      effectPath: { type: 'string', description: 'A Niagara system played at the blast (none by default).' },
      soundPath: SOUND_PATH,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_explosive', blueprintPath: '/Game/Blueprints/BP_Barrel', explosionDamage: 80, explosionRadius: 500 },
  }),
  buildRecord({
    action: 'add_turret',
    ...BEHAVIOUR,
    topics: ['turret', 'enemy turret', 'sentry gun', 'tower that shoots the player', 'cannon that fires at the player', 'enemy shoots at the player'],
    summary: 'Make an actor a turret: every frame, while the player is within range, it turns about its vertical axis to face the player and fires projectileClass at them at projectileSpeed, at most fireRate shots a minute; each projectile is owned by the actor, so it never hits it. Nothing checks line of sight: a wall between them stops the shots.',
    whenToUse: ['A tower, cannon or enemy must shoot at the player who comes close; a projectile from manage_combat create_combat_asset damages what it hits. With behaviour chase too, a pawn runs at the player and shoots.'],
    whenNotToUse: ['The player shoots with a key (behaviour shoot).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      projectileClass: PROJECTILE_CLASS,
      projectileSpeed: PROJECTILE_SPEED,
      fireRate: FIRE_RATE,
      range: { type: 'number', description: 'Distance within which it turns to the player and fires, in units (default 2000).' },
    },
    required: ['blueprintPath', 'projectileClass'],
    exampleInput: { action: 'add_turret', blueprintPath: '/Game/Blueprints/BP_Turret', projectileClass: '/Game/Weapons/BP_Fireball', range: 1500 },
  }),
  buildRecord({
    action: 'add_controls',
    ...BEHAVIOUR,
    topics: ['player controls', 'wasd movement', 'move with wasd', 'make the character move', 'character controls', 'mouse look', 'gamepad controls', 'jump key', 'make the character jump', 'third person controls', 'first person controls', 'make my character playable'],
    summary: 'Give a Character the controls a player steers it with: WASD or the left stick walk it relative to where the controller faces, the mouse or the right stick turn the view, and the jump key jumps (held longer, higher). It makes IA_Move and IA_Look (Axis2D) and IA_Jump next to the Blueprint, maps the keys and registers the context when the character is possessed.',
    whenToUse: ['A Character made with manage_character create_character_blueprint (or any Character without input) must be playable: it has no input until this runs.'],
    whenNotToUse: ['Only one key or action must be added (use manage_networking configure_input for the asset and blueprint edit_graph for its node).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      jumpKey: { type: 'string', description: 'Key that jumps (default SpaceBar).' },
      look: { type: 'boolean', description: 'Also turn the view with the mouse and the right stick (default true); false for a fixed camera.' },
      mappingContextPath: MAPPING_CONTEXT,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_controls', blueprintPath: '/Game/Blueprints/BP_Player' },
  }),
  buildRecord({
    action: 'add_respawn',
    ...BEHAVIOUR,
    topics: ['respawn', 'respawn the player', 'checkpoint', 'respawn at checkpoint', 'fall off the map', 'respawn when falling', 'player falls off'],
    summary: 'Make a pawn come back when it falls off the level or dies: to its start, or to where it last touched an actor tagged checkpointTag (a checkpoint), once it falls fallHeight below that point, and when it dies (back at full health) if it has the health behaviour. Respawn, SetRespawnPoint and OnRespawned are left for other logic.',
    whenToUse: ['A player pawn must not be lost for good when it falls off the level or dies.', 'Checkpoints: tag a trigger actor (manage_interaction create_interactable trigger, or any actor that overlaps pawns) with checkpointTag; the pawn respawns where it stood when it touched it.'],
    whenNotToUse: ['A pawn that should stay dead, such as an enemy: give it the health behaviour with destroyOnDeath instead.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      fallHeight: { type: 'number', description: 'How far below its respawn point the pawn may fall before it respawns, in units (default 2000).' },
      checkpointTag: { type: 'string', description: 'Actor tag that marks a checkpoint (default Checkpoint).' },
    },
    required: ['blueprintPath'],
    outputProps: { ...BEHAVIOUR_OUTPUT, respawnOnDeath: { type: 'boolean', description: 'The pawn has the health behaviour, so dying respawns it too; add health first, then respawn again, to get it. False on a pawn with a game over, which restarts the level when it dies.' } },
    exampleInput: { action: 'add_respawn', blueprintPath: '/Game/Blueprints/BP_Player', fallHeight: 1500 },
  }),
  buildRecord({
    action: 'add_goal',
    ...BEHAVIOUR,
    topics: ['goal', 'goal zone', 'level complete', 'finish line', 'end of the level', 'win when the player reaches the goal', 'go to the next level'],
    summary: 'Make an actor the goal of a level: the first time the player touches it, OnGoalReached fires and soundPath plays there, and with nextLevel that level opens delay seconds later. ' + OVERLAP_NOTE,
    whenToUse: ['A level needs an end: a finish line, an exit door, a flag the player reaches.'],
    whenNotToUse: ['Something must happen on every touch, by any actor (use a trigger actor from manage_interaction create_interactable).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      nextLevel: { type: 'string', description: 'Level opened once the goal is reached, by name or /Game path (a path must exist). Omitted: the game stays in this level, and OnGoalReached is left for other logic.' },
      delay: { type: 'number', description: 'Seconds between reaching the goal and opening nextLevel (default 2).' },
      soundPath: SOUND_PATH,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_goal', blueprintPath: '/Game/Blueprints/BP_Flag', nextLevel: '/Game/Maps/L_Level2' },
  }),
  buildRecord({
    action: 'add_launch_pad',
    ...BEHAVIOUR,
    topics: ['jump pad', 'launch pad', 'bounce pad', 'trampoline', 'launch the player up', 'boost pad'],
    summary: `Make an actor launch a Character that touches it: LaunchCharacter with launchVelocity, replacing its vertical speed so every bounce reaches the same height (overrideXY replaces its horizontal speed too), and soundPath plays at the pad. ${OVERLAP_NOTE}`,
    whenToUse: ['A jump pad, bounce pad, trampoline or boost pad for the player or any Character.'],
    whenNotToUse: ['A Character must jump higher by itself (manage_character set_movement_property JumpZVelocity).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      launchVelocity: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: 'Launch velocity [x, y, z] in units per second, world axes (default [0, 0, 1200], straight up).' },
      overrideXY: { type: 'boolean', description: 'Replace the horizontal speed of the Character instead of adding to it (default false).' },
      soundPath: SOUND_PATH,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_launch_pad', blueprintPath: '/Game/Blueprints/BP_JumpPad', launchVelocity: [0, 0, 1600] },
  }),
  buildRecord({
    action: 'add_teleporter',
    ...BEHAVIOUR,
    topics: ['teleporter', 'teleport pad', 'teleport the player', 'portal', 'warp pad'],
    summary: `Make an actor a teleporter: a pawn that touches it is moved to TeleportTarget, keeping its rotation, and soundPath plays where it arrives. Set TeleportTarget on each placed teleporter to the actor to arrive at (control_actor spawn variables, or set_blueprint_variables, with that actor name); a target that is a teleporter of the same class ignores pawns for cooldown seconds first, so a pair of pads does not send the pawn straight back. ${OVERLAP_NOTE}`,
    whenToUse: ['Portals, warp pads, or a pair of teleporters between two places.'],
    whenNotToUse: ['Moving an actor from the editor or a test (control_actor set_transform).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      cooldown: COOLDOWN,
      soundPath: SOUND_PATH,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_teleporter', blueprintPath: '/Game/Blueprints/BP_Teleporter', cooldown: 1 },
  }),
  buildRecord({
    action: 'add_falling_platform',
    ...BEHAVIOUR,
    topics: ['falling platform', 'crumbling platform', 'platform falls when stepped on', 'collapsing floor', 'platform that drops'],
    summary: 'Make an actor a falling platform: the first pawn that lands on top of it starts it shaking, fallDelay seconds later it drops with gravity, and respawnTime seconds after the drop began it is back in place and ready again. A bump from the side or below does not set it off. The actor must block pawns, and its root must be movable (a Blueprint made with manage_blueprint create is).',
    whenToUse: ['A ledge or bridge must give way under the player a moment after they land on it.'],
    whenNotToUse: ['A platform must keep moving on its own (add an InterpToMovement component with its control points).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      fallDelay: { type: 'number', description: 'Seconds it shakes before it drops (default 0.5).' },
      respawnTime: { type: 'number', description: 'Seconds after it starts to drop until it is back in place (default 3); 0 never: it is destroyed 5 seconds into its fall.' },
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_falling_platform', blueprintPath: '/Game/Blueprints/BP_CrumblingLedge', fallDelay: 0.8, respawnTime: 4 },
  }),
  buildRecord({
    action: 'add_countdown',
    ...BEHAVIOUR,
    topics: ['countdown', 'countdown timer', 'time limit', 'level timer', 'timer runs out', 'race against the clock', 'count down from ten to zero'],
    summary: 'Give an actor a time limit: at BeginPlay TimeLeft starts at seconds and drops by one every second; at zero OnTimeUp fires and, with killAtZero, the actor takes damage enough to die, so a pawn with the health behaviour dies and its game over or respawn follows. Show the time with behaviour counter_hud variableName TimeLeft.',
    whenToUse: ['A level or a run must be finished within a time limit.'],
    whenNotToUse: ['Something must happen once after a delay (edit_graph with a Delay or a timer node).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      seconds: { type: 'number', description: 'The time limit in whole seconds (default 60).' },
      killAtZero: { type: 'boolean', description: 'Kill the actor when the time is up (default true; it needs the health behaviour to die). False only fires OnTimeUp.' },
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_countdown', blueprintPath: '/Game/Blueprints/BP_Player', seconds: 90 },
  }),
  buildRecord({
    action: 'add_spawner',
    ...BEHAVIOUR,
    topics: ['spawner', 'enemy spawner', 'spawn enemies every few seconds', 'spawn actors over time', 'wave of enemies', 'keep spawning enemies', 'add a spawn volume for enemies or an enemy spawn area'],
    summary: 'Make an actor a spawner: every interval seconds, while fewer than maxAlive of the actors it spawned are alive, it spawns spawnClass at a random point up to radius across from itself, counts each until it is destroyed, and fires OnSpawned with it. A pawn class set to be possessed by AI when spawned (the chase behaviour sets that) moves on its own.',
    whenToUse: ['Enemies, pickups or obstacles must keep appearing while the game runs.'],
    whenNotToUse: ['Actors must be placed once, before play (use control_actor spawn).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      spawnClass: { type: 'string', description: 'The actor it spawns: a Blueprint path (/Game/Enemies/BP_Slime) or class path; not the spawner itself.' },
      interval: { type: 'number', description: 'Seconds between spawns (default 3).' },
      maxAlive: { type: 'number', description: 'Most of its spawned actors alive at once (default 5); a destroyed one frees its place.' },
      radius: { type: 'number', description: 'How far across from the spawner an actor may appear, in units (default 0: on the spawner).' },
    },
    required: ['blueprintPath', 'spawnClass'],
    exampleInput: { action: 'add_spawner', blueprintPath: '/Game/Blueprints/BP_SlimeSpawner', spawnClass: '/Game/Enemies/BP_Slime', interval: 5, maxAlive: 4, radius: 300 },
  }),
  buildRecord({
    action: 'add_dash',
    ...BEHAVIOUR,
    topics: ['dash', 'dash key', 'quick dash', 'dodge', 'air dash', 'burst of speed'],
    summary: 'Give a Character a dash: each press of the key launches it dashSpeed along where it faces, with a small lift so the dash carries before the ground slows it, at most once every cooldown seconds. The key gets an Input Action and a mapping, and the context is registered when the character is possessed.',
    whenToUse: ['A player Character needs a quick burst of movement on a key: a dash, a dodge, an air dash.'],
    whenNotToUse: ['It must run faster while a key is held (use behaviour sprint).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      dashSpeed: { type: 'number', description: 'Launch speed along the facing, units per second (default 1500).' },
      cooldown: COOLDOWN,
      key: KEY,
      inputActionPath: INPUT_ACTION,
      mappingContextPath: MAPPING_CONTEXT,
    },
    required: ['blueprintPath'],
    exampleInput: { action: 'add_dash', blueprintPath: '/Game/Blueprints/BP_Player', dashSpeed: 1800, cooldown: 0.8, key: 'Q' },
  }),
  buildRecord({
    action: 'add_sound_trigger',
    ...BEHAVIOUR,
    topics: ['sound zone', 'sound trigger', 'play a sound when the player enters an area or a room', 'a trigger that plays a sound', 'voice line or stinger when the player walks in', 'a creepy or scary sound in a room'],
    summary: 'Make an actor play a sound when a player walks into it: each time a pawn the player controls starts to overlap it, soundPath plays on that player\'s machine, as a 2D sound heard the same wherever the camera is (default) or at the actor with spatial, and only the first time with once. Each placed copy can set its own EnterSound, EnterSoundOnce and EnterSoundSpatial. ' + OVERLAP_NOTE,
    whenToUse: ['A sound must play when the player enters a place: a stinger in a room, a voice line at a sign, a chime at a door.'],
    whenNotToUse: ['A sound must loop in a place whoever is there (manage_audio create_audio_actor ambient_sound).', 'Music must play for the whole level (manage_audio play_sound).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      soundPath: SOUND_PATH,
      once: ONCE,
      spatial: { type: 'boolean', description: 'Play at the actor, fading with distance (default false: a 2D sound).' },
    },
    required: ['blueprintPath', 'soundPath'],
    exampleInput: { action: 'add_sound_trigger', blueprintPath: '/Game/Blueprints/BP_RoomTrigger', soundPath: '/Game/Audio/S_Stinger', once: true },
  }),
  buildRecord({
    action: 'add_sequence_trigger',
    ...BEHAVIOUR,
    topics: ['cutscene trigger', 'level sequence trigger', 'cutscene when the player walks into an area or a room', 'boss intro cutscene when the player enters the arena', 'story cutscene at a trigger'],
    summary: 'Make an actor play a cutscene when a player walks into it: when a pawn the player controls starts to overlap it, a Level Sequence player is made for sequencePath and played in the level on that player\'s machine, and the sequence\'s camera cuts take the view; only the first time unless once is false. With cinematic (default true) that player cannot move or turn and the HUD stops drawing (widgets on the screen stay) until the sequence finishes, then control comes back; the pawn stays visible, since an in-level cutscene shows the place the player stands in. Nothing starts while it still plays. Each placed copy can set its own EnterSequence, EnterSequenceOnce and EnterSequenceCinematic. A sequencePath that is not a Level Sequence is INVALID_SEQUENCE, before anything is written. ' + OVERLAP_NOTE,
    whenToUse: ['A cutscene must play in the level when the player reaches a place: a boss intro at an arena door, a story beat at a landmark.'],
    whenNotToUse: ['A sequence must be previewed in the editor viewport (manage_sequence play).', 'A sound must play there (behaviour sound_trigger).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      sequencePath: { type: 'string', description: 'The Level Sequence to play (manage_sequence create makes one); its camera cut track decides what the player sees.' },
      once: ONCE,
      cinematic: { type: 'boolean', description: 'Hold the player still while it plays (default true): no moving or turning and the HUD not drawn (widgets on the screen stay), the pawn still visible, all back when it finishes. False plays it while the player keeps control.' },
    },
    required: ['blueprintPath', 'sequencePath'],
    exampleInput: { action: 'add_sequence_trigger', blueprintPath: '/Game/Blueprints/BP_ArenaTrigger', sequencePath: '/Game/Cinematics/SEQ_BossIntro' },
  }),
  buildRecord({
    action: 'add_health_hud',
    ...BEHAVIOUR,
    topics: ['health bar', 'show health on screen', 'health hud', 'player health bar', 'hp bar', 'display the player health'],
    summary: 'Show the health of a pawn on screen: while a local player controls it, a widget is on the screen with a bar filled to Health / MaxHealth, refilled whenever OnHealthChanged fires, and taken off when the pawn loses that player or is destroyed. Needs the health behaviour. With no widgetPath it makes UI/WBP_HealthBar next to the Blueprint.',
    whenToUse: ['The player must see their own health: a health bar on the HUD.'],
    whenNotToUse: ['A bar floating over an actor in the world, such as over an enemy.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      widgetPath: WIDGET_PATH,
      barName: { type: 'string', description: 'The ProgressBar in the widget that shows the health (default HealthBar_Bar, the bar of the health bar piece). A bar named here must already be in the widget.' },
    },
    required: ['blueprintPath'],
    outputProps: HUD_OUTPUT,
    exampleInput: { action: 'add_health_hud', blueprintPath: '/Game/Blueprints/BP_Player' },
  }),
  buildRecord({
    action: 'add_counter_hud',
    ...BEHAVIOUR,
    topics: ['coin counter', 'score counter', 'show score on screen', 'show coins on screen', 'score hud', 'coin hud', 'display the score', 'show the score', 'count coins', 'how many coins', 'add a score for each enemy killed or coin collected', 'show the wave number on screen', 'show a count on screen', 'add a lives counter or a lap counter'],
    summary: 'Show a number of a pawn on screen (Coins, Score): while a local player controls it, a text at the top right reads label: value, the variable rounded to a whole number and refreshed every 0.1 seconds, taken off when the pawn loses that player or is destroyed. With no widgetPath it makes UI/WBP_<variable>Counter next to the Blueprint; each further counter sits a row lower.',
    whenToUse: ['The player must see a count: coins collected, score, keys, kills.'],
    whenNotToUse: ['Health as a bar (behaviour health_hud).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      variableName: { type: 'string', description: 'The Int or Float variable of the Blueprint to show, such as Coins (the variable a counting pickup raises).' },
      label: { type: 'string', description: 'Text before the number (default the variable name; empty for the number alone).' },
      widgetPath: WIDGET_PATH,
      textName: TEXT_NAME,
    },
    required: ['blueprintPath', 'variableName'],
    outputProps: HUD_OUTPUT,
    exampleInput: { action: 'add_counter_hud', blueprintPath: '/Game/Blueprints/BP_Player', variableName: 'Coins' },
  }),
  buildRecord({
    action: 'add_hint',
    ...BEHAVIOUR,
    topics: ['hint', 'tutorial hint', 'show a message on screen', 'show text on screen', 'put text on the screen', 'sign that shows text', 'message when the player walks up', 'add an npc with dialogue that talks'],
    summary: `Show a message on the player's screen while the player is in the actor's area: when a locally controlled pawn starts to overlap the actor, a widget shows message at the bottom of that player's view, and it goes when the pawn leaves, or hideAfter seconds later. Each placed copy can say its own text (HintMessage is instance editable). ${OVERLAP_NOTE}`,
    whenToUse: ['A sign, a tutorial area or a talking spot must tell the player something (Press Space to jump).'],
    whenNotToUse: ['A value such as coins or a timer must stay on screen (behaviour counter_hud).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      message: MESSAGE,
      hideAfter: { type: 'number', description: 'Seconds the hint stays once shown (default 0: while the pawn stays in the area).' },
      widgetPath: WIDGET_PATH,
      textName: TEXT_NAME,
    },
    required: ['blueprintPath', 'message'],
    outputProps: HUD_OUTPUT,
    exampleInput: { action: 'add_hint', blueprintPath: '/Game/Blueprints/BP_Sign', message: 'Press Space to jump' },
  }),
  buildRecord({
    action: 'add_game_over',
    ...BEHAVIOUR,
    topics: ['game over', 'game over screen', 'show game over when the player dies', 'restart the level when the player dies', 'player death screen', 'you died'],
    summary: 'Give the player a game over: when the pawn dies (health behaviour) while a local player controls it, that player input stops, a widget shows message over a dark shade, and the current level opens again restartDelay seconds later. The pawn stays when it dies, so the restart can run. With no widgetPath it makes UI/WBP_GameOver next to the Blueprint.',
    whenToUse: ['The player death must end the run: a game over screen, then the level starts again.'],
    whenNotToUse: ['The player must come back where it died or at a checkpoint (behaviour respawn; a pawn that respawns when it dies is refused here).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      message: MESSAGE,
      restartDelay: { type: 'number', description: 'Seconds before the level opens again (default 3); 0 never restarts it.' },
      widgetPath: WIDGET_PATH,
      textName: TEXT_NAME,
    },
    required: ['blueprintPath'],
    outputProps: HUD_OUTPUT,
    exampleInput: { action: 'add_game_over', blueprintPath: '/Game/Blueprints/BP_Player', message: 'YOU DIED', restartDelay: 4 },
  }),
];

/**
 * Weapon handling records (2 actions): compile_weapon_handling writes a gun onto a Character Blueprint (fire modes at
 * an exact rate, a magazine and reloads, a recoil pattern that settles, spread, zeroed ballistic shots) and proves it
 * with audit_weapon_handling, which holds the compiled WeaponStep to its model frame by frame and the engine's flight
 * of the round to the model's.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const T = 'manage_combat';
const F = 'weapon_handling';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const BARS = {
  maxKick: { type: 'number', minimum: 0.1, maximum: 30, description: 'Largest kick a shot may give, degrees (default 3).' },
  maxClimb: { type: 'number', minimum: 1, maximum: 180, description: 'Most a magazine held down may climb, degrees (default 30).' },
  recoverSeconds: { type: 'number', minimum: 0.1, maximum: 30, description: 'Longest the view may take to settle after a magazine (default 4).' },
  targetRadius: { type: 'number', minimum: 1, maximum: 1000, description: 'Furthest off the first round may land at the zero range, cm (default 30).' },
} as const;
const RULES = 'rate (a minute of fire is the rpm within a round, semi capped at 1800), burst (a press fires the burst a cooldown apart), recoil (no kick over maxKick, a magazine climbs at most maxClimb), recovery (the view settles within recoverSeconds), spread (base within the widest; the first round within targetRadius at the zero range), falloff, kill (a magazine kills a target of targetHealth at every tenth of the range), zero (the held pitch puts the round on the line of sight at the zero range within 0.5 cm), reach (the round covers the range within its life), wiring, conformance (a dry probe of the class has its compiled WeaponStep held to the model after every frame: two magazines through a reload, a tap at every frame of the cooldown, reloads mid-magazine and during one, 16 seeded random plays), engine (a projectile\'s own Projectile Movement ticked at 60 Hz stays within 1 cm of the model\'s flight, or the compiled trace shot level at a wall at the zero range strikes within 1 cm of the model\'s height) and restored';

export const WEAPON_HANDLING_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.compile_weapon_handling`, action: 'compile_weapon_handling', family: F,
    topics: ['gun handling', 'weapon feel', 'recoil pattern', 'fire rate', 'rpm', 'burst fire', 'semi auto', 'full auto', 'magazine and reload', 'ammo per magazine', 'bullet drop', 'ballistics', 'zeroing', 'spread bloom', 'damage falloff', 'time to kill', 'shooter'],
    summary: 'Write a gun onto a Character Blueprint and prove it. A WeaponStep function runs 60 times a second on a looping timer: the fire key (held, or tapped between steps) and the reload key (Enhanced Input) drive auto, semi or burst fire at an exact rate (the cooldown keeps its fraction, so 700 rpm fires 700 a minute), a magazine that reloads by key or when empty, a recoil pattern (each shot\'s kick in pitch and yaw, in order, repeating) turned onto the controller\'s view and settled back at recover degrees a second after recoverDelay, and spread that blooms per shot and closes. Each shot leaves the muzzle (its Muzzle socket, else the eyes) along the aim tilted up by the zeroing pitch, which compile solves so the round crosses the line of sight sightHeight above the bore at zeroRange, inside the current spread cone; OnWeaponFired is broadcast. With projectileClass the round is spawned and flies on its own Projectile Movement (its speed, gravity scale, top speed and life are read for the model); without, the flight is traced in 32 pieces over the range, and the first blocking hit takes damage falling off from falloffNear to falloffFar (OnWeaponHit). Every value is a Blueprint default a designer can edit. The proof is audit_weapon_handling. With keepPlayTest each pawn of the class in the open level (and the player, when the level\'s game mode gives one) is also kept as a Play test of the level: in the running game its magazine holds 0..magazine rounds, a reload is at most its frames, its spread stays within base..max and its cooldown never runs below 0. Refused: NOT_A_CHARACTER_BLUEPRINT, INVALID_ARGUMENT, COMPONENT_NOT_FOUND, NOT_FOUND.',
    whenToUse: ['A character should shoot with feel and correct ballistics: fire rate, fire mode, magazine, recoil that a player can learn and control, spread, bullet drop with the sights zeroed, damage falloff.'],
    whenNotToUse: ['Checking one: audit_weapon_handling.', 'Melee: compile_combat_feel.', 'Only a projectile actor: create_projectile_blueprint.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      mode: { type: 'string', enum: ['auto', 'semi', 'burst'], description: 'Fire mode (default auto).' },
      rpm: { type: 'number', minimum: 30, maximum: 2000, description: 'Rounds a minute (default 600).' },
      burst: { type: 'integer', minimum: 2, maximum: 10, description: 'Rounds a burst (default 3).' },
      magazine: { type: 'integer', minimum: 1, maximum: 500, description: 'Rounds a magazine (default 30).' },
      reloadSeconds: { type: 'number', minimum: 0.1, maximum: 10, description: 'Reload time (default 2).' },
      pattern: { type: 'array', minItems: 1, maxItems: 64, items: { type: 'object', additionalProperties: false, properties: { pitch: { type: 'number', minimum: -20, maximum: 20 }, yaw: { type: 'number', minimum: -20, maximum: 20 } } }, description: 'Each shot\'s kick in degrees, in order (default 30 kicks rising from 0.5 to 0.8 up with a slight sway).' },
      recoverDelay: { type: 'number', minimum: 0, maximum: 2, description: 'Seconds after a shot before the view settles (default 0.1).' },
      recover: { type: 'number', minimum: 0, maximum: 200, description: 'Degrees a second the view settles back (default 10).' },
      spreadBase: { type: 'number', minimum: 0, maximum: 20, description: 'Cone half-angle at rest, degrees (default 0.25).' },
      spreadPerShot: { type: 'number', minimum: 0, maximum: 10, description: 'Bloom a shot adds (default 0.25).' },
      spreadMax: { type: 'number', minimum: 0, maximum: 30, description: 'Widest cone (default 3).' },
      spreadDecay: { type: 'number', minimum: 0, maximum: 100, description: 'Degrees a second the cone closes (default 4).' },
      damage: { type: 'number', minimum: 0, maximum: 100000, description: 'The trace\'s damage up to falloffNear (default 25).' },
      falloffNear: { type: 'number', minimum: 0, maximum: 100000, description: 'Full damage up to here, cm (default 2000).' },
      falloffFar: { type: 'number', minimum: 0, maximum: 100000, description: 'Damage is lowest from here, cm (default 6000).' },
      falloffMin: { type: 'number', minimum: 0, maximum: 1, description: 'Share of damage left at falloffFar (default 0.5).' },
      speed: { type: 'number', minimum: 1000, maximum: 500000, description: 'The trace\'s muzzle speed, cm/s (default 40000; a projectile\'s own speed otherwise).' },
      gravityScale: { type: 'number', minimum: 0, maximum: 5, description: 'The trace\'s share of world gravity (default 1). Not with projectileClass, whose own Projectile Gravity Scale is used (sending both is refused INVALID_ARGUMENT).' },
      life: { type: 'number', minimum: 0.1, maximum: 30, description: 'The trace round\'s life, seconds (default 3).' },
      sightHeight: { type: 'number', minimum: -100, maximum: 100, description: 'The line of sight above the bore, cm (default 0).' },
      zeroRange: { type: 'number', minimum: 100, maximum: 100000, description: 'Where the round crosses the line of sight, cm (default 5000).' },
      range: { type: 'number', minimum: 100, maximum: 100000, description: 'Effective range, cm (default 10000).' },
      targetHealth: { type: 'number', minimum: 1, maximum: 1000000, description: 'Health of the target time to kill is judged against (default 100).' },
      projectileClass: { type: 'string', description: 'A projectile class, or its Blueprint asset path, with Projectile Movement to fire (default none: the ballistic trace).' },
      muzzle: { type: 'string', description: 'A scene component the shot leaves from, at its Muzzle socket (default the eyes).' },
      fireKey: { type: 'string', description: 'Fire key (default LeftMouseButton).' },
      reloadKey: { type: 'string', description: 'Reload key (default R).' },
      ...BARS,
      ...PLAY_TEST_IN,
    },
    required: ['blueprintPath'],
    effect: 'write', behavior: { idempotency: 'idempotent', longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive.' },
      proof: { ...BOUNDARY, description: 'audit_weapon_handling on the class.' },
      zero: { type: 'number', description: 'The zeroing pitch written, degrees.' },
      zeroed: { type: 'boolean', description: 'A pitch up to 45 degrees reaches the zero range.' },
      flight: { type: 'string', description: 'trace, or the projectile class.' },
      muzzle: { type: 'string', description: 'The muzzle component; empty for the eyes.' },
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status}.' },
      functions: { type: 'array', items: { type: 'string' }, description: 'Functions it added.' },
      ...PLAY_TEST_OUT,
    },
    exampleInput: { action: 'compile_weapon_handling', blueprintPath: '/Game/Characters/BP_Hero', rpm: 750, magazine: 30, zeroRange: 10000 } }),
  buildRecord({ parentTool: T, id: `${T}.audit_weapon_handling`, action: 'audit_weapon_handling', family: F,
    topics: ['check weapon', 'gun fires too fast', 'recoil too strong', 'bullets miss the crosshair', 'weapon zero', 'time to kill check'],
    summary: `Prove weapon handling as the class holds it now (edited defaults included); the level is left as it was. Rules: ${RULES}. The reply gives a table at each tenth of the range (damage, shots and seconds to kill, drop from the line of sight). Refused: NOT_A_WEAPON, NOT_FOUND.`,
    whenToUse: ['A gun should be checked: is the fire rate what it says, can its recoil be controlled and does it settle, do rounds land on the crosshair at the zero range, can a magazine kill.'],
    whenNotToUse: ['Making one: compile_weapon_handling.'],
    inputProps: { blueprintPath: P.blueprintPath, ...BARS }, required: ['blueprintPath'],
    effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'pass, fail, or inconclusive when the probe could not run.' },
      failed: { type: 'integer', description: 'Checks broken.' },
      mode: { type: 'string', description: 'auto, semi or burst.' },
      rpm: { type: 'number', description: 'Rounds a minute it is set to.' },
      roundsPerMinute: { type: 'number', description: 'Rounds a minute of fire gives (not for burst).' },
      magazine: { type: 'integer', description: 'Rounds a magazine.' },
      flight: { type: 'string', description: 'trace, or the projectile class.' },
      climb: { type: 'number', description: 'Degrees a magazine held down climbs.' },
      settleSeconds: { type: 'number', description: 'Seconds the view takes to settle after it (-1: never).' },
      zero: { type: 'number', description: 'The zeroing pitch the flight needs, degrees.' },
      engineCm: { type: 'number', description: 'Largest gap between the engine\'s flight and the model\'s, cm.' },
      table: { type: 'array', items: { ...BOUNDARY }, description: '{distance, damage, shots, seconds, drop} at each tenth of the range.' },
      runs: { type: 'integer', description: 'Plays driven through the compiled WeaponStep.' },
      frames: { type: 'integer', description: 'WeaponStep calls held to the model.' },
      rules: { ...BOUNDARY, description: 'rate, burst, recoil, recovery, spread, falloff, kill, zero, reach, wiring, conformance, engine and restored, each {checked, failed}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
    },
    exampleInput: { action: 'audit_weapon_handling', blueprintPath: '/Game/Characters/BP_Hero' } }),
];

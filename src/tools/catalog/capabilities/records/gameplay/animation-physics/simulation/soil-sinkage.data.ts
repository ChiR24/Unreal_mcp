/**
 * animation_physics soil records
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Soil/): compile_soil_sinkage, audit_soil_sinkage.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../../model.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../../shared/play-test-props.js';
import { buildRecord } from '../../helpers.js';

const T = 'animation_physics';
const F = 'soil_sinkage';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const RANGE = (description: string, minimum: number, maximum: number): JsonObject => ({
  type: ['number', 'array'], items: { type: 'number', minimum, maximum }, minItems: 2, maxItems: 2, minimum, maximum,
  description: `${description} A number, or [low, high]: the sinkage is proven for every soil in the range.`,
});
const SOILS = ['dry_sand', 'sandy_loam', 'sandy_loam_michigan', 'clayey_soil', 'heavy_clay', 'lean_clay', 'snow_us', 'snow_sweden'];

const SOIL_IN: Record<string, JsonObject> = {
  ground: { type: 'string', description: 'The actor whose top is the soil\'s surface; its footprint is the heightfield\'s. compile_soil_sinkage needs a mesh at its root: each body passes through that mesh\'s collision only.' },
  bodies: {
    type: 'array', minItems: 1, maxItems: 8,
    items: {
      type: 'object', additionalProperties: false, required: ['actorName'],
      properties: {
        actorName: { type: 'string', description: 'An actor in the level with a mesh at its root, standing on or above the ground.' },
        shape: { type: 'string', enum: ['plate', 'wheel'], description: 'plate (default): a flat footprint, its bounds in plan; wheel: a rigid cylinder lying with its axle along its narrower side in plan, radius from its half height.' },
        massKg: { type: 'number', minimum: 0.001, description: 'Default: the actor\'s own physics mass.' },
      },
    },
    description: 'The bodies that sink, 1 to 8, each actor once (one listed twice, by label or by object name, is INVALID_ARGUMENT: it would be pushed twice).',
  },
  soil: { type: 'string', enum: SOILS, description: 'A soil of Wong\'s Bekker table, by name (default snow_us).' },
  soilSpread: { type: 'number', minimum: 0, maximum: 0.9, description: 'Widen kc, kphi and n each by this fraction around the named soil\'s (default 0): the soil box proven over.' },
  kc: RANGE('Cohesive modulus kc, kN/m^(n+1).', 0, 100000),
  kphi: RANGE('Frictional modulus kphi, kN/m^(n+2).', 0, 1000000),
  n: RANGE('Sinkage exponent n.', 0.05, 3),
  cellCm: { type: 'number', minimum: 2, maximum: 500, description: 'The heightfield\'s cell side (default 25); at most 6400 cells over the ground, counted before anything is made (INVALID_ARGUMENT past that, however large the ground).' },
  depthCm: { type: 'number', minimum: 1, maximum: 2000, description: 'How deep the soil is over the bedrock (default 100).' },
  samples: { type: 'integer', minimum: 1, maximum: 512, description: 'Soils drawn from the box (besides its corners) whose sinkage must fall inside the proven interval (default 64).' },
};

const SOIL_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['proven', 'unbounded', 'fault'] },
  settlesInGame: { type: 'boolean', description: 'Every body settles in game: its settle rate times a 1/30 s frame is at most 0.5, so a per-frame soil force with damping brings it to rest without ringing, and run as the game runs it (the soil\'s force less the damping, once per 1/30 s frame, from rest at its start) every soil of the box\'s centre and corners holds it within 0.05 cm of its rest within 39.3 s, so a Play test of at most 60 s sees it at rest.' },
  soil: OBJ('The soil box: name, kc, kphi, n as [low, high].'),
  heightfield: OBJ('nx, ny, cellCm, topCm, depthCm.'),
  bodies: ROWS('Per body: name, shape, massKg, footprintCm or radiusCm and widthCm, pressureKPa (the mean ground pressure: the weight over a plate\'s footprint, or over a wheel\'s width times its contact chord at nominalCm), sinkageCm (the proven [low, high] over the soil box), seenCm (the range the sampled soils gave), deepestCm (the most it can sink on the way down: the soil\'s work up to there cannot pass the weight\'s, as damping only takes energy; the rut keeps the deepest), nominalCm (the sinkage in the soil at the box\'s centre), bounded and why, settleRateRadS, settleSeconds (the slowest of the box\'s centre and corners to come within 0.05 cm of its rest for good, in game seconds; left out when one does not within 39.3 s), settlesInGame, samplesOutside, and for a wheel bekkerRollingCm (Bekker\'s closed form for a towed wheel, for comparison; left out where n at the box\'s centre is 3 or more, as its 3 - n divides); from a compile, before: the body\'s mobility, collisionProfile, simulatePhysics and massKg (when it was overridden) as they were, which undo puts back.'),
};

const SUMMARY_MODEL = 'Each body\'s static sinkage z is proven over the whole soil box, not sampled: the Bekker pressure-sinkage law p = (kc/b + kphi) z^n with b the least side of a plate\'s footprint or a wheel\'s width; a plate carries p A, and a rigid wheel resting at sinkage z carries the integral 2 b R k of (R (cos t - cos t0))^n cos t over its contact arc, bracketed by left and right sums over 16 slices. Bisection in outward-rounded interval arithmetic narrows the z where the load meets the body\'s weight for every soil of the box, and the box\'s corners and seeded sampled soils, solved by plain root finding, must fall inside it or the proof is at fault. A body that could sink past a wheel\'s axle or through the soil\'s depth is unbounded.';

export const SOIL_SINKAGE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_soil_sinkage`, action: 'compile_soil_sinkage', family: F,
    topics: ['deformable terrain', 'soil sinkage', 'snow sinking', 'mud', 'tire ruts', 'wheel tracks', 'bekker', 'terramechanics', 'footprints in snow', 'runtime heightfield'],
    summary: `Make bodies sink into soft soil in the running game, as deep as terramechanics says. ${SUMMARY_MODEL} Refuses (nothing written) PROOF_FAULT, SOIL_UNBOUNDED, SOIL_TOO_STIFF when a body's settle rate is too high for a per-frame force, and SOIL_TOO_SLOW when some soil of the box brings a body to rest too slowly for a Play test to see (bodies[].settleSeconds left out). Writes a director Actor Blueprint of plain engine nodes (blueprintPath; the soil is written as the class's graph and defaults, so each director gets a Blueprint of its own, and a Blueprint whose class already serves another actor, placed in this level or saved in another, is refused BLUEPRINT_IN_USE) that draws one soil from the box when Play starts (each Play a soil the proof covers), hides the ground in game, and each frame applies its soil law as an upward force less damping of 0.7 of critical (at the box's centre) under each body, and lowers the cells under it to its sinkage (a rut, plastic: it only deepens). Lays a heightfield of instanced cells over the ground (actorName_Cells, a soil-coloured material made through the material tools and saved in soilFolder, kept once made: a save that fails is SAVE_FAILED) on a bedrock slab hidden in game under depthCm (actorName_Bedrock), sets each body simulating at its mass (Movable, the PhysicsActor collision profile), and places for each a joint to the ground's root mesh, free on every axis with collision between its ends off (actorName_Pass0, _Pass1...), so the body passes through the ground alone and everything else in the level still stops it. Everything is checked before the first write; the Blueprint and the material are saved first, then the level's edits (what the last build with this prefix placed, found only by the soil tag and its exact labels in levels this caller may see, taken away; the cells, bedrock, passes and director placed; the bodies changed, each body's settings before reported) are one undo step (undo), taken back when any of them fails, the reply saying what was written. With keepPlayTest, a Play test checks that each body comes to rest inside its proven sinkage and the rut under it lies between that and its proven deepest, held (unless playTestHoldSeconds says) half as long again as the slowest settleSeconds and a second, at least 6 s. Refused: ACTOR_NOT_FOUND, INVALID_ARGUMENT (also a ground with no mesh at its root, or one actor listed twice in bodies), PIE_ACTIVE, EDITOR_NOT_READY, PATH_NOT_PERMITTED (blueprintPath or soilFolder outside the caller's paths), BLUEPRINT_IN_USE, NOT_AN_ACTOR_BLUEPRINT and CREATE_FAILED (blueprintPath). SPAWN_FAILED, SOIL_LOOK_FAILED and SAVE_FAILED (the director Blueprint not saved, or the soil's material, cells, bedrock or passes) come after the director Blueprint was written, the level and the bodies left as they were.`,
    whenToUse: ['Vehicles, crates or characters\' weights should sink into snow, sand, mud or clay and leave ruts, at the depth the soil really gives.', 'A soft ground whose sinkage must be known before Play.'],
    whenNotToUse: ['Only the numbers, nothing written (audit_soil_sinkage).', 'Snow or wetness cover on surfaces (compile_weather_surfaces).', 'Sculpting a landscape in the editor (manage_landscape).'],
    inputProps: {
      ...SOIL_IN,
      blueprintPath: { type: 'string', description: 'The soil director Actor Blueprint, made when absent. Default: one Blueprint per director, /Game/Soil/<level>/BP_<actorName>_Director, so soils in two levels (or two in one) never share a class.' },
      actorName: { type: 'string', description: 'The prefix of every placed actor\'s label (default Soil); the director is <prefix>_Director. A rebuild removes what the last build with this prefix placed (its cells, bedrock and passes).' },
      soilFolder: { type: 'string', description: 'Content folder for the soil material (default /Game/Soil/<level name>).' },
      ...PLAY_TEST_IN,
    },
    required: ['ground', 'bodies'],
    outputProps: {
      ...SOIL_OUT,
      blueprintPath: { type: 'string' },
      director: { type: 'string', description: 'The placed director\'s label.' },
      cellsActor: { type: 'string', description: 'The heightfield\'s label.' },
      bedrock: { type: 'string', description: 'The bedrock slab\'s label.' },
      material: { type: 'string' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope} for the level\'s edits (the soil\'s actors, the director, and the bodies\' mobility, collision profile, physics and mass), one step; the saved assets stay.' },
      ...PLAY_TEST_OUT,
    },
    outputRequired: ['verdict'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_soil_sinkage', ground: 'SnowField', bodies: [{ actorName: 'Crate', massKg: 400 }, { actorName: 'Wheel_FL', shape: 'wheel', massKg: 250 }], soil: 'snow_us', soilSpread: 0.1, keepPlayTest: true },
    exampleOutput: { success: true, message: 'Soil compiled: 2 bodies on snow_us over 40 x 40 cells, driven by Soil_Director. Press Play to let them sink.', verdict: 'proven' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_soil_sinkage`, action: 'audit_soil_sinkage', family: F,
    topics: ['how deep will it sink', 'ground pressure', 'will the vehicle get stuck', 'soil bearing', 'sinkage check'],
    summary: `Work out, changing nothing, how deep bodies sink into a soft soil. ${SUMMARY_MODEL} Refused: ACTOR_NOT_FOUND, INVALID_ARGUMENT (also one actor listed twice in bodies), PIE_ACTIVE, EDITOR_NOT_READY.`,
    whenToUse: ['Checking how far a body sinks in snow, sand or clay, or whether it sinks without bound, before building the soil.'],
    whenNotToUse: ['Building the soil in the level (compile_soil_sinkage).'],
    inputProps: SOIL_IN,
    required: ['ground', 'bodies'],
    outputProps: SOIL_OUT, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'low', editorStates: ['edit'],
    exampleInput: { action: 'audit_soil_sinkage', ground: 'SnowField', bodies: [{ actorName: 'Crate', massKg: 400 }], soil: 'snow_us' },
    exampleOutput: { success: true, message: 'Sinkage proven for 1 bodies on snow_us (nothing written).', verdict: 'proven' },
  }),
];

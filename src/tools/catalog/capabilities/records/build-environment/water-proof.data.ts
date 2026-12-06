/**
 * Water verification and generation records (3 actions), answered by the EngineWireWorld domain pack
 * (plugins/EngineWire/Source/EngineWireWorld/Private/Water/): verify_water, generate_rivers, fit_buoyancy.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { P } from './properties.js';
import { bool, int, num, str } from '../shared/schema-props.js';

const F = 'water';
const WATER = ['Water'] as const;
const LANDSCAPE = { landscapeName: P.landscapeName, landscapePath: P.landscapePath, landscapeActorPath: P.landscapeActorPath };
const OBJ = (description: string) => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const ROWS = (description: string) => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });

export const WATER_PROOF_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.verify_water', action: 'verify_water', family: F,
    topics: ['check water', 'water problems', 'river flows uphill', 'water not rendering', 'boat sinks', 'will it float', 'buoyancy check', 'water zone', 'lake leaks'],
    summary: 'Find what the level\'s water does wrong, body by body, each finding with where it is, changing nothing. Water bodies (river, lake, ocean, custom): a missing or too short spline, an open shoreline, a shoreline or course that crosses itself (the surface folds); a river that flows uphill (its surface rises along the flow by more than uphillToleranceCm over a step: stretch, rise and where), ground above its surface (the water is hidden) or no bed within twice its depth plus 3 m (the surface hangs in the air); a lake whose shore stands more than 2 m above the ground beside it (the water stands as a wall); a body no water zone holds, or a level with none (UE 5.1 on renders water only inside one); no water material. Actors floated by a buoyancy component, judged by the plugin\'s own force model (each pontoon\'s submerged cap times BuoyancyCoefficient, clamped to MaxBuoyantForce, split by the shares that balance pitch and roll, against the weight under the world\'s gravity): a root that does not simulate physics, no pontoons, no mass, sinking (the most its pontoons can lift against its weight, and the coefficient that floats it half under), tipping (the pontoons do not surround the centre of mass, estimated as the collision bounds\' centre plus COMNudge), no water under it; for one that floats, how far under it rests and how far it moves to settle. Read only. Refused with ACTOR_NOT_FOUND for a name in actors that is no actor, WATER_PLUGIN_NOT_ENABLED when the Water plugin is off.',
    whenToUse: ['After placing or editing water bodies, or a boat, buoy or raft, before playing: find what will look or behave wrong.', 'A river looks wrong, water does not render, or something sinks that should float.'],
    whenNotToUse: ['Water should be created (create_water_body_river and the others), or rivers placed where the ground drains (generate_rivers).', 'A floater\'s pontoons should be set up (fit_buoyancy).'],
    inputProps: {
      actors: { type: 'array', items: { type: 'string' }, description: 'Water bodies and floaters to judge (labels or names); default every one in the level.' },
      sampleCm: { type: 'number', minimum: 25, maximum: 5000, description: 'Spacing in cm at which splines are sampled (default 200).' },
      uphillToleranceCm: { type: 'number', minimum: 0, maximum: 1000, description: 'Rise in cm a river may make over one sample before it counts as flowing uphill (default 5).' },
    },
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems', 'no_water'], description: 'ok: nothing wrong; problems: see each body and floater; no_water: none in the level.' },
      problems: int('Findings in all.'),
      bodies: ROWS('Each water body: actor, kind (river, lake, ocean, custom), splinePoints, lengthM, ok, and problems: each {check (shape, flow, ground, zone, material), text, at {x, y, z} where it is}.'),
      floaters: ROWS('Each actor with a buoyancy component: actor, pontoons, massKg, buoyancyCoefficient, weightN, maxLiftN, floats, stable, submerged (share of the pontoons\' height under water at rest; only when it floats and is stable), waterLineAboveCentreCm, water (the body under it: of the bodies covering it, the highest surface, as the plugin takes the one it is most immersed in), settlesByCm (how far it moves to rest: + up), ok, and problems: each {check (body, pontoons, lift, balance, water), text}.'),
      zones: int('Water zones in the level.'),
      ms: num('Milliseconds the call took.'),
    },
    plugins: WATER, effect: 'read', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'verify_water' },
    exampleOutput: { success: true, message: '2 problem(s) in 2 water bodies and 1 floater(s): 1 flow, 1 sinking.', verdict: 'problems', problems: 2 },
  }),
  buildRecord({
    id: 'build_environment.generate_rivers', action: 'generate_rivers', family: F,
    topics: ['rivers from terrain', 'place rivers', 'where would water flow', 'drainage rivers', 'realistic rivers', 'rivers follow valleys'],
    summary: 'Place Water plugin rivers where the landscape\'s own water would run, and prove them with verify_water. The landscape\'s heights go through the drainage erode_landscape uses (depressions filled by Priority-Flood, each cell draining to its steepest lower neighbour, the area draining through every cell); each channel draining catchmentM2 or more (default 2% of the landscape) becomes a river along its course on the filled surface, so it never runs uphill, surfaceOffsetCm above the ground. Width and depth grow downstream with the area drained, by the hydraulic geometry of rivers (Leopold and Maddock 1953: width as catchment^0.5 x widthScale, depth as catchment^0.4 x depthScale, in cm from m2). The landscape is not changed. One undo step. The reply lists each river and verification: verify_water\'s verdict on the new rivers. Refused with LANDSCAPE_NOT_FOUND, NO_RIVERS (no channel drains that much: lower catchmentM2), INVALID_ARGUMENT (over 4,194,304 vertices).',
    whenToUse: ['A landscape needs rivers that follow its valleys and drain the way water would.'],
    whenNotToUse: ['A river should follow a path you choose (create_water_body_river with its spline).', 'The ground itself should be carved by water first (erode_landscape, then this).'],
    inputProps: { ...LANDSCAPE,
      catchmentM2: { type: 'number', minimum: 1, description: 'Area in m2 a channel must drain to become a river (default 2% of the landscape).' },
      maxRivers: { type: 'integer', minimum: 1, maximum: 20, description: 'Most rivers, largest catchment first (default 3).' },
      widthScale: { type: 'number', minimum: 0.01, maximum: 100, description: 'Width in cm per square root of m2 drained (default 0.5: 1 km2 gives a 5 m river).' },
      depthScale: { type: 'number', minimum: 0.01, maximum: 100, description: 'Depth in cm per m2 drained to the 0.4 (default 0.5).' },
      surfaceOffsetCm: num('How far above the ground the surface runs (default 10).') },
    outputProps: {
      rivers: ROWS('Each river made: actor, points, catchmentM2, lengthM, mouthWidthCm, mouthDepthCm.'),
      catchmentM2: num('The catchment threshold used.'),
      verification: OBJ('verify_water on the new rivers: verdict (ok, problems), problems, bodies.'),
    },
    plugins: WATER, effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'generate_rivers', landscapeName: 'Landscape', maxRivers: 2 },
  }),
  buildRecord({
    id: 'build_environment.fit_buoyancy', action: 'fit_buoyancy', family: F,
    topics: ['make it float', 'boat buoyancy', 'pontoons', 'floating raft', 'buoyancy setup', 'float on water'],
    summary: 'Make an actor float on Water plugin water at the depth asked for, and prove it with verify_water. The actor gets a buoyancy component (kept when it has one) with pontoons under its hull\'s corners (pontoons 2 along its length, 4 at the corners or 6 with two midships; spheres of radiusCm, default the smaller of half the hull\'s height and a fifth of its width, measured on the scaled hull), and the BuoyancyCoefficient that rests it with submerged of the pontoons\' height under water, solved from the plugin\'s own force model against its mass; MaxBuoyantForce is raised when it would clamp a fully submerged pontoon. simulate (default true) turns on its root\'s physics, which buoyancy needs. One undo step. The reply carries verification: verify_water\'s verdict on the actor. Refused with ACTOR_NOT_FOUND, NO_PRIMITIVE_ROOT, NO_MASS (its root has no collision), INVALID_ARGUMENT (pontoons other than 2, 4 or 6, or radiusCm not above 0), WATER_PLUGIN_NOT_ENABLED, UNSUPPORTED_ENGINE (a buoyancy component without BuoyancyData.Pontoons; nothing is added).',
    whenToUse: ['A boat, buoy, raft or crate should float on a water body.'],
    whenNotToUse: ['Only whether something floats is wanted (verify_water).'],
    inputProps: {
      actor: str('The actor to float (label or name).'),
      pontoons: { type: 'integer', enum: [2, 4, 6], description: 'Pontoons (default 4).' },
      submerged: { type: 'number', minimum: 0.05, maximum: 0.95, description: 'Share of the pontoons\' height under water at rest (default 0.5).' },
      radiusCm: { type: 'number', minimum: 1, description: 'Pontoon radius in cm (default from the hull).' },
      simulate: bool('Turn on physics on the actor\'s root, which buoyancy needs (default true).'),
    },
    required: ['actor'],
    outputProps: {
      actor: str('The actor floated.'),
      componentAdded: bool('A buoyancy component was added.'),
      pontoons: int('Pontoons written.'),
      radiusCm: num('Their radius.'),
      buoyancyCoefficient: num('The coefficient written.'),
      massKg: num('The mass it balances.'),
      verification: OBJ('verify_water on the actor: verdict, floaters.'),
    },
    plugins: WATER, effect: 'write', latency: 'interactive', resources: 'low',
    exampleInput: { action: 'fit_buoyancy', actor: 'Boat', submerged: 0.4 },
  }),
];

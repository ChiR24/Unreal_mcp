/**
 * Vegetation records (2 actions, foliage family): compile_vegetation grows foliage by plant competition over the
 * level's ground and proves what it wrote with audit_vegetation, which judges any foliage as it stands.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { bool, int, num, str } from '../shared/schema-props.js';

const F = 'foliage';
const XY = { type: 'object', additionalProperties: false, required: ['x', 'y'], properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number', description: 'Ignored.' } } } as const;
const AREA = { type: 'object', additionalProperties: false, required: ['min', 'max'], properties: { min: XY, max: XY }, description: 'The area, {min, max} in world cm (z ignored).' };
const RANGE = (what: string) => ({ type: 'object', additionalProperties: false, properties: { min: { type: 'number' }, max: { type: 'number' } }, description: what });
const RULES = {
  minPerHectare: { type: 'number', minimum: 0, description: 'The fewest instances a hectare of the area may hold (density rule).' },
  maxPerHectare: { type: 'number', minimum: 0, description: 'The most instances a hectare of the area may hold (density rule).' },
};
const ECOLOGY = {
  foliageType: str('The foliage type, or a static mesh (its /Game/Foliage/Auto_ type is made once and reused).'),
  layer: { type: 'integer', minimum: 0, maximum: 15, description: 'Plants collide only within a layer (default 0, so every species competes); a higher layer shades the ones below: ground cover 0, shrubs 1, trees 2.' },
  collisionRadiusCm: { type: 'number', minimum: 1, description: 'Footprint radius at scale 1 (default the type\'s CollisionRadius).' },
  shadeRadiusCm: { type: 'number', minimum: 0, description: 'Shade radius at scale 1 (default the type\'s ShadeRadius).' },
  growsInShade: bool('Survives in shade (default the type\'s bCanGrowInShade).'),
  priority: num('In a collision the lower priority dies first, then the smaller, then the younger (default the type\'s OverlapPriority).'),
  minScale: { type: 'number', minimum: 0.01, description: 'A seedling\'s scale (default the type\'s ProceduralScale min).' },
  maxScale: { type: 'number', minimum: 0.01, description: 'Full-grown scale at maxAge (default ProceduralScale max).' },
  maxAge: { type: 'number', minimum: 0, description: 'Years to full size (default the type\'s MaxAge).' },
  lifespanYears: { type: 'number', minimum: 0, description: 'Years after which a plant dies (default 0: never).' },
  seedsPerYear: { type: 'integer', minimum: 0, maximum: 50, description: 'Seeds each plant past half its maxAge spreads a year (default the type\'s SeedsPerStep).' },
  spreadCm: { type: 'number', minimum: 0, description: 'Average seed distance (default AverageSpreadDistance).' },
  spreadVarianceCm: { type: 'number', minimum: 0, description: 'Seed distance varies by up to this (default SpreadVariance).' },
  initialPerHectare: { type: 'number', minimum: 0, description: 'First seeds a hectare (default 100 x InitialSeedDensity squared).' },
  slopeDeg: RANGE('Ground slope it takes root on, degrees (default the type\'s GroundSlopeAngle).'),
  heightCm: RANGE('Ground height it takes root at, cm (default the type\'s Height).'),
  zones: { type: 'array', items: { type: 'string' }, description: 'The zones it grows in, by name from zones (default every zone); a plant outside them is a zones violation.' },
  ...RULES,
};
const ZONES = { type: 'object', additionalProperties: false, required: ['zones'], properties: {
  zones: { type: 'array', minItems: 1, maxItems: 62, items: { type: 'object', additionalProperties: false, required: ['name'], properties: {
    name: str('The zone\'s name, which species zones lists.'), weight: { type: 'number', minimum: 0, description: 'How often it is picked where several suit a cell (default 1).' },
    slopeDeg: RANGE('Ground slope the zone takes, degrees (default any).'), heightCm: RANGE('Ground height the zone takes, cm (default any).'),
    minClearanceCm: { type: 'number', minimum: 0, description: 'Room from anything that is not ground the zone needs, cm (default 0).' },
  } } },
  apart: { type: 'array', items: { type: 'array', minItems: 2, maxItems: 2, items: { type: 'string' } }, description: 'Pairs of zone names never laid in side-by-side cells (water apart from forest).' },
  cellCm: { type: 'number', minimum: 25, maximum: 10000, description: 'Zone cell size (default 400; at most 256 x 256 cells).' },
  seed: int('Seed of the zoning (default 1).'), maxBacktracks: { type: 'integer', minimum: 0, maximum: 100000, description: 'Contradictions undone before a fresh seed (default 2000).' },
} , description: 'Lay the area out in zones first: a wave function collapse over a cell grid, each cell measured on the ground (slope, height, clearance) and given a zone that suits it, never beside a zone it is kept apart from, backtracking on contradiction. Species with zones grow only in theirs. ZONES_UNSOLVED when no zoning fits.' };
const ZONE_MAP = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The zone map compile_vegetation returned ({originCm, cellCm, width, height, zones, cells}): with zones and species zones, the zones rule checks each cell suits its ground as read now, no apart pair touches and every plant stands in its zones.' };
const SPECIES_AUDIT = { type: 'array', minItems: 1, maxItems: 32, items: { type: 'object', additionalProperties: false, required: ['foliageType'], properties: ECOLOGY }, description: 'The species judged and their rules (default every foliage type with an instance in the area, on its own fields).' };
const SPECIES_GROW = { type: 'array', minItems: 1, maxItems: 32, items: { type: 'object', additionalProperties: false, required: ['foliageType'], properties: {
  ...ECOLOGY,
  cullDistanceCm: RANGE('Written onto the type: the distances its instances fade out between, cm.'),
  wpoDisableDistanceCm: { type: 'number', minimum: 0, description: 'Written onto the type: past this distance its wind (world position offset) stops.' },
  alignToNormal: bool('Tilt each instance to the ground\'s normal (default false: upright).'),
} }, description: 'The species to grow, 1-32, each on its foliage type\'s own ecology fields with these changes.' };
const AUDIT_IN = {
  allowedOverlap: { type: 'number', minimum: 0, maximum: 0.9, description: 'Two plants of a layer collide when nearer than (1 - this) x the sum of their radii (default 0).' },
  groundToleranceCm: { type: 'number', minimum: 0.1, maximum: 1000, description: 'How far an instance\'s base may be from the ground under it (default 10).' },
  groundActors: { type: 'array', items: { type: 'string' }, description: 'Actors that count as ground besides a landscape (default any landscape): anything else under a plant is an obstacle.' },
  platform: str('Which platform\'s budgets judge cull, instances and nanite (default the manifest\'s defaultPlatform).'),
};
const AUDIT_OUT = {
  verdict: str('pass, fail or inconclusive.'), instances: int('Instances judged.'), failed: int('Rules broken.'), inconclusive: int('Rules undecided.'),
  rules: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'overlap, shade, density, grounded, cull, instances, nanite, wind and zones, each {checked, failed, inconclusive}.' },
  species: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: '{foliageType, instances, perHectare, layer, collisionRadiusCm, cullDistanceCm, nanite, triangles, swaysInWind, wpoDisableDistanceCm}.' }, description: 'Each species judged.' },
  violations: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: '{rule, where}.' }, description: 'At most 50.' },
  levelInstances: int('Foliage instances in the whole level.'), windSources: int('Directional wind sources in the level.'),
};

export const VEGETATION_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_vegetation', action: 'audit_vegetation', family: F,
    topics: ['audit foliage', 'check vegetation', 'overlapping trees', 'floating foliage', 'foliage density', 'foliage cull distance budget', 'nanite foliage wind'],
    summary: 'Judge the foliage in an area as it stands, writing nothing. Rules: overlap (no two instances of a layer nearer than their collision radii times scale allow), shade (none that cannot grow in shade under a larger plant\'s shade radius, or any of a higher layer), density (each species\' instances a hectare within minPerHectare and maxPerHectare), grounded (the first solid thing under each instance is ground, a landscape or groundActors, within groundToleranceCm of its base: not an obstacle, not in the air; up to 20000 traced, evenly sampled past that), cull (each type\'s cull distance set and within the budget manifest\'s maxFoliageCullDistanceCm), instances (the level\'s foliage within maxFoliageInstances), nanite (a mesh drawn without Nanite within maxTrianglesPerMesh), wind (a Nanite mesh whose material sways has a WPO disable distance) and zones (with zones and a zoneMap: every cell suits its ground, no apart pair touches, every plant in its species\' zones). A budget the manifest leaves out is not judged. Verdict pass, fail, or inconclusive (no instance, ground not found under one, or a manifest that does not read).',
    whenToUse: ['Foliage was painted, scattered or grown and should be checked for overlaps, floating instances, density and budgets.'],
    whenNotToUse: ['Counting or listing instances only: get_foliage_instances.', 'Growing new vegetation: compile_vegetation (its proof is this audit).'],
    inputProps: { area: AREA, species: SPECIES_AUDIT, ...AUDIT_IN, zones: ZONES, zoneMap: ZONE_MAP,
      groundCellCm: { type: 'number', minimum: 10, maximum: 1000, description: 'Spacing of the ground traces the zones rule reads (default 100).' } },
    outputProps: { ...AUDIT_OUT, groundSampleStride: int('Every how many instances the grounded rule traced.') },
    required: [], effect: 'read', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'audit_vegetation', area: { min: { x: 0, y: 0 }, max: { x: 5000, y: 5000 } }, species: [{ foliageType: '/Game/Foliage/FT_Oak', layer: 2 }, { foliageType: '/Game/Foliage/FT_Fern', layer: 0, maxPerHectare: 4000 }] },
  }),
  buildRecord({
    id: 'build_environment.compile_vegetation', action: 'compile_vegetation', family: F,
    topics: ['biome zones', 'grow a forest', 'procedural vegetation', 'plant competition', 'ecosystem simulation', 'natural tree distribution', 'scatter trees with undergrowth', 'foliage with wind'],
    summary: 'Grow vegetation over an area by plant competition and prove it. Each species is seeded (initialPerHectare), then year by year ages (scale from minScale to maxScale over maxAge), spreads seeds (seedsPerYear at spreadCm) and is thinned: where two plants of a layer collide the one with lower priority, then the smaller, then the younger dies, and a plant that cannot grow in shade dies under a larger one (Deussen et al. 1995; the model Unreal\'s procedural foliage runs on its own tiles, read from the same foliage type fields). Seeds take root only on ground (a landscape, or groundActors) within the species\' slopeDeg and heightCm, and only with room for the full-grown plant from anything that is not ground (buildings, roads, rocks). Every instance of the species already in the area stays and wins (clear removes them first). The survivors are written as foliage instances on the ground, each species\' cullDistanceCm and wpoDisableDistanceCm onto its type and wind onto the level\'s directional wind source, in one undo step, and proved by audit_vegetation on what stands (proof, verdict). dryRun grows and judges, writing nothing. With zones the area is first laid out in zones by wave function collapse with backtracking (each ground cell given a zone its slope, height and clearance suit, pairs in apart never side by side), and each species grows only in its zones; the proof also judges the zone map. Refused: ZONES_UNSOLVED (no zoning fits the ground), NO_GROUND (nothing under the area is ground), TIMEOUT (the ground could not be read in time), ASSET_NOT_FOUND, ACTOR_NOT_FOUND, INVALID_ARGUMENT.',
    whenToUse: ['A forest, meadow or garden should look naturally spaced, with undergrowth under trees and nothing on roads or buildings.'],
    whenNotToUse: ['Instances at given places: add_foliage_instances.', 'A brush stroke of one type: paint_foliage.', 'Species rules as a PCG graph: manage_pcg compile_biome.'],
    inputProps: {
      area: AREA, species: SPECIES_GROW, ...AUDIT_IN, zones: ZONES,
      years: { type: 'integer', minimum: 0, maximum: 500, description: 'Years of growth (default 20).' },
      seed: int('Seed (default 1): the same ground, species and seed grow the same.'),
      maxPlants: { type: 'integer', minimum: 1, maximum: 50000, description: 'The most plants grown (default 20000); seeds past it are not sown.' },
      groundCellCm: { type: 'number', minimum: 10, maximum: 1000, description: 'Spacing of the ground traces (default the smallest seedling\'s radius, 25-200 cm; at most 512 x 512 traces).' },
      clear: bool('Replace the species\' instances in the area: the new growth ignores them and they go once it is grown; growth that runs out of time is refused with nothing cleared (default false: they stay and win).'),
      wind: { type: 'object', additionalProperties: false, properties: {
        name: str('Label of the directional wind source (default Wind; made when missing).'), yawDeg: num('Direction it blows, degrees about Z.'),
        strength: { type: 'number', minimum: 0, maximum: 10 }, speed: { type: 'number', minimum: 0, maximum: 100 },
        minGust: { type: 'number', minimum: 0, maximum: 10 }, maxGust: { type: 'number', minimum: 0, maximum: 10 },
      }, description: 'The level\'s wind, for materials that sway by it.' },
      dryRun: bool('Grow and judge, writing nothing (default false).'),
    },
    outputProps: {
      placed: int('Instances written.'), verdict: str('The proof\'s verdict: pass, fail or inconclusive.'),
      proof: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'audit_vegetation on the area after writing: verdict, rules, species, violations.' },
      perSpecies: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: '{foliageType, grown, placed}.' }, description: 'Each species.' },
      standing: int('Instances that stood in the area before and were kept.'), cleared: int('Instances clear removed (dryRun: would remove).'), years: int('Years grown.'),
      seeded: int('Seeds that took root.'), crowdedOut: int('Plants that lost a collision.'), shadedOut: int('Plants that died in shade.'), diedOfAge: int('Plants past their lifespan.'),
      seedsOnBadGround: int('Seeds that fell where they could not grow.'), capped: bool('maxPlants held seeds back.'), timedOut: bool('The years stopped at the time limit.'),
      unplaced: int('Grown plants with no ground found at their exact spot.'), groundCellCm: num('Spacing of the ground traces used.'), windSource: str('The wind source set.'),
      zoneMap: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With zones: the map laid ({originCm, cellCm, width, height, zones, cells as zone indices row by row, -1 off the ground, cellsPerZone, backtracks}); pass it to audit_vegetation to judge it later.' },
      seconds: num('Time the call took.'),
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope}.' },
    },
    required: ['area', 'species'], effect: 'write', latency: 'long-running', resources: 'high',
    behavior: { longRunning: true },
    exampleInput: { action: 'compile_vegetation', area: { min: { x: 0, y: 0 }, max: { x: 10000, y: 10000 } }, species: [{ foliageType: '/Game/Foliage/FT_Oak', layer: 2, collisionRadiusCm: 300, shadeRadiusCm: 600, cullDistanceCm: { min: 15000, max: 20000 } }, { foliageType: '/Game/Foliage/FT_Fern', layer: 0, collisionRadiusCm: 40, growsInShade: true }], years: 30, wind: { yawDeg: 45, strength: 0.4 } },
  }),
];

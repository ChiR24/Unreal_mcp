/**
 * Terrain compiler records (2 actions, landscape family): compile_terrain shapes a landscape from landforms and proves
 * its pads and paths on what it wrote; audit_terrain judges a landscape against the same rules, writing nothing.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { P } from './properties.js';
import { bool, int, num, str } from '../shared/schema-props.js';

const F = 'landscape';
const LANDSCAPE = { landscapeName: P.landscapeName, landscapePath: P.landscapePath, landscapeActorPath: P.landscapeActorPath };
const XY = { type: 'object', additionalProperties: false, required: ['x', 'y'], properties: { x: num('World X, cm.'), y: num('World Y, cm.') } } as const;
const XYZ = (zDesc: string) => ({ type: 'object', additionalProperties: false, required: ['x', 'y'], properties: { x: num('World X, cm.'), y: num('World Y, cm.'), z: num(zDesc) } }) as const;
const POINTS = { type: 'array', minItems: 2, items: XY, description: 'The line through these points, world cm.' } as const;
const REGION = { ...P.region, description: 'Vertices to work on, {minX, minY, maxX, maxY} in the landscape\'s vertex grid (default all).' };
const PADS = (zDesc: string) => ({
  type: 'array', description: 'Flat plots: every vertex within radiusCm of location at one floor height (radiusCm at most the region\'s width plus height).',
  items: { type: 'object', additionalProperties: false, required: ['location', 'radiusCm'], properties: { location: XYZ(zDesc), radiusCm: { type: 'number', minimum: 1, description: 'The plot\'s radius, cm.' } } },
});
const PATHS = (desc: string) => ({
  type: 'array', description: desc,
  items: { type: 'object', additionalProperties: false, required: ['points'], properties: {
    points: POINTS,
    widthCm: { type: 'number', minimum: 1, description: 'Tread width, cm (default 4 cells).' },
    maxGrade: { type: 'number', minimum: 0.001, description: 'Steepest rise over run along it (default 0.1, a 10% grade).' },
  } },
});
const LANDFORMS = (desc: string) => ({
  type: 'array', description: desc,
  items: { type: 'object', additionalProperties: false, required: ['points', 'z'], properties: {
    points: POINTS, z: num('Crest or floor height, world cm.'), widthCm: { type: 'number', minimum: 1, description: 'Full width at the base, cm (default 20 cells).' },
  } },
});
const CHECKS = (desc: string) => ({ type: 'array', description: desc, items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: '{status: pass, fail or outside_region, the measure, at {x, y} where it is worst}.' } });
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const TILES = { type: 'object', additionalProperties: false, properties: {
  levelsZ: { type: 'array', minItems: 1, maxItems: 8, items: { type: 'number' }, description: 'Each level\'s world height, rising (default: levels from baseZ by levelStepCm).' },
  levels: { type: 'integer', minimum: 1, maximum: 8, description: 'How many levels, without levelsZ (default 3).' },
  levelStepCm: { type: 'number', minimum: 1, description: 'Rise from one level to the next, without levelsZ (default 1000).' },
  baseZ: num('The lowest level\'s world height, without levelsZ (default the landscape\'s zero).'),
  tileCm: { type: 'number', minimum: 1, description: 'A tile\'s side, cm (default 16 cells).' },
  shapes: { type: 'object', additionalProperties: false, description: 'How often each tile shape is picked (default 1 each, saddle 0: never).', properties: {
    flat: { type: 'number', minimum: 0 }, ramp: { type: 'number', minimum: 0 }, outer: { type: 'number', minimum: 0, description: 'One corner up.' },
    inner: { type: 'number', minimum: 0, description: 'Three corners up.' }, saddle: { type: 'number', minimum: 0, description: 'Two opposite corners up.' },
  } },
  levelWeights: { type: 'array', items: { type: 'number', minimum: 0 }, description: 'How often tiles on each level are picked, lowest first (default 1).' },
  pins: { type: 'array', description: 'Tiles that must be flat at a level: the tile holding location.', items: { type: 'object', additionalProperties: false, required: ['location', 'level'], properties: {
    location: XY, level: { type: 'integer', minimum: 0, maximum: 7, description: 'The level, 0 the lowest.' },
  } } },
  borderLevel: { type: 'integer', minimum: 0, maximum: 7, description: 'The outermost ring of tiles flat at this level (an island at 0).' },
  weight: { type: 'number', minimum: 0.001, maximum: 100, description: 'How hard the ground is pulled to the tiles (default 0.5).' },
  seed: int('Seed of the tiling (default 1).'), maxBacktracks: { type: 'integer', minimum: 0, maximum: 100000, description: 'Contradictions undone before a fresh seed (default 4000).' },
}, description: 'Lay the region out in landform tiles first: square tiles from a height-level kit (flat, ramp, outer and inner corner, saddle: a tile is the level at its four corners, a level apart at most) placed by wave function collapse with backtracking so side by side tiles agree on the corners they share, pins and borderLevel held. The ground is pulled to the tiles (each tile\'s corner levels blended across it), the other landforms go on top, and the proof judges the tile map. TILES_UNSOLVED when no tiling fits.' };
const TILE_MAP = { ...BOUNDARY, description: 'The tile map compile_terrain returned ({originCm, tileCm, width, height, levelsZ, tiles}): the tiles rule checks every tile is a kit shape, side by side tiles agree on shared corners and the ground at each tile corner is within tileToleranceCm of its level.' };
const TILE_TOLERANCE = { type: 'number', minimum: 0, description: 'How far the ground at a tile corner may be from its level, cm (default a quarter of the smallest level step).' };
const AUDIT_OUT = {
  verdict: str('pass (every rule holds), fail (one does not) or inconclusive (one lies outside the region, or none was asked).'),
  failed: int('Rules that failed.'),
  inconclusive: int('Rules that could not be judged.'),
  slopeHistogram: { type: 'array', items: { type: 'integer' }, description: 'Vertices by slope, 10 degrees a bin from 0 to 90.' },
  walkableShare: num('Share of vertices no steeper than walkableSlopeDeg.'),
  maxSlopeDeg: num('The steepest slope, degrees.'),
  drains: bool('Every vertex has a path to the region\'s border that never climbs.'),
  undrainedCells: int('Vertices with no such path.'),
  toleranceCm: num('One stored height step: rounding to it may add one step to any height difference judged.'),
  pads: CHECKS('Per pad: maxDeviationCm from its floor and floorZ.'),
  paths: CHECKS('Per path: steepestGrade along its centre line.'),
  reach: CHECKS('Per reach rule: walkedM, the shortest walk with no step steeper than its grade.'),
  tiles: { ...BOUNDARY, description: 'With a tile map: {status, maxDeviationCm (the worst tile corner off its level), at, mismatched (tiles not a kit shape or shared corners disagreed), corners judged, toleranceCm}.' },
};

export const TERRAIN_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.compile_terrain', action: 'compile_terrain', family: F,
    topics: ['terrain tiles', 'compile terrain', 'terrain from landforms', 'shape a landscape', 'mountains and valleys', 'flat building plots', 'walkable paths', 'procedural landscape', 'terrain with roads and pads'],
    summary: 'Shape a landscape (or a region of it) from landforms and prove it. peaks, ridges and valleys pull the ground towards their heights, as the smoothest surface through them (a membrane solved coarse to fine); pads are flat plots held exactly at their floor (z, or the ground\'s height at the centre); paths are treads held under their maxGrade end to end, graded along their length and joined to the pads they reach. roughnessCm adds noise where nothing holds the ground, erosion wears it as erode_landscape does, and the held cells are then put back and blended in over blendCm. A region keeps its border by default so the result joins the ground round it; fromZ starts from flat ground instead of the current heights. Written into the edit layer sculpt writes, as one undo step; dryRun writes nothing. The reply\'s proof is audit_terrain on what was written (read back from the landscape): every pad at its floor and every path under its grade, verdict pass or fail (inconclusive when no pad or path was given, or one lies outside the region). With tiles the region is first laid out in landform tiles by wave function collapse with backtracking (side by side tiles agree on their shared corner levels), the ground is pulled to them and the proof also judges the tile map. Refused, changing nothing: TILES_UNSOLVED (no tiling fits the pins and border), LANDSCAPE_NOT_FOUND, INVALID_LANDSCAPE (non-square cells), INVALID_REGION, INVALID_ARGUMENT (a malformed landform, nothing to compile, or more than 4,194,304 vertices). Without a renderer (-nullrhi) the heights land in the edit layer unmerged: terrainMerged false and a warning say how to merge them.',
    whenToUse: ['Terrain should be laid out on purpose: hills, a valley, flat plots for buildings and paths a character or vehicle can climb.', 'A level needs ground that provably keeps its build sites flat and its routes under a grade.'],
    whenNotToUse: ['One spot should rise, sink or flatten by hand: sculpt or modify_heightmap.', 'Existing terrain should only be weathered: erode_landscape.'],
    inputProps: { ...LANDSCAPE, region: REGION, tiles: TILES, tileToleranceCm: TILE_TOLERANCE,
      peaks: { type: 'array', description: 'Summits: the ground rises to z at location and falls off over radiusCm.', items: { type: 'object', additionalProperties: false, required: ['location', 'radiusCm'], properties: { location: XYZ('Summit height, world cm (required).'), radiusCm: { type: 'number', minimum: 1, description: 'Radius of its base, cm.' } } } },
      ridges: LANDFORMS('Crests along a line at height z, falling off across widthCm.'),
      valleys: LANDFORMS('Floors along a line at height z, rising across widthCm.'),
      pads: PADS('Floor height, world cm (default the ground at the centre).'),
      paths: PATHS('Walkable treads held under maxGrade along their length.'),
      roughnessCm: { type: 'number', minimum: 0, description: 'Noise amplitude where nothing holds the ground, cm (default 0).' },
      featureCm: { type: 'number', minimum: 1, description: 'The noise\'s largest wavelength, cm (default 40 cells).' },
      blendCm: { type: 'number', minimum: 1, description: 'How far round pads and paths the ground is blended back after noise and erosion, cm (default 6 cells).' },
      erosion: { type: 'object', additionalProperties: false, description: 'Wear the shaped ground before the pads and paths are put back (erode_landscape\'s passes). Omit to skip.', properties: {
        fillDepressions: bool('Fill pits first (default true).'),
        valleys: { type: 'number', minimum: 0, maximum: 1, description: 'Stream-power valley depth, 0 to 1 (default 0.3).' },
        droplets: { type: 'integer', minimum: 0, maximum: 1000000, description: 'Rain droplets (default a quarter of the vertices, at most 200,000).' },
        talusAngle: { type: 'number', minimum: 0, maximum: 80, description: 'Slump slopes steeper than this, degrees (default 0, off).' },
      } },
      holdBorder: bool('Keep the region\'s outermost vertices as they are (default true for a region, false for the whole landscape).'),
      fromZ: num('Start from flat ground at this world height instead of the current heights.'),
      seed: int('Seed for noise and droplets (default 1): the same inputs give the same ground.'),
      dryRun: bool('Compute and prove, writing nothing (default false).') },
    outputProps: {
      landscapeName: str('The landscape (its label).'),
      region: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The vertices compiled, {minX, minY, maxX, maxY}.' },
      dryRun: bool('Nothing was written.'),
      cells: int('Vertices in the region.'),
      changedCells: int('Vertices whose height changed.'),
      maxRaisedCm: num('Highest raise, cm.'),
      maxLoweredCm: num('Deepest cut, cm.'),
      membraneSweeps: int('Relaxation sweeps the membrane took, all levels.'),
      eroded: bool('Erosion ran.'),
      dropletsRun: int('Droplets run.'),
      verdict: str('The proof\'s verdict: pass, fail or inconclusive.'),
      proof: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'audit_terrain on the heights written, with the pads, paths and tile map as its rules.' },
      tileMap: { ...BOUNDARY, description: 'With tiles: the map laid ({originCm, tileCm, width, height, levelsZ, tiles as four corner levels each, X fastest, shapes counted, backtracks}); pass it to audit_terrain to judge the ground later.' },
      seconds: num('Time the call took.'),
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope}.' },
      terrainMerged: bool('Present, false, only in an editor that does not render (-nullrhi): the heights are in the edit layer but not merged into the terrain that is drawn, collides and is read back; a warning names the command that merges them.'),
    },
    requiredOneOf: ['landscapeName', 'landscapePath', 'landscapeActorPath'],
    effect: 'write', latency: 'long-running', resources: 'high',
    behavior: { longRunning: true },
    dispatchAction: 'compile_terrain',
    exampleInput: { action: 'compile_terrain', landscapeName: 'Landscape_1', peaks: [{ location: { x: 3000, y: 3000, z: 4000 }, radiusCm: 2500 }], pads: [{ location: { x: 9000, y: 9000, z: 1500 }, radiusCm: 800 }], paths: [{ points: [{ x: 9000, y: 9000 }, { x: 6000, y: 11800 }], maxGrade: 0.2 }] },
  }),
  buildRecord({
    id: 'build_environment.audit_terrain', action: 'audit_terrain', family: F,
    topics: ['audit terrain', 'check slopes', 'walkable terrain', 'terrain drainage', 'flat building plot check', 'path grade check', 'can a character reach', 'terrain reachability'],
    summary: 'Judge a landscape (or a region of it), writing nothing: a slope histogram, the share no steeper than walkableSlopeDeg (default 44.765, a character\'s walkable floor), the steepest slope and whether every vertex drains; and the rules asked: pads flat within padToleranceCm of their floor (z, or their own mean), paths no steeper than maxGrade along their centre line, reach rules that one place can be walked to from another with no step steeper than maxGrade (the shortest such walk comes back), and with a tileMap the tiles rule (kit shapes, shared corners agreed, the ground at each tile corner within tileToleranceCm of its level). Read from the edit layer sculpt writes. verdict pass when every rule holds, fail with each failing rule\'s measure and where it is worst, inconclusive when a rule lies outside the region or none was asked (requireDrainage makes drainage a rule).',
    whenToUse: ['Check that terrain keeps its building plots flat and its routes climbable before placing things on it.', 'Measure how much of a landscape a character can walk, and whether it holds standing water.'],
    whenNotToUse: ['The terrain should be changed: compile_terrain, erode_landscape or sculpt.'],
    inputProps: { ...LANDSCAPE, region: REGION,
      pads: PADS('Floor height, world cm (default the pad\'s own mean).'),
      paths: PATHS('Centre lines that must stay under maxGrade.'),
      reach: { type: 'array', description: 'Places that must be walkable to from one another.', items: { type: 'object', additionalProperties: false, required: ['from', 'to'], properties: {
        from: XY, to: XY, maxGrade: { type: 'number', minimum: 0.001, description: 'Steepest step allowed, rise over run (default 0.2).' },
      } } },
      padToleranceCm: { type: 'number', minimum: 0, description: 'How far a pad vertex may stray from its floor, cm (default 2).' },
      walkableSlopeDeg: { type: 'number', minimum: 0, maximum: 90, description: 'Slope counted walkable, degrees (default 44.765).' },
      requireDrainage: bool('Fail when any vertex drains nowhere (default false).'),
      tileMap: TILE_MAP, tileToleranceCm: TILE_TOLERANCE },
    outputProps: { landscapeName: str('The landscape (its label).'), cells: int('Vertices judged.'), seconds: num('Time the call took.'), ...AUDIT_OUT },
    requiredOneOf: ['landscapeName', 'landscapePath', 'landscapeActorPath'],
    effect: 'read', latency: 'interactive', resources: 'medium',
    dispatchAction: 'audit_terrain',
    exampleInput: { action: 'audit_terrain', landscapeName: 'Landscape_1', pads: [{ location: { x: 9000, y: 9000 }, radiusCm: 800 }], reach: [{ from: { x: 9000, y: 9000 }, to: { x: 1000, y: 1000 }, maxGrade: 0.15 }] },
  }),
];

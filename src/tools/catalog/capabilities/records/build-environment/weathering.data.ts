/**
 * Weathering records (2 actions, decal family): compile_weathering lays wear where rain, dust and splash would gather
 * on the actors asked, and proves it with audit_decals, which judges any decals as they stand.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { bool, int, num, str } from '../shared/schema-props.js';

const F = 'decal';
const XYZ = { type: 'object', additionalProperties: false, required: ['x', 'y', 'z'], properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } } } as const;
const FACING = { type: 'number', minimum: 0, maximum: 89, description: 'The most a decal\'s projection may be off square to its surface before it smears, degrees (default 30).' };
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const WEAR = { type: 'object', additionalProperties: false, properties: {
  cellCm: { type: 'number', minimum: 10, maximum: 2000, description: 'Size of the wear map\'s cells, about a decal\'s (default 150); deposits are gathered on them.' },
  apart: { type: 'array', items: { type: 'array', minItems: 2, maxItems: 2, items: { type: 'string' } }, description: 'Pairs of layer names never laid in side by side cells; a layer paired with itself never abuts.' },
  cleanWeight: { type: 'number', minimum: 0, description: 'How often a cell free to be clean or worn is left clean (default 1, against each layer\'s weight).' },
  seed: int('Seed of the wear map (default 1).'), maxBacktracks: { type: 'integer', minimum: 0, maximum: 100000, description: 'Contradictions undone before a fresh seed (default 2000).' },
}, description: 'Lay the wear as a map instead of picking spots: each face plane\'s cells are given a layer or left clean by wave function collapse with backtracking, a layer only where its agent gathered minShare, clean only below every layer\'s requireShare, layers in apart never side by side; one decal on each cell given a layer (count and spacingCm are not used). WEAR_UNSOLVED when no map fits.' };
const AUDIT_OUT = {
  verdict: str('pass, fail or inconclusive (no decal).'), decals: int('Decals judged.'), failed: int('Rules broken.'),
  rules: { ...BOUNDARY, description: 'material, surface, facing, receives, sort and, with wear, wear, each {checked, failed}.' },
  decalRows: { type: 'array', items: { ...BOUNDARY, description: '{name, sortOrder, surface, facingDeg}.' }, description: 'Each decal.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
};

export const WEATHERING_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_decals', action: 'audit_decals', family: F,
    topics: ['audit decals', 'check decals', 'floating decal', 'stretched decal', 'decal flicker', 'decal sort order', 'decal not showing'],
    summary: 'Judge decals as they stand, writing nothing: those named, else every decal in area, else every decal in the level. Rules: material (a Deferred Decal material), surface (its box reaches a surface along its projection, +X, where the surface\'s drawn triangles are, not only its collision), facing (it meets that surface within maxFacingDeg of square, or it smears), receives (the surface\'s component receives decals) and sort (no two decals of one sort order with different materials overlap on the same surface: their draw order would be left to chance); with wear and layers, wear (no two decals of layers kept apart stand in side by side cells of one face plane of one surface, each decal\'s layer found by its material). Verdict pass, fail, or inconclusive when there is no decal.',
    whenToUse: ['Decals were placed by hand or by a tool and should be checked for floating, smeared, hidden or flickering ones.'],
    whenNotToUse: ['Placing decals: place_decals or compile_weathering.'],
    inputProps: {
      decals: { type: 'array', items: { type: 'string' }, description: 'Decal actors (labels or names).' },
      area: { type: 'object', additionalProperties: false, required: ['min', 'max'], properties: { min: XYZ, max: XYZ }, description: 'Every decal whose origin is in this box, world cm.' },
      maxFacingDeg: FACING,
      wear: WEAR,
      layers: { type: 'array', minItems: 1, maxItems: 8, description: 'With wear: the layers it names, as compile_weathering was given them.', items: { type: 'object', additionalProperties: false, required: ['materialPath'], properties: {
        name: str('The layer\'s name in wear.apart (default layer1, layer2, ...).'), materialPath: str('The layer\'s decal material.'),
      } } },
    },
    outputProps: AUDIT_OUT,
    required: [], effect: 'read', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'audit_decals', area: { min: { x: -5000, y: -5000, z: -500 }, max: { x: 5000, y: 5000, z: 3000 } } },
  }),
  buildRecord({
    id: 'build_environment.compile_weathering', action: 'compile_weathering', family: F,
    topics: ['weather a building', 'rain streaks', 'grime where dirt collects', 'age a ruin', 'procedural weathering', 'dirt at the base of walls', 'dust on ledges', 'exposure-based wear'],
    summary: 'Weather actors with decals where the weather would mark them, and prove the decals. Each layer\'s agent is traced at the actors by gamma-ton tracing (Chen et al. 2005): rain falls along rainDirection and runs down every face it cannot sit on a cell at a time, leaving streaks below ledges and none in a shelter; dust comes from the whole sky and settles on what faces up; splash rises from the ground round them and fades over the first metre and a half. Where the agent gathered most (at least minShare of the most, spacingCm apart, up to count) the layer\'s decal is laid onto the drawn surface, square to it, rain decals upright so streaks run down, each layer at its own sort order (default its index) so overlapping layers never flicker, all in one undo step, and proved by audit_decals on what was laid (proof, verdict). Particles that hit something else first count as sheltered. dryRun traces and lists the spots, laying nothing. With wear the decals follow a wear map laid by wave function collapse with backtracking instead (layers kept apart never side by side, cells over requireShare always worn), proved by audit_decals\' wear rule too. Refused: WEAR_UNSOLVED, ACTOR_NOT_FOUND, MATERIAL_NOT_FOUND, DECAL_MATERIAL_REQUIRED, INVALID_ARGUMENT; NOTHING_PLACED when no agent reached the actors.',
    whenToUse: ['A building, ruin, statue or prop looks too clean and should get streaks, grime and dirt where weather would leave them.'],
    whenNotToUse: ['Decals at chosen points: place_decals.', 'Wear painted into a material or texture: the material tools.'],
    inputProps: {
      actors: { type: 'array', minItems: 1, items: { type: 'string' }, description: 'The actors to weather (labels or names); anything else only shelters them.' },
      layers: { type: 'array', minItems: 1, maxItems: 8, description: 'The wear, 1-8 layers, each a decal material and the agent that places it.', items: { type: 'object', additionalProperties: false, required: ['materialPath', 'agent'], properties: {
        materialPath: str('A decal material (Deferred Decal domain) or an instance of one.'),
        agent: { type: 'string', enum: ['rain', 'dust', 'splash'], description: 'rain: streaks down faces; dust: settles on what faces up; splash: rises from the ground.' },
        count: { type: 'integer', minimum: 1, maximum: 100, description: 'The most decals of the layer (default 12).' },
        minShare: { type: 'number', minimum: 0, maximum: 1, description: 'A spot must gather at least this share of the most any cell gathered (default 0.3).' },
        widthCm: { type: 'number', minimum: 1, description: 'Decal width (default 150).' },
        heightCm: { type: 'number', minimum: 1, description: 'Decal height, along the streak for rain (default 300 for rain, else 150).' },
        depthCm: { type: 'number', minimum: 1, description: 'Projection depth (default 60).' },
        spacingCm: { type: 'number', minimum: 1, description: 'The least distance between two of the layer\'s decals (default 0.8 x the smaller side).' },
        sortOrder: int('Draw order among overlapping decals (default the layer\'s index).'),
        name: str('With wear: the layer\'s name in wear.apart (default layer1, layer2, ...).'),
        requireShare: { type: 'number', minimum: 0, description: 'With wear: a cell gathering at least this share must carry the layer or another (default never).' },
        weight: { type: 'number', minimum: 0, description: 'With wear: how often the layer is picked where it is free to go (default 1).' },
      } } },
      wear: WEAR,
      particles: { type: 'integer', minimum: 100, maximum: 30000, description: 'Particles traced per agent (default 6000).' },
      rainDirection: { ...XYZ, description: 'The way the rain falls (default {x: 0.2, y: 0, z: -1}).' },
      cellCm: { type: 'number', minimum: 5, maximum: 1000, description: 'Size of the cells deposits are gathered on (default 50).' },
      seed: int('Seed (default 1): the same actors, layers and seed weather the same.'),
      label: str('Label prefix of the decals (default Weathering).'), folder: str('Outliner folder (default Weathering).'),
      maxFacingDeg: FACING,
      dryRun: bool('Trace and list the spots, laying nothing (default false).'),
    },
    outputProps: {
      placed: int('Decals laid.'), verdict: str('The proof\'s verdict: pass, fail, inconclusive, or not_run on a dry run.'),
      proof: { ...BOUNDARY, description: 'audit_decals on the decals laid.' },
      layers: { type: 'array', items: { ...BOUNDARY, description: '{materialPath, agent, sortOrder, count, spots: [{name, location, normal, share, on}]}.' }, description: 'Each layer.' },
      agents: { ...BOUNDARY, description: 'Per agent traced: {shot, landed, sheltered, cells, timedOut}.' },
      wear: { ...BOUNDARY, description: 'With wear: {planes, cells, required, laid, backtracks}.' },
      seconds: num('Time the call took.'),
      undo: { ...BOUNDARY, description: 'What editor undo takes back: {undoable, transactionScope}.' },
    },
    required: ['actors', 'layers'], effect: 'write', latency: 'interactive', resources: 'high',
    exampleInput: { action: 'compile_weathering', actors: ['Ruin_01'], layers: [{ materialPath: '/Game/Decals/M_RainStreak', agent: 'rain', count: 10 }, { materialPath: '/Game/Decals/M_Dirt', agent: 'splash', count: 8 }] },
  }),
];

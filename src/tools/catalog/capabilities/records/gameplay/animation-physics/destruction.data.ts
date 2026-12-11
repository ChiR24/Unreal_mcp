/**
 * Destruction and structural collapse records (3 actions), answered by the EngineWirePhysics domain pack
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Destruction/): verify_destruction, make_destructible,
 * test_collapse.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'destruction';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const GROUND = { type: 'number', minimum: 0, maximum: 200, description: 'A piece whose bottom is within this many cm of static geometry beneath it rests on the ground (default 5).' };

const REPORT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (not_fractured, loose_at_start, unsupported), count, text, at (piece names, up to 10).'),
  notes: ROWS('Worth knowing: no_support, unanchored, anchored_in_air, single_point_of_failure, islands, tiny_pieces, debris_kept, many_pieces; check, count, text, at.'),
  collection: STR('The geometry collection asset.'),
  actorName: STR('The placed actor read, when one was.'),
  pieces: NUM('Leaf pieces that simulate.'), clusters: NUM('Cluster bones.'), levels: NUM('Levels of the bone hierarchy.'),
  massKg: NUM('Mass of all pieces, as the engine computes it.'),
  anchoredPieces: NUM('Pieces anchored (kinematic from the start).'), groundPieces: NUM('Pieces resting on the ground beneath.'),
  supportPieces: NUM('Pieces anchored or on the ground: what holds the rest up.'),
  contacts: NUM('Glued contacts between pieces.'), groups: NUM('Groups of touching pieces.'),
  connectionGraph: { type: 'string', enum: ['stored', 'built_at_start'], description: 'stored: the collection keeps the connection graph Chaos simulates; built_at_start: Chaos builds one when the simulation starts.' },
  damageModel: { type: 'string', enum: ['thresholds', 'material_strength'], description: 'How Chaos decides a piece breaks.' },
  damageThresholds: { type: 'array', items: { type: 'number' }, description: 'Damage thresholds per cluster level (the thresholds model).' },
  tensileStrengthMPa: NUM('Tensile strength of the physical material (the material_strength model).'),
  bearing: ROWS('Load-bearing pieces, most mass held first: piece, bone, heldMassKg (what falls if it breaks), heldPieces, contactAreaCm2, breakThreshold (material_strength: tensile strength times contact area, in Chaos\'s strain units).'),
};

export const DESTRUCTION_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_destruction`, action: 'verify_destruction', family: F,
    topics: ['destruction check', 'structural collapse', 'geometry collection check', 'chaos destruction', 'what holds the building up', 'load bearing pieces', 'fracture check', 'floating pieces'],
    summary: 'Check whether a geometry collection holds up as a structure, changing nothing. Its leaf pieces are glued where they touch (the engine\'s proximity, with contact areas) and held up by anchored pieces and, when placed, by the ground under them; a support graph then gives the pieces with no glued path to either (unsupported: they fall as soon as their cluster breaks) and the load-bearing pieces, each with the mass that falls if it breaks. Problems: not_fractured, loose_at_start (clustering off), unsupported. Notes: no_support, unanchored, anchored_in_air, single_point_of_failure, islands, tiny_pieces, debris_kept, many_pieces. Refused with ACTOR_NOT_FOUND, NOT_A_GEOMETRY_COLLECTION, INVALID_ARGUMENT or DESTRUCTION_NOT_BUILT.',
    whenToUse: ['A destructible building, bridge or prop must be checked before Play: what falls when it breaks, which pieces carry the rest, and whether pieces float or are anchored in the air.'],
    whenNotToUse: ['The structure is not a geometry collection yet (make_destructible).', 'The prediction should be proved in the game (test_collapse).'],
    inputProps: {
      actorName: STR('A placed geometry collection actor, by label or name (its world, settings and the ground beneath are read).'),
      collectionPath: STR('A geometry collection asset, read on its own (no ground).'),
      groundCm: GROUND,
      maxBearing: { type: 'integer', minimum: 0, maximum: 100, description: 'Load-bearing pieces listed (default 10).' },
    },
    required: [], requiredOneOf: ['actorName', 'collectionPath'],
    outputProps: REPORT, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'verify_destruction', actorName: 'GC_Bridge' },
    exampleOutput: { success: true, message: '/Game/Destruction/GC_Bridge.GC_Bridge: 14 pieces, 4 anchored or on the ground; ok.', verdict: 'ok', pieces: 14, bearing: [{ piece: 'Pier_2', heldMassKg: 1840, heldPieces: 9 }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_destructible`, action: 'make_destructible', family: F,
    topics: ['make destructible', 'fracture mesh', 'destructible building', 'geometry collection from meshes', 'voronoi fracture', 'collapsible structure', 'chaos fracture'],
    summary: 'Turn static mesh actors that form a structure (walls, columns, a deck) into one geometry collection that stands and collapses as a structure, then run verify_destruction on it. Each source mesh is a piece, cut into cells Voronoi cells named after it (Deck_1, Deck_2, ...) where it is wider than minPieceCm (needs EngineWire\'s PlanarCut bridge, which enable_plugin PlanarCut turns on; cells 0 or 1 keeps pieces whole); every piece hangs straight from the root, and the engine\'s proximity with contact areas is stored as the connection graph Chaos simulates, so a piece breaks under its tensile strength times the area it touches its neighbours with (damageModel material_strength; thresholds uses damageThresholds per level). Pieces resting on the ground are anchored (anchor none leaves them free); broken pieces are removed removeDebrisSeconds after they break. The sources are deleted (keepSources hides them and turns their collision off). One undo step; the asset is saved. Refused with PIE_ACTIVE, ACTOR_NOT_FOUND, NOT_A_STATIC_MESH, ASSET_NOT_FOUND, INVALID_ARGUMENT, DESTRUCTION_NOT_BUILT, PLANARCUT_NOT_BUILT (cells asked for with the bridge off; nothing is changed) or NOTHING_CUT (cells asked for but no piece was cut: every one under minPieceCm; the step is undone).',
    whenToUse: ['A building, wall, bridge or prop made of static meshes should break apart in the game with its pieces held up by what they rest on.'],
    whenNotToUse: ['An existing geometry collection only needs checking (verify_destruction).'],
    inputProps: {
      actorNames: { type: 'array', items: { type: 'string' }, description: 'The static mesh actors the structure is made of; the first one\'s place is the new actor\'s.' },
      name: STR('The asset and actor name (default GC_<first actor>; made unique).'),
      path: STR('The folder for the asset (default /Game/Destruction).'),
      cells: { type: 'integer', minimum: 0, maximum: 64, description: 'Voronoi cells each source piece is cut into (default 8; 0 or 1 keeps pieces whole).' },
      minPieceCm: { type: 'number', minimum: 1, description: 'Pieces smaller than this across are not cut (default 40).' },
      seed: { type: 'integer', description: 'Seed of the cell sites (default 1).' },
      anchor: { type: 'string', enum: ['ground', 'none'], description: 'ground (default): pieces resting on the ground are anchored; none: no anchors.' },
      groundCm: GROUND,
      damageModel: { type: 'string', enum: ['material_strength', 'thresholds'], description: 'material_strength (default): break by the physical material\'s tensile strength times contact area; thresholds: by damageThresholds.' },
      damageThresholds: { type: 'array', items: { type: 'number' }, description: 'With damageModel thresholds: the damage threshold per cluster level.' },
      physicsMaterial: STR('A physical material asset for density and strength (default the engine\'s destructible material).'),
      removeDebrisSeconds: { type: 'number', minimum: 0, maximum: 600, description: 'Broken pieces are removed this long after they break (default 10; 0 keeps them).' },
      keepSources: { type: 'boolean', description: 'Hide the source actors and turn their collision off instead of deleting them (default false).' },
    },
    required: ['actorNames'],
    outputProps: {
      ...REPORT,
      collectionPath: STR('The geometry collection made.'), sourcePieces: NUM('Static meshes taken in.'), cellsMade: NUM('Bones the Voronoi cut made.'),
      anchored: NUM('Pieces anchored on the ground.'), sourcesKept: { type: 'boolean', description: 'The sources were hidden, not deleted.' },
      saved: { type: 'boolean', description: 'The asset was saved.' }, cutAvailable: { type: 'boolean', description: 'EngineWire\'s PlanarCut bridge was on, so pieces could be cut (enable_plugin PlanarCut turns it on).' },
    },
    outputRequired: ['verdict', 'collectionPath'],
    // The sources are deleted unless keepSources: destructive, as a delete is.
    effect: 'destructive', latency: 'interactive', resources: 'medium', editorStates: ['edit'], plugins: ['GeometryCollectionPlugin'],
    exampleInput: { action: 'make_destructible', actorNames: ['Pier_A', 'Pier_B', 'Deck'], cells: 6 },
    exampleOutput: { success: true, message: '/Game/Destruction/GC_Pier_A.GC_Pier_A made from 3 meshes: 18 pieces, 4 anchored on the ground; ok.', verdict: 'ok', collectionPath: '/Game/Destruction/GC_Pier_A.GC_Pier_A', actorName: 'GC_Pier_A', pieces: 18, cellsMade: 18, anchored: 4 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.test_collapse`, action: 'test_collapse', family: F,
    topics: ['test collapse', 'prove destruction', 'knock out a column', 'collapse simulation', 'structural failure test'],
    summary: 'Prove verify_destruction\'s prediction in the running game: one piece of a placed geometry collection (piece, by name or bone; default the piece that holds the most) is taken out of the simulation (released from its clusters without passing strain to its neighbours, then disabled, so it neither holds nor knocks anything), and every piece is watched for seconds of game time. The pieces that moved more than moveCm are set against the pieces the support graph predicted to fall: verdict matches, or differs with the pieces that fell or stood unexpectedly. Refused with NOT_PLAYING, ACTOR_NOT_FOUND, NOT_FOUND (no such piece), NOT_A_GEOMETRY_COLLECTION, NOTHING_BEARS, NOT_SIMULATING, PLAY_TIMEOUT (the game advanced less than the watch within ten times its length plus a minute of wall time: paused), CANCELLED or DESTRUCTION_NOT_BUILT.',
    whenToUse: ['A destructible structure should be shown to collapse as predicted when a load-bearing piece goes.'],
    whenNotToUse: ['Only the prediction is wanted (verify_destruction).'],
    inputProps: {
      actorName: STR('The geometry collection actor in the game, by label or name.'),
      piece: STR('The piece to take out, by bone name or index (default the load-bearing piece holding the most).'),
      seconds: { type: 'number', minimum: 0.5, maximum: 60, description: 'Game seconds to watch (default 3).' },
      moveCm: { type: 'number', minimum: 1, maximum: 1000, description: 'A piece that moved more than this fell (default 20).' },
      groundCm: GROUND,
    },
    required: ['actorName'],
    outputProps: {
      verdict: { type: 'string', enum: ['matches', 'differs'], description: 'matches: the pieces that fell are the ones predicted.' },
      actorName: STR('The actor tested.'), removedPiece: STR('The piece taken out.'), pieces: NUM('Pieces watched.'),
      predictedFalls: NUM('Pieces predicted to fall.'), fell: NUM('Pieces that moved more than moveCm.'),
      fellAsPredicted: NUM('Fell, as predicted.'), stoodAsPredicted: NUM('Stood, as predicted.'),
      fellUnexpectedly: { type: 'array', items: { type: 'string' }, description: 'Fell though predicted to stand (knocked over, or held only by friction).' },
      stoodUnexpectedly: { type: 'array', items: { type: 'string' }, description: 'Stood though predicted to fall (resting on others without glue).' },
      fallenMassKg: NUM('Mass that fell.'), watchedSeconds: NUM('Game seconds watched.'), moveCm: NUM('The move that counts as a fall.'),
    },
    outputRequired: ['verdict'],
    effect: 'write', latency: 'long-running', resources: 'medium', editorStates: ['pie'], behavior: { idempotency: 'non-idempotent', longRunning: true },
    exampleInput: { action: 'test_collapse', actorName: 'GC_Bridge', piece: 'Pier_A' },
    exampleOutput: { success: true, message: 'Pier_A taken out of GC_Bridge: 7 pieces predicted to fall, 7 fell (7 as predicted); matches.', verdict: 'matches', predictedFalls: 7, fell: 7 },
  }),
];

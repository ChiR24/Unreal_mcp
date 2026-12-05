/**
 * Sparse volume records: verify_sparse_volume (a sparse volume texture, the target of OpenVDB, EmberGen and Houdini
 * volume exports, checked frame by frame, and the Heterogeneous Volume playing it) and make_sparse_volume (a procedural
 * smoke plume or cloud written as one and, if asked, placed), answered by the EngineWireRendering domain pack
 * (plugins/EngineWire/Source/EngineWireRendering/Private/Volume/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';

const T = 'manage_effect';
const F = 'volume';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });

const LIMITS: Record<string, JsonObject> = {
  budgetMb: { type: 'number', minimum: 0.1, maximum: 65536, description: 'The most the streaming pool may take, in MB (default 128).' },
  dropRatio: { type: 'number', minimum: 0.01, maximum: 1, description: 'A frame holding under this share of both neighbours\' pages is a dropped frame (default 0.5).' },
  boundsJump: { type: 'number', minimum: 0.01, maximum: 1, description: 'Bounds changing by more than this share of the volume in one frame pop (default 0.25).' },
  maxStepFactor: { type: 'number', minimum: 0.1, maximum: 100, description: 'A player StepFactor above this is coarse (default 2).' },
  maxStretch: { type: 'number', minimum: 1, maximum: 100, description: 'With a player: voxels longer one way than another by more than this factor (the actor\'s scale) are stretched (default 2).' },
};

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (empty_frames, dropped_frames, over_budget; with a player: renderer_off, material_not_volume, no_sparse_volume, other_sparse_volume, resolution_mismatch, frame_range, frame_rate_zero), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: popping_bounds, full_precision, offset_bounds; with a player: not_playing, coarse_steps, stretched_voxels; check, count, text, at.'),
  volumePath: STR('The sparse volume texture checked (or written).'),
  actorName: STR('The Heterogeneous Volume checked with it.'),
  frames: NUM('Frames in the texture.'),
  resolution: { type: 'array', items: { type: 'number' }, description: 'The voxel resolution of the union of the frames\' bounds, x, y, z.' },
  mips: NUM('Mip levels.'),
  formatA: STR('Attribute set A\'s pixel format (PF_R16F...), empty when unused.'),
  formatB: STR('Attribute set B\'s pixel format, empty when unused.'),
  largestFrameMb: NUM('GPU memory of the largest frame\'s tiles when resident (18^3 voxels a 16^3 tile, every mip).'),
  totalMb: NUM('The same summed over every frame.'),
  poolMb: NUM('The streaming pool the texture asks for: the largest frame times its StreamingPoolSizeFactor.'),
  rows: ROWS('One per frame (the first 120): frame, pages (occupied tiles at full resolution), allPages (every mip), min and max (voxel bounds), mb.'),
};

export const SPARSE_VOLUME_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_sparse_volume`, action: 'verify_sparse_volume', family: F,
    topics: ['check openvdb volume', 'sparse volume texture', 'embergen export check', 'houdini vdb smoke', 'heterogeneous volume', 'volumetric smoke flickers', 'vdb memory budget'],
    summary: 'Check a sparse volume texture (volumePath: the asset an OpenVDB, EmberGen or Houdini volume imports as, static or animated) frame by frame from its built pages: empty frames and dropped frames (under dropRatio of both neighbours\' pages: a cache frame the solver lost, so the smoke blinks), and a streaming pool (the largest frame times StreamingPoolSizeFactor) over budgetMb. Noted: bounds popping between frames, 32-bit voxels where 16-bit do, bounds off the origin. With actorName (a Heterogeneous Volume; alone it names the texture through its material) the player is checked too: the renderer off, a material not in the Volume domain or sampling no or another texture, VolumeResolution or frame range out of step, playing at frame rate 0; noted: not playing, coarse StepFactor, non-uniform scale. One row per frame. Refused with SPARSE_VOLUME_NOT_BUILT where the engine has no voxel build API.',
    whenToUse: ['An imported or baked volume (smoke, fire, clouds) should be checked before use: flicker, popping, memory, or a Heterogeneous Volume that shows nothing or plays wrong.'],
    whenNotToUse: ['A Niagara particle effect (get_niagara_info), or a volume should be made (make_sparse_volume).'],
    inputProps: {
      volumePath: STR('The sparse volume texture (static or animated).'),
      actorName: STR('A Heterogeneous Volume actor that plays it, checked with it; alone it names the texture through its material.'),
      ...LIMITS,
    },
    required: [],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'low', editorStates: ['edit'],
    exampleInput: { action: 'verify_sparse_volume', volumePath: '/Game/FX/SVT_Explosion', actorName: 'Explosion' },
    exampleOutput: { success: true, message: 'SVT_Explosion: 96 frames, 42.3 MB pool; problems.', verdict: 'problems', problems: [{ check: 'dropped_frames', count: 1, text: 'Frames holding under 50% of both neighbours\' pages: a dropped cache frame flickers.', at: ['frame 41: 12 pages between 88 and 90'] }], volumePath: '/Game/FX/SVT_Explosion.SVT_Explosion', poolMb: 42.3 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_sparse_volume`, action: 'make_sparse_volume', family: F,
    topics: ['make volumetric smoke', 'procedural vdb', 'sparse volume texture from code', 'smoke plume volume', 'volumetric cloud asset', 'heterogeneous volume smoke'],
    summary: 'Write a procedural sparse volume texture at outputPath (made unique): shape plume (default: a smoke column rising from its base and widening as it climbs, its billows carried upward, frames default 24) or cloud (a still cumulus, one frame). Density from fractal noise at resolution^3 voxels (16-128, default 64), scaled by density, 16-bit float, voxels under 3% left empty; each frame cropped to what it holds and the sequence shifted to the origin, as the OpenVDB importer does. place puts a Heterogeneous Volume at location, voxelSize cm a voxel (default 4), playing at frameRate (default 24) and looping, with a material instance of the engine\'s SparseVolumeMaterial sampling the texture. Answers with verify_sparse_volume\'s checks on what was made (and its player). Refused with INVALID_ARGUMENT (a bad path or shape), PIE_ACTIVE or BUILD_FAILED.',
    whenToUse: ['Volumetric smoke or a cloud is wanted without an OpenVDB file, or a known-good volume to test a Heterogeneous Volume setup with.'],
    whenNotToUse: ['An existing volume should be checked (verify_sparse_volume), or particles are wanted (create_effect).'],
    inputProps: {
      outputPath: STR('Where to write the texture (/Game/...).'),
      shape: { type: 'string', enum: ['plume', 'cloud'], description: 'plume (rising smoke, animated) or cloud (still); default plume.' },
      resolution: { type: 'integer', minimum: 16, maximum: 128, description: 'Voxels along each side (default 64).' },
      frames: { type: 'integer', minimum: 1, maximum: 120, description: 'Frames (default 24 for a plume, 1 for a cloud).' },
      seed: { type: 'integer', description: 'The noise seed (default 7).' },
      density: { type: 'number', minimum: 0.01, maximum: 4, description: 'Scales the density (default 1).' },
      place: { type: 'boolean', description: 'Place a Heterogeneous Volume playing it (default false).' },
      location: { ...P.location, description: 'Where to place it, [x, y, z] (default the origin).' },
      voxelSize: { type: 'number', minimum: 0.1, maximum: 1000, description: 'Centimetres a voxel when placed (default 4).' },
      frameRate: { type: 'number', minimum: 1, maximum: 120, description: 'Frames a second when placed (default 24).' },
      ...LIMITS,
    },
    required: ['outputPath'],
    outputProps: { ...CHECKS, saved: { type: 'boolean', description: 'The texture was saved.' } }, outputRequired: ['verdict', 'volumePath'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'make_sparse_volume', outputPath: '/Game/FX/SVT_Smoke', shape: 'plume', resolution: 64, frames: 24, place: true, location: [0, 0, 0] },
    exampleOutput: { success: true, message: 'Made a plume in SVT_Smoke: 24 frames, 4.1 MB pool; ok.', verdict: 'ok', volumePath: '/Game/FX/SVT_Smoke.SVT_Smoke', actorName: 'SVT_Smoke', frames: 24, poolMb: 4.1, saved: true },
  }),
];

/**
 * Vertex animation texture records: verify_vertex_animation (a VAT's textures and the static mesh that plays them
 * checked for what moves or culls its vertices, and the texture compared with the animation it came from) and
 * make_vertex_animation (a skeletal mesh's animation baked into position and normal textures, a static mesh and a
 * playback material), answered by the EngineWireRendering domain pack
 * (plugins/EngineWire/Source/EngineWireRendering/Private/Vat/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';

const T = 'manage_effect';
const F = 'vertex_animation';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });

const BAKE: Record<string, JsonObject> = {
  frameRate: { type: 'number', minimum: 1, maximum: 240, description: 'Frames a second the animation is sampled at (default 30).' },
  maxFrames: { type: 'integer', minimum: 1, maximum: 4096, description: 'At most this many frames (default 256). A longer animation is baked from its start only and the reply says truncated.' },
  toleranceCm: { type: 'number', minimum: 0.001, maximum: 1000, description: 'How far a texel may sit from the animation before it drifts (default 0.5).' },
};

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (compressed_texture, srgb_texture, mipmapped_texture, resized_texture, texture_size_mismatch, no_lookup_channel, lookup_out_of_range, misaddressed_vertices, bounds_too_small, baked_drift, layout_mismatch), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: filtered_texture, eight_bit_positions, nanite; check, count, text, at.'),
  positionTexture: STR('The position (offset) texture checked.'),
  normalTexture: STR('The normal texture checked.'),
  meshPath: STR('The static mesh checked (or written).'),
  width: NUM('Texture width in texels.'),
  height: NUM('Texture height in texels.'),
  frames: NUM('Frames the texture holds as the mesh addresses it (height over the rows a frame takes).'),
  vertices: NUM('Vertices of the mesh with a lookup.'),
  lookupChannel: NUM('The UV channel holding the lookups.'),
  offsetRangeCm: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The texture\'s values (offsets, cm) from min to max, x, y, z each.' },
  maxDriftCm: NUM('With the animation: the largest distance between a texel and the vertex it stands for.'),
};

export const VERTEX_ANIMATION_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_vertex_animation`, action: 'verify_vertex_animation', family: F,
    topics: ['check vertex animation texture', 'vat texture settings', 'houdini vat broken', 'baked animation texture crowd', 'vat mesh culled', 'vertex animation jitter'],
    summary: 'Check a vertex animation texture (VAT: offsets from the rest pose, a row a frame, as Houdini and AnimToTexture bake) and the static mesh that plays it. positionTexture (and normalTexture): block compression, sRGB, mips and a resize each move vertices (problems); filtering and 8-bit positions are noted. meshPath: its lookup UVs (uvChannel, default the last) must land on texel centres, as the GPU reads them: half-float UVs miss on textures wider than about 1024 (misaddressed_vertices: turn on full-precision UVs), and lookups outside the texture read nothing; its bounds must hold the rest pose moved by the texture\'s offsets, or it is culled while on screen (bounds_too_small). With sourceMeshPath and animationPath (sampled at frameRate, maxFrames) the texture is compared with the animation as make_vertex_animation lays it out: baked_drift (frames off by more than toleranceCm) or layout_mismatch. A texture at another width is compared on the layout its width implies (layout says so), vertex v against the mesh\'s vertex v. Values are read as stored (cm offsets for this bake); an 8- or 16-bit export reads 0 to 1 unless boundsMin and boundsMax map it back to cm.',
    whenToUse: ['A baked vertex animation should be checked: vertices that jitter, swap or smear, a mesh that vanishes at the screen edge, or a bake gone stale after the animation changed.'],
    whenNotToUse: ['An animation should be baked (make_vertex_animation), or a skeletal animation checked as such (animation_physics).'],
    inputProps: {
      positionTexture: STR('The position (offset) texture.'),
      normalTexture: STR('The normal texture, if any.'),
      meshPath: STR('The static mesh that plays it.'),
      uvChannel: { type: 'integer', minimum: 0, maximum: 7, description: 'The UV channel holding the lookups (default the mesh\'s last).' },
      sourceMeshPath: STR('The skeletal mesh it was baked from, with animationPath: the texture is compared with the animation.'),
      animationPath: STR('The animation sequence it was baked from.'),
      boundsMin: { type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false, description: 'With boundsMax: the offset bounds an 8- or 16-bit texture was normalised into (Houdini\'s Bound Min/Max, AnimToTexture\'s MinBBox), in cm; its texels are mapped back through them before the comparison (remappedFromBounds).' },
      boundsMax: { type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false, description: 'With boundsMin: the upper offset bound, in cm (AnimToTexture: MinBBox + SizeBBox).' },
      ...BAKE,
    },
    required: [],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'verify_vertex_animation', positionTexture: '/Game/Crowd/VAT_Run_Position', meshPath: '/Game/Crowd/VAT_Run' },
    exampleOutput: { success: true, message: 'Vertex animation checked: problems.', verdict: 'problems', problems: [{ check: 'misaddressed_vertices', count: 812, text: 'Lookups off their texel centres once stored as half floats: turn on Use Full Precision UVs in the mesh\'s build settings.', at: ['vertex 2051 reads texel 2051.31, 0.00'] }], width: 3334, height: 192, frames: 64 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_vertex_animation`, action: 'make_vertex_animation', family: F,
    topics: ['bake vertex animation texture', 'animation to texture', 'vat crowd bake', 'skeletal animation to static mesh', 'gpu crowd animation', 'bake skinned mesh to texture'],
    summary: 'Bake a skeletal mesh (meshPath) playing an animation (animationPath) into a vertex animation: LOD 0 posed and skinned on the CPU every 1/frameRate s (default 30, up to maxFrames), each vertex\'s offset from the bind pose and its normal written to outputPath_Position and outputPath_Normal (16-bit float, unfiltered, unmipped, clamped, never streamed; a frame a row, wrapping onto more rows past 4096 vertices), a static mesh at outputPath (LOD 0 vertex for vertex, one more UV channel holding each vertex\'s texel, full-precision UVs, bounds extended by the motion) and a material outputPath_Material that plays it (FrameRate and Frames parameters; the frame floored, so rows never blend). All made unique and saved; place puts the mesh at location. Answers with verify_vertex_animation\'s checks on what was made, the texture read back and compared with the animation (maxDriftCm). Refused with INVALID_ARGUMENT (a bad path, no render data, more than 16384 rows), ASSET_NOT_FOUND, PIE_ACTIVE or BUILD_FAILED.',
    whenToUse: ['Many copies of an animated character or prop should play cheaply (crowds, foliage, baked destruction) as static meshes, or an AnimToTexture-style bake is wanted without that plugin.'],
    whenNotToUse: ['An existing bake should be checked (verify_vertex_animation).'],
    inputProps: {
      meshPath: STR('The skeletal mesh to bake.'),
      animationPath: STR('The animation sequence it plays.'),
      outputPath: STR('The static mesh\'s path (/Game/...); the textures and material are named from it.'),
      place: { type: 'boolean', description: 'Place the baked mesh in the level (default false).' },
      location: { ...P.location, description: 'Where to place it, [x, y, z] (default the origin).' },
      ...BAKE,
    },
    required: ['meshPath', 'animationPath', 'outputPath'],
    outputProps: { ...CHECKS, materialPath: STR('The playback material.'), frameRate: NUM('Frames a second baked.'), framesBaked: NUM('Frames baked.'), animationFrames: NUM('Frames the whole animation spans at frameRate.'), truncated: { type: 'boolean', description: 'maxFrames cut the animation short: the material loops only its first framesBaked frames.' }, actorName: STR('The placed actor.'), saved: { type: 'boolean', description: 'Every asset was saved.' } },
    outputRequired: ['verdict', 'meshPath'],
    effect: 'write', latency: 'interactive', resources: 'high', editorStates: ['edit'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'make_vertex_animation', meshPath: '/Game/Crowd/SK_Walker', animationPath: '/Game/Crowd/A_Walk', outputPath: '/Game/Crowd/VAT_Walk', frameRate: 30 },
    exampleOutput: { success: true, message: 'Baked SK_Walker playing A_Walk into VAT_Walk: 5210 vertices, 31 frames; ok.', verdict: 'ok', meshPath: '/Game/Crowd/VAT_Walk.VAT_Walk', positionTexture: '/Game/Crowd/VAT_Walk_Position.VAT_Walk_Position', materialPath: '/Game/Crowd/VAT_Walk_Material.VAT_Walk_Material', frames: 31, maxDriftCm: 0.004, saved: true },
  }),
];

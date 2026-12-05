/**
 * Groom records: verify_groom (a groom's strands, and where they sit on the mesh they grow on), make_groom (strands
 * grown on a mesh or one material slot of it, kept out of the mesh) and bind_groom (a binding to an actor's skeletal
 * mesh and a groom component), answered by the EngineWireGroom bridge plugin (plugins/EngineWireGroom/), which lists
 * HairStrands; the EngineWireCharacter pack refuses them while that bridge is off.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'groom';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const ASSET = STR;

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (no_groups, empty_group, degenerate_strands, zero_width, floating_roots, buried_strands, missing_guides), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: kinked_strands, coarse_strands, no_surface; check, count, text, at.'),
  groomPath: STR('The groom asset.'),
  groups: NUM('Hair groups.'),
  strands: NUM('Strands in all groups.'),
  rows: ROWS('One per group: group, strands, guides (imported, or generated from a share of the strands), guideSource, points, avgLengthCm, maxLengthCm, rootWidthMm, tipWidthMm, simulated; with a mesh, checkedOnSurface (up to 5000 strands spread over the group), maxRootGapCm and buried.'),
};

export const GROOM_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_groom`, action: 'verify_groom', family: F,
    topics: ['check groom', 'hair strands floating', 'groom roots off scalp', 'hair clipping into head', 'groom guides missing'],
    summary: 'Check a groom asset\'s strands as it holds them: per group, strands of at least two points and some length (degenerate_strands), with a width (zero_width), not an empty group, and guides where the group is simulated on imported ones (missing_guides). With meshPath (a static or skeletal mesh, optionally one materialSlot of it): each root on the surface within rootToleranceCm (default 1; floating_roots) and strands that end inside the mesh (buried_strands, when more than a tenth of a group). Notes: kinked_strands (turns sharper than 120 degrees pop in the simulation), coarse_strands (under four points a strand), no_surface. One row per group. Refused with GROOM_NOT_BUILT (the EngineWireGroom bridge plugin is off: enable_plugin HairStrands turns it on).',
    whenToUse: ['A groom should be checked before it is bound or simulated: empty or broken strands, roots off the scalp, hair inside the head.'],
    whenNotToUse: ['A groom should be made (make_groom) or put on a character (bind_groom).'],
    inputProps: {
      groomPath: ASSET('The groom asset.'),
      meshPath: ASSET('The static or skeletal mesh the groom grows on, to check roots and buried strands against.'),
      materialSlot: STR('Only this material slot of the mesh (the scalp) for the root check.'),
      rootToleranceCm: { type: 'number', minimum: 0.01, maximum: 100, description: 'How far a root may be from the surface (default 1).' },
    },
    required: ['groomPath'],
    outputProps: CHECKS,
    outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit', 'pie'], plugins: ['HairStrands'],
    exampleInput: { action: 'verify_groom', groomPath: '/Game/Hero/G_Hair', meshPath: '/Game/Hero/SK_Hero', materialSlot: 'Scalp' },
    exampleOutput: { success: true, message: 'G_Hair: 52000 strands in 2 groups; problems.', verdict: 'problems', problems: [{ check: 'floating_roots', count: 1, text: 'Roots off the mesh surface: the hair floats when bound to it.', at: ['Fringe: 312 of 5000 roots checked are off the surface, up to 2.4 cm'] }], groups: 2, strands: 52000 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_groom`, action: 'make_groom', family: F,
    topics: ['make hair', 'grow fur on mesh', 'procedural groom', 'generate hair strands', 'groom from mesh'],
    summary: 'Grow a groom on a static or skeletal mesh (or one materialSlot of it, the scalp): strands (default 2000) rooted uniformly by area, each lengthCm long (default 15, varied by lengthJitter), of pointsPerStrand points, leaving along the surface normal and turning toward straight down by droop (0-1) of the way at the tip, curled by curlRadiusCm and curlTurns, thinning from rootWidthMm to tipWidthMm, and kept out of the mesh (a point that would sink in lies on the surface). One group (groupName), its simulation guides generated from guideShare of the strands; simulate turns the group\'s physics on. The groom is built, checked as verify_groom checks it against the mesh, and saved at groomPath (made unique if taken). Refused with INVALID_ARGUMENT (no mesh, an empty slot, a bad path), BUILD_FAILED or GROOM_NOT_BUILT (the EngineWireGroom bridge plugin is off: enable_plugin HairStrands turns it on).',
    whenToUse: ['A character or creature needs hair or fur and there is no groom to import.', 'A stand-in groom is wanted to test binding, simulation or rendering.'],
    whenNotToUse: ['A groom should be checked (verify_groom) or put on a character (bind_groom).'],
    inputProps: {
      meshPath: ASSET('The static or skeletal mesh to grow on.'),
      groomPath: ASSET('Where to save the groom (/Game/...).'),
      materialSlot: STR('Grow only on this material slot.'),
      strands: { type: 'integer', minimum: 1, maximum: 200000, description: 'How many strands (default 2000).' },
      pointsPerStrand: { type: 'integer', minimum: 2, maximum: 64, description: 'Points per strand (default 8).' },
      lengthCm: { type: 'number', minimum: 0.1, maximum: 500, description: 'Strand length (default 15).' },
      lengthJitter: { type: 'number', minimum: 0, maximum: 0.9, description: 'Each length varies by up to this share (default 0.2).' },
      droop: { type: 'number', minimum: 0, maximum: 1, description: '0 grows straight out, 1 hangs straight down by the tip (default 0.5).' },
      curlRadiusCm: { type: 'number', minimum: 0, maximum: 20, description: 'Curl radius (default 0, straight).' },
      curlTurns: { type: 'number', minimum: 0, maximum: 50, description: 'Curl turns along a strand.' },
      rootWidthMm: { type: 'number', minimum: 0.001, maximum: 10, description: 'Width at the root (default 0.08).' },
      tipWidthMm: { type: 'number', minimum: 0, maximum: 10, description: 'Width at the tip (default 0.02).' },
      guideShare: { type: 'number', minimum: 0.01, maximum: 1, description: 'The share of strands the simulation guides are made from (default 0.1).' },
      simulate: { type: 'boolean', description: 'Turn the group\'s physics on (default false).' },
      groupName: STR('The hair group name (default Hair).'),
      seed: { type: 'integer', description: 'Random seed (default 1): the same seed grows the same strands.' },
      rootToleranceCm: { type: 'number', minimum: 0.01, maximum: 100, description: 'As verify_groom (default 1).' },
    },
    required: ['meshPath', 'groomPath'],
    outputProps: { ...CHECKS, surfaceAreaCm2: NUM('The area the roots were spread over.'), saved: { type: 'boolean', description: 'Saved to disk.' } },
    outputRequired: ['verdict', 'groomPath'],
    effect: 'write', latency: 'interactive', resources: 'high', editorStates: ['edit'], plugins: ['HairStrands'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'make_groom', meshPath: '/Game/Hero/SK_Hero', materialSlot: 'Scalp', groomPath: '/Game/Hero/G_Hair', strands: 20000, lengthCm: 25, droop: 0.9 },
    exampleOutput: { success: true, message: 'Grew 20000 strands on SK_Hero into G_Hair; ok.', verdict: 'ok', groomPath: '/Game/Hero/G_Hair.G_Hair', groups: 1, strands: 20000, saved: true },
  }),
  buildRecord({
    parentTool: T, id: `${T}.bind_groom`, action: 'bind_groom', family: F,
    topics: ['attach hair to character', 'groom binding', 'put groom on skeletal mesh', 'groom component'],
    summary: 'Put a groom on a character in the level: build a binding asset that ties the groom\'s roots to the actor\'s skeletal mesh (bindingPath, default the groom\'s path plus _Binding; interpolationPoints, default 100), so a groom whose roots miss the mesh fails here with BINDING_FAILED rather than at runtime, and give the actor a groom component (componentName, default Groom; reused when there) attached to that mesh, drawing the groom through the binding. The reply gives the roots bound per group. Refused with ASSET_NOT_FOUND, NOT_FOUND (no such actor), INVALID_ARGUMENT (no skeletal mesh on it), PIE_ACTIVE or GROOM_NOT_BUILT (the EngineWireGroom bridge plugin is off: enable_plugin HairStrands turns it on).',
    whenToUse: ['A groom should follow a character\'s skeletal mesh.'],
    whenNotToUse: ['The groom itself should be checked (verify_groom).'],
    inputProps: {
      groomPath: ASSET('The groom asset.'),
      actorName: STR('The actor with the skeletal mesh.'),
      bindingPath: ASSET('Where to save the binding (/Game/...).'),
      componentName: STR('The groom component\'s name (default Groom).'),
      interpolationPoints: { type: 'integer', minimum: 1, maximum: 1000, description: 'Mesh points the binding interpolates from (default 100).' },
    },
    required: ['groomPath', 'actorName'],
    outputProps: {
      bindingPath: STR('The binding asset.'), mesh: STR('The skeletal mesh bound to.'), component: STR('The groom component.'),
      created: { type: 'boolean', description: 'The component was added (false: an existing one was reused).' }, saved: { type: 'boolean', description: 'The binding was saved.' },
      groups: ROWS('Per group: strandRoots, guideRoots, meshLods bound.'),
    },
    outputRequired: ['bindingPath'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'], plugins: ['HairStrands'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'bind_groom', groomPath: '/Game/Hero/G_Hair', actorName: 'Hero' },
    exampleOutput: { success: true, message: 'Bound G_Hair to SK_Hero on Hero.', bindingPath: '/Game/Hero/G_Hair_Binding.G_Hair_Binding', created: true, groups: [{ strandRoots: 20000, guideRoots: 2000, meshLods: 1 }] },
  }),
];

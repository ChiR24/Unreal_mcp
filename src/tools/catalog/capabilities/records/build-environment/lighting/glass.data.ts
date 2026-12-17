/**
 * Glass records (2 actions, lighting family): compile_glass makes a mesh real glass from measured optical data and
 * throws its caustics, traced as photons under the level's sun; audit_glass holds the drawn glass and caustics to the trace.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { int, num, str } from '../../shared/schema-props.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const F = 'lighting';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const TRIPLE = { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 } as const;
const GLASSES = ['bk7', 'fused_silica', 'sf11', 'sapphire', 'diamond', 'water', 'acrylic', 'polycarbonate'];
const VIEW = {
  viewLocation: { ...TRIPLE, description: 'The view the glass is judged from, [x, y, z] cm (default the level viewport\'s); with viewRotation.' },
  viewRotation: { ...TRIPLE, description: 'The view\'s [pitch, yaw, roll] degrees; with viewLocation.' },
  fieldOfView: { type: 'number', minimum: 10, maximum: 150, description: 'Horizontal field of view, degrees (default the viewport\'s, else 90).' },
};
const NAMES = {
  actor: str('The glass: a closed mesh actor in the level, by object path, or by label or name when one actor answers to it (several: ACTOR_AMBIGUOUS, naming their paths).'),
  name: str('The glass\'s name, letters, digits, _ and - (default the actor\'s label), one glass\'s in a level (another actor wearing its MI_Glass_<name>: NAME_TAKEN): its assets are MI_Glass_<name>, T_Caustic_<name> and MI_GlassCaustic_<name>_R/G/B in /Game/EngineWire/Glass/<the level\'s map path>/, its lights <name>_CausticR/G/B.'),
};
const LOOKS_IN = {
  looks: { type: 'boolean', description: 'Judge the glass\'s kept frames with FLIP (default true).' },
  lookNames: { type: 'array', items: { type: 'string' }, description: 'The kept looks to judge instead of the glass\'s own (Glass_<name>).' },
  lookThreshold: { type: 'number', minimum: 0, maximum: 1, description: 'The mean FLIP error a kept look may differ by (default 0.05).' },
};
const AUDIT_IN = {
  minCorrelation: { type: 'number', minimum: 0, maximum: 1, description: 'The least Pearson correlation of the drawn caustic with the traced one over its footprint (default 0.8).' },
  fluxTolerance: { type: 'number', minimum: 0, maximum: 1, description: 'How far each channel\'s drawn caustic flux may be from the traced, as a share of it (default 0.25).' },
  maxShadowLeft: { type: 'number', minimum: 0, maximum: 1, description: 'The most of the sun that may still be drawn where the glass stands between it and a surface (default 0.1).' },
};

export const GLASS_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_glass', action: 'audit_glass', family: F,
    topics: ['check the glass', 'are the caustics right', 'audit caustics', 'glass shadow check', 'refraction check'],
    summary: 'Hold a compiled glass and its caustics to their own numbers and to the drawn frame, writing nothing (the lights it hides to measure are shown again). Rules: material (every slot of the glass is an instance of the shared /Game/EngineWire/Glass/M_Glass, thin translucent, shadow cast as masked), channels (the glass on lighting channel 0 alone, off channels 1 and 2), aim (the three caustic lights shown and lighting the world, and still following the sun: direction within 0.05 degrees, each channel\'s intensity the sun\'s through the atmosphere times the caustic\'s peak share, on channel 1, shadowed; else the sun or glass moved since compile), shade (the parts that shade the glass now, by a 64 x 64 scan of its silhouette across the sun, are off lighting channel 1: its shade is in the trace, and on channel 1 they would shadow the light through the glass a second time; a scan ray that passes 32 surfaces that cast no shadow without reaching the sun is counted in shadeUnresolved, and with any such the rule is judged only when a part on channel 1 is found), shadow (behind the glass at most maxShadowLeft of the sun is drawn: light through glass comes as caustics only; judged on at least 16 pixels behind the glass that the sun lights without it, frame.shadowSamples), caustics and looks. The frame is drawn in linear scene colour at one manual exposure, with the sun\'s specular scale at 0 (the caustic lights carry none, and the sun\'s highlight would read as more sun than a diffuse surface receives), three times: everything, without the caustic lights, and without the sun as well (taken off its lighting channels, so the sky keeps its light). The sun\'s difference calibrates it (per channel the sun emits, the frame\'s value of a white Lambertian surface under the sun over pi, from the sunlit surfaces; a channel it lacks has none predicted); the caustic lights\' difference is held to the traced share at each pixel\'s world point (from depth along its view ray) that sees the sun past everything off channel 1 (the caustic lights are shadowed by what is on their channel, so the share falls on the first surface on channel 1 along the sun; frame.sunHiddenPixels counts the points it does not reach) and lies on a surface on channel 1 (found along the view ray through the collision; frame.offChannelPixels counts the sunlit points the caustic lights do not light) times its base colour and cosine to the sun: Pearson correlation at least minCorrelation and each channel\'s flux within fluxTolerance, over the pixels where either is above 2% of the brightest; a channel with none predicted must draw no more than fluxTolerance of the brightest channel\'s predicted flux (its fluxRatio null). Surfaces seen through the glass, and points whose way to the sun the search cannot follow to an end (frame.unresolvedPixels), are left out. Verdict: fail when a rule fails; pass only when every rule but looks was judged; else inconclusive, with unchecked naming the rules that had nothing to judge (shadow and caustics in an editor that does not render, none in view, an unresolved shade scan). Refused: GLASS_NOT_FOUND, ACTOR_AMBIGUOUS (several actors answer to actor, or several lights carry one caustic channel of the glass), NO_WORLD, PIE_ACTIVE, INVALID_ARGUMENT (a bar outside 0 to 1, a view half given), CAPTURE_FAILED (the frame cannot be drawn, or too little sunlit surface in view to calibrate a channel the sun emits).',
    whenToUse: ['A glass and its caustics should be checked: still aimed at the sun, shadowed, and drawn as traced.'],
    whenNotToUse: ['Making the glass: compile_glass.'],
    inputProps: { ...NAMES, ...VIEW, ...LOOKS_IN, ...AUDIT_IN },
    outputProps: {
      verdict: str('pass, fail or inconclusive.'), failed: int('Rules broken.'),
      unchecked: { type: 'array', items: { type: 'string' }, description: 'With an inconclusive verdict: the rules that had nothing to judge.' },
      shadeUnresolved: int('The shade scan\'s rays that could not be followed to the sun.'), glass: str('The glass actor.'), sun: str('The sun the caustics come from.'), sunIrradiance: { ...TRIPLE, description: 'The sun\'s illuminance on the ground per channel, lux (through the atmosphere, as the renderer shades with it).' },
      peakShare: { ...TRIPLE, description: 'The brightest share of the sun the glass sends anywhere, per channel.' },
      gridCm: num('The side of the caustic grid across the sun, cm.'),
      frame: { ...BOUNDARY, description: '{pixels, sunlitPixels, footprintPixels, underGlassPixels, sunHiddenPixels, offChannelPixels, unresolvedPixels, k (frame value of white under the sun over pi, per channel; 0 for a channel the sun lacks), rendered, predicted, fluxRatio (per channel; null where none is predicted), correlation, shadowSamples, shadowLeft (with at least 16 shadowSamples)}.' },
      shade: { type: 'array', items: { ...BOUNDARY, description: '{actor, share (of the glass\'s silhouette it shades), onCausticChannel (a part of it that shades the glass is on channel 1)}.' }, description: 'What shades the glass now, most first.' },
      rules: { ...BOUNDARY, description: 'material, channels, aim, shade, shadow, caustics and looks, each {checked, failed, detail}.' },
      looks: { ...BOUNDARY, description: 'The kept looks judged.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, detail}.' }, description: 'The rules broken.' },
    },
    required: ['actor'], effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    exampleInput: { action: 'audit_glass', actor: 'Window' },
  }),
  buildRecord({
    id: 'build_environment.compile_glass', action: 'compile_glass', family: F,
    topics: ['glass', 'caustics', 'refraction', 'make it glass', 'light through a window', 'crystal', 'lens', 'water caustics', 'dispersion rainbow', 'transparent material'],
    summary: 'Make a closed mesh actor real glass and throw its caustics under the level\'s sun, then prove it. Optics from measured data: the index by the Sellmeier equation with the glass\'s published coefficients (Schott N-BK7 and N-SF11, Malitson\'s fused silica and sapphire, Peter\'s diamond, Daimon and Masumura\'s water, Sultanova\'s PMMA and polycarbonate) at 630, 532 and 465 nm, so red, green and blue bend apart as in a prism; reflection by the exact unpolarised Fresnel equations with total internal reflection; refraction by Snell; absorption by Beer-Lambert from tint (each channel\'s transmittance through thicknessCm). Caustics by photon tracing: photons stratified over the glass\'s silhouette across the sun, each direction uniform over the sun\'s disc (its light source angle), each stopped by whatever visible shadow-casting surface in the level\'s collision stands between the sun and the glass (the glass\'s shade, reported as shaded and shadedBy and named in the message; a photon whose way to the sun passes 32 surfaces that cast no shadow without an end is left out, reported as unresolved), each traced per channel through the glass\'s triangles (a surface-area-heuristic BVH; the mesh must be closed and wound one way, each shell turned to face out of the solid and a cavity inside one in, so its volume is the solid\'s), split at every surface by Russian roulette on the Fresnel reflectance, attenuated inside, then through the level\'s collision to the surface it lands on (light through the glass reported as transmitted, light its outside reflected as reflected). A landing goes into the caustic only where lights along the sun draw it where it landed: on a face turned to the sun that sees it past the glass and its shade; light reflected back onto faces turned from the sun or onto what shades the glass, or landing under something else, would be drawn on another surface along the sun, so it is left out and reported as undrawn. Landing points projected along the sun onto a plane across it give, by k-nearest-neighbour density estimation on a square grid over their flux from its 1st to 99th percentile on each axis (what lands beyond, light reflected off the glass sprayed thin all around, is left out and reported as outsideGrid), the share of the sun each point receives through the glass, which along the sun is exactly the irradiance ratio on any diffuse surface. The engine draws it with three directional lights (red, green, blue; the sun\'s channel through the atmosphere times each channel\'s peak share) on lighting channel 1, each with a light function reading its channel of the caustic texture (RGBA16F) along the sun, shadowed. The glass gets a thin-translucent instance: refraction the 532 nm index, specular its F0 (/0.08), transmittance Beer-Lambert over its mean chord 4V/S, shadow cast as masked, on lighting channel 0 alone; every surface the caustic lands on is put on channels 0 and 1, and what shades the glass is taken off channel 1 (its shade is in the trace already; on channel 1 it would shadow the light through the glass a second time, reported as offCausticChannel). A light lights and shadows only what shares its channel. Specular from the caustic lights is off (light through glass does not arrive from the sun\'s direction). The engine\'s refraction is one index (green\'s); hardware ray-traced translucency is not used. audit_glass proves it (proof, verdict: pass, fail or inconclusive); with keepLook the frame is kept for FLIP. Every request value is checked before anything is traced or written. The glass\'s assets are written and saved first, in a folder of the level\'s own beside the shared M_Glass, M_GlassCaustic and T_GlassNoCaustic; then the level\'s changes are one undo step (the saved assets are not in it). A refusal after the assets were written (SPAWN_FAILED, SAVE_FAILED, an undo refusal) takes the step back, puts each asset back as it was (saved again where it had a file) and deletes those the call made. Refused: ACTOR_NOT_FOUND, ACTOR_AMBIGUOUS (several actors answer to actor, or several lights carry one caustic channel of the name), NAME_TAKEN (another actor wears the name\'s glass instance), NO_SUN (no directional light lights the level: shown, affecting the world, with some intensity), GLASS_IN_SHADE (the sun reaches no part of the glass; the message names what shades it), TRACE_FAILED (an open or inconsistently wound mesh, nothing with collision below, no landing the lights can draw, or no channel holding neighbours photons on the grid), ASSET_EXISTS (an asset of another kind holds one of the glass\'s paths), UNSAVED_CHANGES (one of the glass\'s assets has unsaved edits), MATERIAL_FAILED, SPAWN_FAILED, SAVE_FAILED, PATH_NOT_PERMITTED (an actor, level or asset it would change is outside the caller\'s paths; outside[] names them), NO_WORLD, PIE_ACTIVE, INVALID_ARGUMENT, UNDO_UNAVAILABLE_NO_TRANSACTION_BUFFER or UNDO_UNAVAILABLE_NON_TRANSACTIONAL_OBJECT (editor undo cannot record the step).',
    whenToUse: ['A mesh should be glass, crystal, water or clear plastic, with the caustics its light throws.'],
    whenNotToUse: ['Sun and sky: compile_lighting_mood.', 'A stylized look: compile_toon_look.'],
    inputProps: {
      ...NAMES,
      glass: { type: 'string', enum: GLASSES, description: 'The glass (default bk7).' },
      tint: { ...TRIPLE, description: 'Each channel\'s transmittance through thicknessCm, above 0 to 1 (default [1, 1, 1], clear).' },
      thicknessCm: { type: 'number', minimum: 0.001, description: 'The thickness tint is measured through, cm, at least 0.001 (default 1).' },
      photons: { type: 'integer', minimum: 1000, maximum: 1000000, description: 'Photons over the glass\'s silhouette, at most 1000000 (default 400000).' },
      texels: { type: 'integer', minimum: 32, maximum: 1024, description: 'The caustic texture\'s side (default 256).' },
      neighbours: { type: 'integer', minimum: 4, maximum: 256, description: 'k of the k-nearest-neighbour density: larger is smoother, smaller sharper (default 24).' },
      keepLook: { type: ['boolean', 'string'], description: 'Keep the frame as a look for audit_glass to judge later: true for Glass_<name>, or a look name.' },
      lookWidth: { type: 'integer', minimum: 64, maximum: 2048, description: 'The kept look\'s width in pixels (default 512; its height follows the view).' },
      lookSource: { type: 'string', enum: ['ldr', 'hdr'], description: 'ldr (default): the final frame as a player sees it, judged with LDR-FLIP; hdr: the scene\'s light before the tone mapper, judged with HDR-FLIP.' },
      ...LOOKS_IN, ...AUDIT_IN, ...PLAY_TEST_IN, ...VIEW,
    },
    outputProps: {
      verdict: str('The proof\'s verdict: pass, fail or inconclusive.'), proof: { ...BOUNDARY, description: 'audit_glass on the compiled glass.' },
      proofError: str('Why the proof could not run (CODE: reason).'),
      caustics: { ...BOUNDARY, description: '{glass, source, indexRgb, indexD, abbe, f0, meanChordCm, photons, onGlass (photons reaching the glass), shaded (photons stopped before it), unresolved (photons whose way to the sun could not be followed), shadedBy ([{actor, photons}], most first), landed (photon-channels landed), landedPhotons (photons landed in a channel at least), lost, transmitted (flux landed through the glass over flux onto it, per channel), reflected (flux landed off its outside, the same way), outsideGrid (of that, landed beyond the grid), undrawn (of that, landed where lights along the sun cannot draw it), peakShare, texels, gridCm, neighbours, seconds, receivers, offCausticChannel (what shades the glass, taken off channel 1)}.' },
      instance: str('The glass instance.'), texture: str('The caustic texture.'),
      lights: { type: 'array', items: { type: 'string' }, description: 'The three caustic lights.' },
      transmittance: { ...TRIPLE, description: 'The instance\'s transmittance colour.' },
      undo: { ...BOUNDARY, description: 'What editor undo takes back (the level\'s changes; the assets are saved before them): {undoable, transactionScope}.' },
      look: { ...BOUNDARY, description: 'With keepLook: {name, kept, path, width, height, settled, residual}.' },
      lookError: str('Why the look could not be kept (CODE: reason).'),
      ...PLAY_TEST_OUT,
    },
    required: ['actor'], effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    exampleInput: { action: 'compile_glass', actor: 'Window', glass: 'bk7' },
  }),
];

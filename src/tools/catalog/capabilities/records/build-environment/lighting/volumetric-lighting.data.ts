/**
 * Volumetric lighting records (2 actions, lighting family): compile_volumetric_lighting makes the air a physical
 * medium, solves the key's light shafts from renders and keeps many shadowed lights within a budget (MegaLights or the
 * least needed shadows off), with Lumen; audit_volumetric_lighting holds the level to those targets.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { bool, int, num, str } from '../../shared/schema-props.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const F = 'lighting';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const MEDIUM = {
  type: 'string', enum: ['haze', 'mist', 'fog', 'smoke', 'dust'],
  description: 'The air: haze (8 km visibility, g 0.70), mist (2 km, 0.75, the default), fog (300 m, 0.85), smoke (150 m, 0.60, albedo 0.5), dust (1 km, 0.65, ochre).',
} as const;
const TRIPLE = { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 } as const;
const VIEW = {
  viewLocation: { ...TRIPLE, description: 'The view measured from, [x, y, z] cm (default the level viewport\'s); with viewRotation.' },
  viewRotation: { ...TRIPLE, description: 'The view\'s [pitch, yaw, roll] degrees; with viewLocation.' },
  fieldOfView: { type: 'number', minimum: 10, maximum: 150, description: 'Horizontal field of view, degrees (default the viewport\'s, else 90).' },
};
const LOOKS_IN = {
  looks: bool('Judge the air\'s kept looks with FLIP (default true).'),
  lookNames: { type: 'array', items: { type: 'string' }, description: 'The kept looks to judge instead of the air\'s own (Volumetric_<medium>).' },
  lookThreshold: { type: 'number', minimum: 0, maximum: 1, description: 'The mean FLIP error a look may differ by (default 0.05).' },
  lookRegionShare: { type: 'number', minimum: 0.0001, maximum: 1, description: 'The share of the frame one area of perceptible difference (FLIP error above 0.5) may cover before a kept look counts as changed, whatever its mean (default 0.005: a small object entering the view fails).' },
};
const KEY = { keyLight: str('The key light by name or label (default the atmosphere sun, else the brightest directional light).') };
const AUDIT_OUT = {
  verdict: str('pass, fail, or inconclusive in an editor that does not render.'), failed: int('Rules broken.'), medium: str('The medium held to.'),
  visibility: num('The fog\'s visibility read back from its density, m.'), anisotropy: num('Its scattering anisotropy.'), shaftShare: num('The key\'s in-scattered share of the frame.'),
  keyLight: str('The key.'),
  lights: { ...BOUNDARY, description: '{points, lightsInView, shadowed, maxOverlap, pointsOverBudget, budget, megaLights}.' },
  rules: { ...BOUNDARY, description: 'medium, shafts, shadows, megalights, lumen and looks, each {checked, failed, detail}.' },
  looks: { ...BOUNDARY, description: 'The looks judged: {judged, changed, unknown, threshold, looks[{name, verdict (same, changed or unknown), mean, actual (the mean FLIP and where the largest difference is, around which actor)}]}.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, detail}.' }, description: 'The rules broken.' },
};

export const VOLUMETRIC_LIGHTING_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_volumetric_lighting', action: 'audit_volumetric_lighting', family: F,
    topics: ['check the volumetric fog', 'god rays too strong', 'too many shadowed lights', 'megalights check', 'is lumen on', 'audit light shafts'],
    summary: 'Hold the level\'s air and lights to their targets, writing nothing: those compile_volumetric_lighting kept on the height fog, or the medium given. Rules: medium (volumetric fog on, its density read back as a visibility within 5% of the target, by Koschmieder\'s V = 3.912 / extinction, and its anisotropy within 0.01), shafts (the key\'s in-scattered share of the frame, from renders with and without its volumetric scattering, within 30% of the target or 0.02), shadows (no surface point in view under more shadowed local lights than the budget, unless MegaLights takes them), megalights (on only where the renderer has hardware ray tracing) and lumen (Lumen global illumination and reflections, with distance fields or hardware ray tracing to trace), looks (the air\'s kept looks, Volumetric_<medium> unless lookNames names others, drawn again and judged with FLIP; unchecked when none is kept or looks is false). Inconclusive in an editor without rendering. Refused: NOT_COMPILED (no targets kept and no medium given), PIE_ACTIVE.',
    whenToUse: ['A level\'s volumetric fog, light shafts, shadow cost of many lights, MegaLights or Lumen setup should be checked.'],
    whenNotToUse: ['Setting them up: compile_volumetric_lighting.', 'Exposure and time of day: audit_lighting_mood.'],
    inputProps: { medium: MEDIUM, ...KEY, ...LOOKS_IN, ...VIEW },
    outputProps: AUDIT_OUT,
    required: [], effect: 'read', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'audit_volumetric_lighting' },
  }),
  buildRecord({
    id: 'build_environment.compile_volumetric_lighting', action: 'compile_volumetric_lighting', family: F,
    topics: ['god rays', 'light shafts', 'volumetric fog', 'foggy atmosphere', 'dusty air', 'smoky room', 'many lights with shadows', 'megalights', 'too many shadow casting lights'],
    summary: 'Make the level\'s air a physical medium, with light shafts and many lights kept affordable, measured from renders, and prove it. The height fog (made if missing) gets volumetric fog of the medium\'s visibility (its density from Koschmieder\'s V = 3.912 / extinction, as the engine reads a density), Henyey-Greenstein anisotropy, albedo and the height over which it halves; the key light casts volumetric shadows. Every surface point in view (from the view\'s depth) counts the shadowed, non-static local lights whose reach covers it (radius, spot cone, rect front); where more than shadowBudget overlap, MegaLights takes them if the renderer has hardware ray tracing (megaLights auto), else the shadows the frame needs least are turned off greedily (a light\'s light on the points it reaches against the over-budget points it relieves) until no point is over. Lumen is made the unbound volume\'s global illumination and reflections (lumen). The key\'s volumetric scattering intensity is then solved, from renders with and without it, until its in-scattered share of the frame is shaftShare. The targets are kept on the fog; audit_volumetric_lighting proves the result (proof, verdict). With keepLook the frame as now lit is drawn settled and kept as a look (Volumetric_<medium>, or the name given) that later audits judge with FLIP; with keepPlayTest as well, it is kept as a Play test of the level too, the running game drawing that view as kept (pose looksLike). One undo step. Refused: NO_RENDERER (an editor without rendering), KEY_NOT_FOUND, PIE_ACTIVE, INVALID_ARGUMENT.',
    whenToUse: ['A level should have fog, haze, smoke or dust in the air with light shafts, or has many shadow-casting lights to keep affordable, or should use Lumen or MegaLights.'],
    whenNotToUse: ['Only turning volumetric fog on or off: configure_lighting setting volumetric_fog.', 'The sun\'s time of day: compile_lighting_mood.'],
    inputProps: {
      medium: MEDIUM,
      visibility: { type: 'number', minimum: 1, maximum: 100000, description: 'Meteorological visibility, m (default the medium\'s).' },
      anisotropy: { type: 'number', minimum: -0.95, maximum: 0.95, description: 'Henyey-Greenstein g: 0 scatters evenly, towards 1 forward, into shafts seen looking towards the light (default the medium\'s).' },
      albedo: { ...TRIPLE, description: 'The particles\' scattering albedo [r, g, b], each 0 to 1 (default the medium\'s).' },
      halfHeight: { type: 'number', minimum: 0.5, maximum: 10000, description: 'Metres over which the medium\'s density halves going up (default the medium\'s).' },
      shaftShare: { type: 'number', minimum: 0, maximum: 0.6, description: 'The key\'s in-scattered share of the frame\'s light (default the medium\'s: haze 0.06, fog 0.25).' },
      ...KEY,
      shadowBudget: { type: 'integer', minimum: 1, maximum: 64, description: 'Most shadowed local lights over any surface point in view (default 4).' },
      megaLights: { type: 'string', enum: ['auto', 'on', 'off'], description: 'auto (default): MegaLights when over budget and the renderer has hardware ray tracing; on; off (shadows culled instead).' },
      lumen: bool('Make Lumen the volume\'s global illumination and reflections (default true).'),
      solveShafts: bool('Solve the key\'s volumetric scattering from renders (default true).'),
      keepLook: { type: ['boolean', 'string'], description: 'Keep the frame as now lit as a look for audit_volumetric_lighting to judge later: true for Volumetric_<medium>, or a look name (letters, digits, _ and -). Replaces a look of that name.' },
      lookWidth: { type: 'integer', minimum: 64, maximum: 2048, description: 'The kept look\'s width in pixels (default 512; its height follows the view).' },
      lookSource: { type: 'string', enum: ['ldr', 'hdr'], description: 'ldr (default): the final frame as a player sees it, judged with LDR-FLIP; hdr: the scene\'s light before the tone mapper, judged with HDR-FLIP.' },
      ...PLAY_TEST_IN,
      ...VIEW,
    },
    outputProps: {
      verdict: str('The proof\'s verdict.'), proof: { ...BOUNDARY, description: 'audit_volumetric_lighting on the lit level.' },
      medium: str('The medium.'), visibility: num('Its visibility, m.'), fogDensity: num('The fog density written.'), fogHeightFalloff: num('The falloff written.'),
      anisotropy: num('The anisotropy written.'), keyLight: str('The key.'), volumetricScattering: num('The key\'s volumetric scattering intensity solved.'),
      shaftShare: num('The share measured after solving.'), maxOverlapBefore: int('Most shadowed lights over a point before.'), maxOverlap: int('After.'),
      shadowsOff: { type: 'array', items: { type: 'string' }, description: 'Lights whose shadows were turned off.' },
      megaLights: bool('Whether MegaLights was turned on.'),
      made: { type: 'array', items: { type: 'string' }, description: 'Actors made (the fog, the volume).' },
      notes: { type: 'array', items: { type: 'string' }, description: 'What could not be solved, and why.' },
      undo: { ...BOUNDARY, description: 'What editor undo takes back: {undoable, transactionScope}.' },
      look: { ...BOUNDARY, description: 'With keepLook: {name, kept, path, width, height, settled, notSettledWhy (when the wait for pipelines to precache ran out), residual (the mean FLIP of two captures of the unchanged level, the floor later judgements read against)}, or {name, kept false, why} in an editor without rendering.' },
      lookError: str('Why the look could not be kept (CODE: reason).'),
      ...PLAY_TEST_OUT,
    },
    required: [], effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'compile_volumetric_lighting', medium: 'fog', shaftShare: 0.2, shadowBudget: 4 },
  }),
];

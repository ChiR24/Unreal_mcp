/**
 * Toon look records (2 actions, lighting family): compile_toon_look draws a level as cel animation through one
 * post-process material, its light bands and outline thresholds solved from the view itself, and proves it with
 * audit_toon_look, which holds the drawn look to ground truth its shader does not make.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { bool, int, num, str } from '../../shared/schema-props.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const F = 'lighting';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const TRIPLE = { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 } as const;
const VIEW = {
  viewLocation: { ...TRIPLE, description: 'The view the look is solved and judged from, [x, y, z] cm (default the level viewport\'s); with viewRotation.' },
  viewRotation: { ...TRIPLE, description: 'The view\'s [pitch, yaw, roll] degrees; with viewLocation.' },
  fieldOfView: { type: 'number', minimum: 10, maximum: 150, description: 'Horizontal field of view, degrees (default the viewport\'s, else 90); given, it is used with the viewport\'s pose too.' },
};
const LOOKS_IN = {
  looks: bool('Judge the look\'s kept frames with FLIP (default true).'),
  lookNames: { type: 'array', items: { type: 'string' }, description: 'The kept looks to judge instead of the toon look\'s own (Toon_<name>).' },
  lookThreshold: { type: 'number', minimum: 0.0001, maximum: 1, description: 'The mean FLIP error a kept look may differ by, 0.0001 to 1 (default 0.05).' },
  lookRegionShare: { type: 'number', minimum: 0.0001, maximum: 1, description: 'The share of the frame one area of perceptible difference may cover before a kept look counts as changed (default 0.005).' },
};
const AUDIT_OUT = {
  verdict: str('pass, fail, or inconclusive in an editor without rendering.'), failed: int('Rules broken.'),
  instance: str('The look\'s material instance.'), volume: str('The volume that draws it.'),
  look: { ...BOUNDARY, description: 'The look\'s numbers: {bands, thresholds, levels (stops of light), softness, outlineWidth, depthThreshold, normalThreshold}.' },
  bands: { type: 'array', items: { ...BOUNDARY, description: '{share, level, measured (false where even without the look the frame moves under a tenth of a stop per stop of light), follows (the share of the light\'s variation the band still passes: slope over slopeWithoutLook; about 0 is flat), slope (stops of log2 final/base per stop of light received, regressed within each albedo), slopeWithoutLook}.' }, description: 'Each band as drawn.' },
  exposureStops: num('How far the look moves the frame\'s log-average luminance (the outline left out), stops.'),
  sNoise: num('How far the light received moves from one frame to the next by the renderer\'s noise alone (standard deviation, stops): pixels within three of it of a threshold count as the band\'s edge.'),
  outline: { ...BOUNDARY, description: '{silhouettePixels, drawnPixels, recall, precision, width}: the drawn outline against the true contours.' },
  rules: { ...BOUNDARY, description: 'material, bands, flatness, exposure, outlines and looks, each {checked, failed, detail}.' },
  looks: { ...BOUNDARY, description: 'The kept looks judged: {judged, changed, unknown, threshold, looks[{name, verdict, mean, actual}]}.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, detail}.' }, description: 'The rules broken.' },
  why: str('Why nothing was drawn (an editor without rendering, or the look\'s material missing or from another build: compile_toon_look brings it up to date).'),
};

export const TOON_LOOK_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_toon_look', action: 'audit_toon_look', family: F,
    topics: ['check the toon shading', 'are the cel bands flat', 'outline check', 'audit the cartoon look', 'stylized rendering check'],
    summary: 'Draw the level\'s toon look from the view and hold it to its own numbers and to ground truth its shader does not make, writing nothing (what it switches to measure is put back). Ground truth: each actor that may show in the view is drawn into custom depth with a stencil of its own (a stencil holds 255; with more actors in view a second pass draws a second digit, so up to 65025 are told apart, and past that the outlines rule is not judged), so the true silhouettes are where the stencil changes and the nearer side lies in front; self-occlusions where 1/z bulges against both neighbours; folds where two normals of one actor turn more than creaseDegrees. The drawn outline is observed, not taken from the shader: the pixels black in a frame with the outline painted black and white in one with it painted white (no bloom or vignette). Rules: material (the look\'s instance on an unbound volume, compiled), bands (every band holds at least minBandShare of the lit surface), flatness (inside each band, away from its edges (the softness, or three times the frame\'s noise in the light) and from what the tone curve clips, the regression slope, within each albedo, of log2 of the look\'s paint (the frame drawn without bloom, flares, grain, vignette or local exposure, which come after it) over the base colour on the light received, over the same slope without the look, is at most flatness either way: the band passes at most that share of the light\'s variation), exposure (the frame\'s log-average luminance, the outline\'s ink left out, within a quarter stop of the same frame without the look), outlines (recall of the true silhouettes at least minRecall, the share of the drawn outline on a true contour at least minPrecision, and its width within a pixel or half the asked width) and looks (kept looks judged again with FLIP). Needs an editor that renders: without one the verdict is inconclusive. Refused: TOON_LOOK_NOT_FOUND, NO_WORLD, PIE_ACTIVE, INVALID_ARGUMENT, CAPTURE_FAILED, PATH_NOT_PERMITTED (the level, the look\'s volume, its instance or shared materials, or an actor in view is outside the caller\'s paths; outside[] names them).',
    whenToUse: ['A toon or cel-shaded look should be checked: banding, outlines, exposure, or that it still renders as kept.'],
    whenNotToUse: ['Making the look: compile_toon_look.', 'Exposure and contrast of a realistic lighting mood: audit_lighting_mood.'],
    inputProps: {
      ...VIEW, ...LOOKS_IN,
      minBandShare: { type: 'number', minimum: 0, maximum: 0.5, description: 'The least share of the lit surface each band must hold (default 0.01).' },
      flatness: { type: 'number', minimum: 0, maximum: 1, description: 'The most a band may still follow the light: the share of the light\'s variation it passes, its regression slope of log2(final / base) on the light within each albedo, over the same slope without the look (default 0.3).' },
      minRecall: { type: 'number', minimum: 0, maximum: 1, description: 'The share of true silhouette pixels the outline must reach within a pixel (default 0.9).' },
      minPrecision: { type: 'number', minimum: 0, maximum: 1, description: 'The share of drawn outline pixels that must lie on a true contour (default 0.8).' },
      creaseDegrees: { type: 'number', minimum: 1, maximum: 179, description: 'How far two normals of one actor must turn to count as a fold (default 40).' },
    },
    outputProps: AUDIT_OUT,
    required: [], effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    exampleInput: { action: 'audit_toon_look' },
  }),
  buildRecord({
    id: 'build_environment.compile_toon_look', action: 'compile_toon_look', family: F,
    topics: ['toon shading', 'cel shading', 'cartoon look', 'anime style rendering', 'outline shader', 'stylized NPR look', 'make the level look hand drawn', 'ink outlines'],
    summary: 'Draw the level as cel animation through one post-process material on an unbound volume (the volume tagged MCP_ToonLook, else the level\'s first unbound post-process volume, which is tagged, else one made; where the engine has local exposure, it is kept neutral on that volume), its numbers solved from the view, and prove it. The view is first drawn through a probe that writes what the look\'s shader reads: for each surface pixel the light it receives, s = log2 of the lit frame\'s luminance over its base colour\'s (pre-exposure taken out), and two edge terms. The bands are the Lloyd-Max quantiser of the frame\'s own s (thresholds at the midpoints of the levels, each level the mean of its cell, iterated to a fixed point): the least squared error in stops for that many bands, and the frame\'s mean light kept in the hard bands (the softened edges move the drawn mean a little, which the proof\'s exposure rule measures on the frame drawn). A band left empty (repeated light values) takes the upper part of the band holding two distinct values with the most error; with fewer distinct values than bands, some stay empty (bands.distinct). The probe is drawn through the look\'s volume switched on and unbound while it reads, whatever the volume\'s own state. Each band is painted flat, as a cel is: a pixel\'s base colour lit by its band\'s light colour (the mean colour, at unit luminance, of the light the band\'s pixels received; a black base colour, such as an emissive surface\'s, is painted in that light colour) at the band\'s level, softened over softness stops at each threshold, so inside a band the frame depends on the albedo alone. Outlines: the depth term is the second difference of 1/z over the outline width, which is exactly zero on any plane, drawn on the nearer side of a jump; the normal term is 1 minus the least cosine to the neighbouring normals. The depth threshold is Otsu\'s for its term\'s histogram in log space, the normal threshold 1 - cos(creaseDegrees), the fold the audit\'s ground truth also uses (small steps of the stored normals at seams stay unoutlined); either can be given. The two shared materials (M_ToonLook, M_ToonProbe under /Game/EngineWire/Toon) compile once; the look is kept as MI_Toon_<name>, saved. audit_toon_look proves it (proof, verdict). With keepLook the toon frame is kept as a look (Toon_<name>, or the name given) for later audits to judge with FLIP; with keepPlayTest as well, as a Play test of the level. One undo step for the volume, which holds one toon look: a look of another name on it is taken off. A refusal once the step has begun (SPAWN_FAILED, CAPTURE_FAILED, SAVE_FAILED) takes it back. Refused: NO_RENDERER (an editor without rendering), MATERIAL_FAILED, CAPTURE_FAILED (the view shows only sky), SPAWN_FAILED, SAVE_FAILED, PATH_NOT_PERMITTED (the level, volume, a look asset or an actor in view, which the proof draws with a stencil, is outside the caller\'s paths; outside[] names them), ASSET_EXISTS (MI_Toon_<name> holds something other than a toon look\'s instance: nothing is written), NO_WORLD, PIE_ACTIVE, INVALID_ARGUMENT, UNDO_UNAVAILABLE_NO_TRANSACTION_BUFFER or UNDO_UNAVAILABLE_NON_TRANSACTIONAL_OBJECT (editor undo cannot record the step).',
    whenToUse: ['A level should look toon or cel shaded, anime or comic styled, with flat light bands and ink outlines.'],
    whenNotToUse: ['A realistic time of day: compile_lighting_mood.', 'One post-process value: configure_post_process.'],
    inputProps: {
      bands: { type: 'integer', minimum: 1, maximum: 6, description: 'Light bands (default 3).' },
      softness: { type: 'number', minimum: 0, maximum: 1, description: 'Stops across each band edge (default 0.08: crisp).' },
      outlineWidth: { type: 'number', minimum: 0, maximum: 8, description: 'Outline width, pixels (default 2; 0 for none).' },
      outlineColor: { type: 'array', items: { type: 'number', minimum: 0 }, minItems: 3, maxItems: 3, description: 'Outline colour [r, g, b], linear, each 0 or more, in the frame\'s exposed units (0.18 is middle grey; default near black).' },
      depthEdges: bool('Outline silhouettes and depth folds (default true).'),
      normalEdges: bool('Outline creases where the normal turns (default true).'),
      depthThreshold: { type: 'number', minimum: 0, description: 'The depth term\'s threshold instead of Otsu\'s.' },
      normalThreshold: { type: 'number', minimum: 0, maximum: 2, description: 'The normal term\'s threshold (1 - cosine) instead of the fold\'s.' },
      creaseDegrees: { type: 'number', minimum: 1, maximum: 179, description: 'How far two normals must turn to be outlined as a fold (default 40, as the audit\'s ground truth): the normal threshold is 1 - cos of it.' },
      name: str('The look\'s name, letters, digits, _ and - (default Toon): its instance is MI_Toon_<name>, its kept look Toon_<name>.'),
      keepLook: { type: ['boolean', 'string'], description: 'Keep the toon frame as a look for audit_toon_look to judge later: true for Toon_<name>, or a look name.' },
      lookWidth: { type: 'integer', minimum: 64, maximum: 2048, description: 'The kept look\'s width in pixels (default 512).' },
      lookSource: { type: 'string', enum: ['ldr', 'hdr'], description: 'ldr (default): the final frame, judged with LDR-FLIP; hdr: the scene light before the tone mapper.' },
      ...PLAY_TEST_IN,
      ...VIEW,
    },
    outputProps: {
      verdict: str('The proof\'s verdict.'), proof: { ...BOUNDARY, description: 'audit_toon_look on the drawn look.' },
      proofError: str('Why the proof could not run (CODE: reason).'),
      bands: { ...BOUNDARY, description: 'The quantiser: {thresholds, levels (stops), shares, tints (each band\'s light colour [r, g, b], unit luminance), distortion (mean squared error, stops squared), meanIn, meanOut (the hard bands\' mean: each pixel at its band\'s level, before the soft edges), iterations, pixels, distinct (distinct light values: with fewer than bands, some bands stay empty)}.' },
      edges: { ...BOUNDARY, description: '{depthThreshold, normalThreshold, depthFromOtsu, normalFromCrease, creaseDegrees, width}.' },
      instance: str('The material instance kept.'), material: str('The shared look material.'), volume: str('The volume that draws it.'), volumeMade: bool('Whether the volume was made.'),
      undo: { ...BOUNDARY, description: 'What editor undo takes back (the volume and the instance; the instance\'s file keeps the look, saved by the call): {undoable, transactionScope}.' },
      look: { ...BOUNDARY, description: 'With keepLook: {name, kept, path, width, height, settled, residual}.' },
      lookError: str('Why the look could not be kept (CODE: reason).'),
      ...PLAY_TEST_OUT,
    },
    required: [], effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    exampleInput: { action: 'compile_toon_look', bands: 3, outlineWidth: 2 },
  }),
];

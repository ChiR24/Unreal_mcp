/**
 * Lighting mood records (2 actions, lighting family): compile_lighting_mood lights a level as a time of day at a place
 * by physical light, with the exposure and the lighting ratio measured from renders, and proves it with
 * audit_lighting_mood, which holds the rendered frame to its mood.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { bool, int, num, str } from '../../shared/schema-props.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const F = 'lighting';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const MOOD = {
  type: 'string', enum: ['dawn', 'morning', 'noon', 'afternoon', 'golden_hour', 'dusk', 'blue_hour', 'night', 'overcast'],
  description: 'The mood: the sun\'s height (golden_hour 6 degrees up and setting, blue_hour 5 below, dawn 2 up and rising, night its lowest point), the frame\'s key and the lighting ratio.',
} as const;
const TRIPLE = { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 } as const;
const VIEW = {
  viewLocation: { ...TRIPLE, description: 'The view measured from, [x, y, z] cm (default the level viewport\'s); with viewRotation.' },
  viewRotation: { ...TRIPLE, description: 'The view\'s [pitch, yaw, roll] degrees; with viewLocation.' },
  fieldOfView: { type: 'number', minimum: 10, maximum: 150, description: 'Horizontal field of view, degrees (default the viewport\'s, else 90).' },
};
const AUDIT_OUT = {
  verdict: str('pass, fail, or inconclusive when the frame could not be rendered (an editor without rendering).'), failed: int('Rules broken.'),
  mood: str('The mood held to.'), sunElevation: num('The sun\'s height, degrees.'),
  measured: { ...BOUNDARY, description: '{logAverage, stopsFromKey, clipped, crushed, skyShare, skyStopsFromKey, ratio, litShare, keyCct, fillCct}.' },
  targets: { ...BOUNDARY, description: '{exposureKey, lightingRatio, elevationLo, elevationHi, warm}.' },
  rules: { ...BOUNDARY, description: 'rig, sun, exposure, ratio, clipping, shadows, warmth and looks, each {checked, failed, detail}.' },
  looks: { ...BOUNDARY, description: 'The looks judged: {judged, changed, unknown, threshold, looks[{name, verdict (same, changed or unknown), mean, actual (the mean FLIP and where the largest difference is, around which actor)}]}.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, detail}.' }, description: 'The rules broken.' },
};

export const LIGHTING_MOOD_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_lighting_mood', action: 'audit_lighting_mood', family: F,
    topics: ['check the lighting mood', 'is the scene exposed right', 'lighting ratio', 'blown out highlights', 'crushed shadows', 'audit time of day lighting'],
    summary: 'Render the level from the view and hold the frame to its lighting mood, writing nothing: the mood compile_lighting_mood kept on the exposure volume, or the mood given. Rules: rig (one sun on atmosphere light 0 and one moon on 1, no other atmosphere light, a real-time captured Sky Light, an unbound volume with manual exposure), sun (its height in the mood\'s band), exposure (the log-average luminance of the final frame, drawn at 1280x720 as a game window shows it, within a third of a stop of the key, 0.18 times 2^exposureKey), ratio (the median per pixel of key plus fill over fill, from a render lit by the key alone and one by the Sky Light alone, within a quarter of the mood\'s; checked when a key light is up and lights 2% of the frame), clipping (at most 1% of the surfaces in view with a colour channel at its top: a sky blown out round the sun is no fault; where more do, the actors that draw most of them are named, with the material where an actor draws with one), shadows (at most 5% of them crushed to black, 20% at night), warmth (in a warm mood the key at least 500 K warmer than the fill), sky (with the sun up and at least 2% of the frame sky, the darker fifth of the sky in view at most 2 stops under the key: a day sky drawn darker reads as night, and bright clouds do not hide it; the actors that draw a sky material over the Sky Atmosphere, such as a painted dome, are named) and looks (visual regressions: the look compile_lighting_mood kept for the mood, Mood_<mood>, or the looks in lookNames, drawn again settled and judged with FLIP; failed when its mean error is over lookThreshold, default 0.05; unchecked when none is kept). Needs an editor that renders: without one the frame rules are unchecked and the verdict inconclusive. Refused: MOOD_NOT_FOUND (no mood kept and none given), PIE_ACTIVE.',
    whenToUse: ['A level\'s lighting should be checked for exposure, contrast, clipped highlights, crushed shadows or a sun at the wrong height for its time of day.'],
    whenNotToUse: ['Lighting the level: compile_lighting_mood.', 'A day-night sequence: audit_weather_cycle.'],
    inputProps: {
      mood: MOOD, ...VIEW,
      looks: bool('Judge the mood\'s kept looks with FLIP (default true).'),
      lookNames: { type: 'array', items: { type: 'string' }, description: 'The kept looks to judge instead of the mood\'s own (Mood_<mood>).' },
      lookThreshold: { type: 'number', minimum: 0, maximum: 1, description: 'The mean FLIP error a look may differ by (default 0.05).' },
      lookRegionShare: { type: 'number', minimum: 0.0001, maximum: 1, description: 'The share of the frame one area of perceptible difference (FLIP error above 0.5) may cover before a kept look counts as changed, whatever its mean (default 0.005: a small object entering the view fails).' },
    },
    outputProps: AUDIT_OUT,
    required: [], effect: 'read', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'audit_lighting_mood' },
  }),
  buildRecord({
    id: 'build_environment.compile_lighting_mood', action: 'compile_lighting_mood', family: F,
    topics: ['golden hour', 'make it look like sunset', 'blue hour', 'night lighting with the moon', 'time of day lighting', 'set the sun for a place and date', 'overcast lighting', 'make the level look like dawn', 'cinematic exposure'],
    summary: 'Light the level as a mood or a time of day at a place, by physical light, measured from renders, and prove it. The hour is solved for the mood\'s sun height (golden_hour is the sun 6 degrees up and setting; noon its highest, night its lowest), or taken from hour; the sun is put where it is then by the NOAA solar position algorithm (refraction included) for latitude, longitude, date and utcOffset, north along northYaw, and the moon by the low-precision lunar theory with its phase and the illuminance of that phase. The rig is found by its tags, else by kind, and made where missing: the sun (a movable directional light of 120000 lux outside the atmosphere, none once it is 18 degrees down, atmosphere light 0), the moon (atmosphere light 1, 4100 K), a Sky Atmosphere, a real-time captured Sky Light, a height fog of density haze, and an unbound post-process volume. Then, rendered from the view: the Sky Light is scaled until the lighting ratio (key plus fill over fill per lit pixel) is the mood\'s, past four times its own brightness the key dimmed instead; and the manual exposure bias is solved until the log-average luminance of the final frame sits at the mood\'s key; where more than 1% of the surfaces in view then clip (a colour channel at its top), it is lowered in tenths of a stop, within the third of a stop the audit allows round the key, to the brightest exposure that clips no more (a note says so, or that none in that band does). The targets are kept on the volume, and audit_lighting_mood proves the result (proof, verdict). With keepLook the lit frame is drawn settled and kept as a look (Mood_<mood>, or the name given) that later audits judge with FLIP as a visual regression check; with keepPlayTest as well, it is kept as a Play test of the level too, the running game drawing that view as kept (pose looksLike). One undo step. Refused: MOOD_UNREACHABLE (the sun never stands that high that day there), NO_RENDERER (an editor without rendering, unless solveExposure and solveRatio are false), PIE_ACTIVE, INVALID_ARGUMENT.',
    whenToUse: ['A level should look like a time of day (dawn, golden hour, dusk, blue hour, night, overcast) or the sky of a real place and date, correctly exposed.'],
    whenNotToUse: ['A sun that moves through a day: compile_weather_cycle.', 'One light or one post-process value: create_light or configure_post_process.'],
    inputProps: {
      mood: MOOD,
      hour: { type: 'number', minimum: 0, maximum: 24, description: 'The local hour instead of the mood\'s (14.5 is 14:30); without mood the mood is the one whose band holds that sun.' },
      date: str('The day, YYYY-MM-DD, 1900 to 2100 (default 2026-06-21).'),
      latitude: { type: 'number', minimum: -90, maximum: 90, description: 'Degrees, north positive (default 45).' },
      longitude: { type: 'number', minimum: -180, maximum: 180, description: 'Degrees, east positive (default 0).' },
      utcOffset: { type: 'number', minimum: -14, maximum: 14, description: 'Hours the local clock is ahead of UTC (default longitude / 15, rounded).' },
      northYaw: num('The level\'s yaw of north, degrees (default 0: north along +X).'),
      exposureKey: { type: 'number', minimum: -4, maximum: 4, description: 'Stops above middle grey for the frame\'s log-average (default the mood\'s: night -2, noon 0).' },
      lightingRatio: { type: 'number', minimum: 1, maximum: 32, description: 'Key plus fill over fill (default the mood\'s: noon 7, overcast 1.5).' },
      haze: { type: 'number', minimum: 0, maximum: 0.5, description: 'The height fog\'s density (default the mood\'s).' },
      solveExposure: bool('Solve the manual exposure from renders (default true).'),
      solveRatio: bool('Scale the Sky Light to the lighting ratio from renders (default true).'),
      keepLook: { type: ['boolean', 'string'], description: 'Keep the lit frame as a look for audit_lighting_mood to judge later: true for Mood_<mood>, or a look name (letters, digits, _ and -). Replaces a look of that name.' },
      lookWidth: { type: 'integer', minimum: 64, maximum: 2048, description: 'The kept look\'s width in pixels (default 512; its height follows the view).' },
      lookSource: { type: 'string', enum: ['ldr', 'hdr'], description: 'ldr (default): the final frame as a player sees it, judged with LDR-FLIP; hdr: the scene\'s light before the tone mapper, judged with HDR-FLIP.' },
      ...PLAY_TEST_IN,
      ...VIEW,
    },
    outputProps: {
      verdict: str('The proof\'s verdict.'), proof: { ...BOUNDARY, description: 'audit_lighting_mood on the lit level.' },
      mood: str('The mood lit.'), date: str('The day.'), hour: num('The local hour.'), time: str('The local time, HH:MM.'), dayOffset: num('Only when the moment solved falls on the day before (-1) or after (1) the date given (a mood solved past midnight).'), utcOffset: num('Hours ahead of UTC.'),
      sun: { ...BOUNDARY, description: '{elevation, azimuth, lux}: the sun then.' },
      moon: { ...BOUNDARY, description: '{elevation, azimuth, lux, lit}: the moon then, lit the share of its disc lit.' },
      forwardShading: str('Which light ranks first for translucency, water and volumetric fog (sun while it is up, else moon): its Forward Shading Priority is 1 and the other\'s 0, so the renderer never has two equal lights to choose between. Absent on engines without that setting.'),
      skyLightIntensity: num('The Sky Light\'s intensity after the ratio was solved.'), exposureBias: num('The manual exposure bias solved, stops.'),
      renders: int('Frames rendered to measure.'),
      made: { type: 'array', items: { type: 'string' }, description: 'Rig actors made.' },
      notes: { type: 'array', items: { type: 'string' }, description: 'What could not be solved, and why.' },
      undo: { ...BOUNDARY, description: 'What editor undo takes back: {undoable, transactionScope}.' },
      look: { ...BOUNDARY, description: 'With keepLook: {name, kept, path, width, height, settled, notSettledWhy (when the wait for pipelines to precache ran out), residual (the mean FLIP of two captures of the unchanged level, the floor later judgements read against)}, or {name, kept false, why} in an editor without rendering.' },
      lookError: str('Why the look could not be kept (CODE: reason).'),
      ...PLAY_TEST_OUT,
    },
    required: [], effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'compile_lighting_mood', mood: 'golden_hour', latitude: 48.86, longitude: 2.35, date: '2026-09-01', utcOffset: 2 },
  }),
];

/**
 * Weather cycle records (2 actions, weather family): compile_weather_cycle keys a day of sun and weather onto a looping
 * level sequence, and proves it with audit_weather_cycle, which judges any day-cycle sequence as it stands.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { bool, int, num, str } from '../shared/schema-props.js';

const F = 'weather';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const STATE = { type: 'string', enum: ['clear', 'overcast', 'rain', 'storm', 'fog', 'snow'] } as const;
const SUN = {
  latitude: { type: 'number', minimum: -89, maximum: 89, description: 'Latitude in degrees, north positive (default 45).' },
  dayOfYear: { type: 'integer', minimum: 1, maximum: 365, description: 'Day of the year, 1 = 1 January (default 172, midsummer in the north).' },
};
const AUDIT_OUT = {
  verdict: str('pass, fail or inconclusive (no sun turn keyed).'), failed: int('Rules broken.'),
  samples: int('Times sampled.'), channels: int('Channels judged.'),
  states: { type: 'array', items: { type: 'string' }, description: 'The marked weather segments, in order.' },
  rules: { ...BOUNDARY, description: 'resolves, sun_path, night, continuous, loop and precipitation, each {checked, failed}.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
};

export const WEATHER_CYCLE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_weather_cycle', action: 'audit_weather_cycle', family: F,
    topics: ['check a day night cycle', 'audit time of day sequence', 'sun at night', 'day cycle pops', 'weather sequence seam'],
    summary: 'Judge a day-cycle level sequence, writing nothing: it is sampled across its playback range (samples, default 97). Rules: resolves (each binding finds its actor or component in the level, and no keyed path steps into an object, which play would write over that pointer), sun_path (when latitude is given: the sun\'s turn stands within 1 degree of elevation and 2 of azimuth of the solar position for latitude and dayOfYear, the sequence spanning one day from midnight), night (no direct sun while it is below the horizon, some while it is above), continuous (no channel jumps: a step that stays as large however finely its interval is halved), loop (every channel ends where it starts, so the day loops without a seam) and precipitation (in each segment marked weather:<state> the rain and snow emitters compile_weather_cycle tagged are shown as the state asks). Verdict pass, fail, or inconclusive when no sun turn is keyed.',
    whenToUse: ['A time-of-day or weather sequence should be checked for a sun that lights at night, pops, a seam at the loop or rain in clear weather.'],
    whenNotToUse: ['Making the cycle: compile_weather_cycle.', 'General sequence checks: manage_sequence.'],
    inputProps: { sequencePath: str('The level sequence.'), ...SUN, samples: { type: 'integer', minimum: 25, maximum: 1000, description: 'Times sampled across the day (default 97).' } },
    outputProps: AUDIT_OUT,
    required: ['sequencePath'], effect: 'read', latency: 'interactive', resources: 'low',
    exampleInput: { action: 'audit_weather_cycle', sequencePath: '/Game/Weather/LS_Day', latitude: 45, dayOfYear: 172 },
  }),
  buildRecord({
    id: 'build_environment.compile_weather_cycle', action: 'compile_weather_cycle', family: F,
    topics: ['day night cycle', 'dynamic weather', 'time of day animation', 'weather system that changes', 'sun moves across the sky', 'rain then clear', 'animated sky'],
    summary: 'Make a day of dynamic weather that plays looping in game, and prove it. The sun follows the solar position for latitude and dayOfYear (declination and hour angle of local solar time); the weather is a Markov chain over states (clear, overcast, rain, storm, fog, snow: a state is kept with persistence, else it moves to a neighbouring one, a front coming in a step at a time), one state each segmentHours, blended over blendHours at each boundary, or the schedule given. From the two, a level sequence at sequencePath (made if missing) is keyed every keyMinutes and at sunrise, sunset and each boundary: the sun\'s turn (rotation only), its intensity (sunLux, none while it is down) and colour temperature, the sky light, the height fog density (each on its light\'s or fog\'s component binding under the actor\'s, as Sequencer binds a component), and the rain and snow emitters shown in their states; each segment\'s state is a marked frame weather:<state>. The sun is made movable with temperature on, the sky light movable with real-time capture, and a level sequence actor (<name>_Player) plays it looping from the start of play, entering the day at startHour. One undo step; the tracks it owns are written afresh each run. Proved by audit_weather_cycle (proof, verdict). Refused: SUN_NOT_FOUND, ACTOR_NOT_FOUND, INVALID_ARGUMENT, CREATE_ASSET_FAILED, BIND_FAILED.',
    whenToUse: ['A level should have a moving sun, a day and night, or weather that changes over time.'],
    whenNotToUse: ['One fixed time of day: configure_atmosphere setting time_of_day.', 'Rain or snow effects themselves: configure_weather.'],
    inputProps: {
      sequencePath: str('The level sequence to write, such as /Game/Weather/LS_Day.'),
      ...SUN,
      dayLengthSeconds: { type: 'number', minimum: 10, maximum: 86400, description: 'How long a day plays, seconds (default 600).' },
      segmentHours: { type: 'number', minimum: 1, maximum: 24, description: 'Hours a weather state lasts, rounded to divide the day (default 3).' },
      blendHours: { type: 'number', minimum: 0, maximum: 24, description: 'Hours a change of weather takes, centred on the boundary (default 1).' },
      schedule: { type: 'array', items: STATE, description: 'The states in order, one a segment, repeated over the day; default drawn from the chain.' },
      states: { type: 'array', items: STATE, description: 'The states the chain may draw (default all but snow).' },
      persistence: { type: 'number', minimum: 0, maximum: 1, description: 'The chance a segment keeps the last one\'s state (default 0.6).' },
      seed: int('Seed (default 1): the same settings and seed give the same day.'),
      keyMinutes: { type: 'number', minimum: 1, maximum: 240, description: 'Game minutes between keys (default 30).' },
      sunActor: str('The sun (default the atmosphere sun, else the first directional light).'),
      skyLightActor: str('The sky light (default the first).'), fogActor: str('The height fog (default the first).'),
      rainActor: str('A rain emitter actor shown in rain and storm.'), snowActor: str('A snow emitter actor shown in snow.'),
      sunLux: num('The clear noon sun\'s intensity (default the sun\'s own).'), skyIntensity: num('The clear day\'s sky light intensity (default its own).'),
      playInGame: bool('Spawn or reuse <name>_Player to play it looping from the start of play (default true).'),
      startHour: { type: 'number', minimum: 0, maximum: 24, description: 'The hour of the day play starts at (default 0, midnight): the player enters its loop there, so the day can begin where the level\'s other clocks do, such as a crowd schedule\'s startHour; each loop after it runs the whole day.' },
    },
    outputProps: {
      verdict: str('The proof\'s verdict: pass, fail or inconclusive.'), proof: { ...BOUNDARY, description: 'audit_weather_cycle on the sequence written.' },
      sequencePath: str('The sequence.'), segments: { type: 'array', items: { ...BOUNDARY, description: '{state, fromHour, toHour}.' }, description: 'The day\'s weather.' },
      keys: int('Times keyed.'), sunriseHour: num('Sunrise, local solar time.'), sunsetHour: num('Sunset.'), player: str('The level sequence actor that plays it.'),
      startHour: num('The hour play enters the day at, when a player plays it.'),
      undo: { ...BOUNDARY, description: 'What editor undo takes back (the level and the sequence; the sequence\'s file keeps the day, saved by the call): {undoable, transactionScope}.' },
    },
    required: ['sequencePath'], effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'compile_weather_cycle', sequencePath: '/Game/Weather/LS_Day', latitude: 51.5, dayOfYear: 200, dayLengthSeconds: 1200, rainActor: 'Rain' },
  }),
];

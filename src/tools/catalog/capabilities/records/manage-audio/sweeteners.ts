/**
 * Sweetener records: a soundscape's one-shots as a seeded Bernoulli process on a clock (Trigger Repeat, Trigger
 * Filter, wave Random Get with weights and a no-repeat order, Wave Player), placed as Ambient Sounds that each set their
 * own Seed, proven by renders against the engine's own coin and picker replayed and by the replays' statistics, and
 * played on a Quartz clock. Native Domains/Audio/Soundscape (McpSweeteners, McpSweetenerHandlers).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';
import { OUTPUT_PATH, OWN_LEVELS } from './refusals.js';

const VECTOR = { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, required: ['x', 'y', 'z'] };
const SPEC = {
  sounds: { type: 'array', minItems: 1, maxItems: 16, items: { type: 'string' }, description: 'The one-shots (Sound Wave paths, 1 to 16, one sample rate); a path with no Sound Wave is ASSET_NOT_FOUND, and one outside the caller\'s paths PATH_NOT_PERMITTED.' },
  weights: { type: 'array', minItems: 1, maxItems: 16, items: { type: 'number', minimum: 0, maximum: 1000000 }, description: 'How often each is picked, relative, each 0 to 1000000 and one above 0 (default equal; repeats over the sounds when shorter).' },
  noRepeats: { type: 'integer', minimum: -1, maximum: 8, description: 'None of the last this many picks comes again (default -1: half the sounds; the engine allows at most half, and none for two sounds or fewer).' },
  ratePerMinute: { type: 'number', minimum: 0, maximum: 600, description: 'Events a minute an emitter plays on average, above 0 (default 6); a rate that lets more than half the ticks through is refused (INVALID_ARGUMENT): give a shorter tick.' },
  tickSeconds: { type: 'number', minimum: 0.02, maximum: 10, description: 'The clock events land on, s (default 0.25); each tick plays with p = rate tick / 60 (at most 0.5).' },
  bpm: { type: 'number', minimum: 30, maximum: 300, description: 'Instead of tickSeconds: the music\'s tempo, so events land on its beats (with subdivision).' },
  subdivision: { type: 'integer', minimum: 1, maximum: 8, description: 'With bpm: ticks a beat (default 1).' },
};
const PLACE = {
  assetPath: { type: 'string', description: 'The MetaSound source, by package or object path (default /Game/Audio/Sweeteners/<open map>/MS_<first sound>_Sweeteners, the map\'s package path with / as _).' },
  prefix: { type: 'string', description: 'Names and tags the emitters (default Sweeteners; an empty one is INVALID_ARGUMENT); a recompile with it replaces them.' },
};
// What audit_sweeteners and play_sweeteners read: an existing sweetener graph, not an output.
const READ_PLACE = {
  ...PLACE,
  assetPath: { type: 'string', description: 'The sweetener MetaSound source, by package or object path (as compile_sweeteners answers it); no MetaSound source there is ASSET_NOT_FOUND, and one whose tick the replay cannot read (0.02 to 10 s, on its one Trigger Repeat) INVALID_ARGUMENT.' },
};
// Written, read and played with the MetaSound document builder and its Random Get: a build without them leaves all three out (SWEETENERS).
const GATE = { plugins: ['MetaSound'], compiled: ['SWEETENERS'] } as const;
const PROOF_INPUT = {
  auditSeconds: { type: 'number', minimum: 1, maximum: 600, description: 'Seconds rendered at each of the first four emitters\' seeds (default 30).' },
  statsHours: { type: 'number', minimum: 0.01, maximum: 24, description: 'Hours of the exact replay the statistics read at every emitter\'s seed (default 1); refused past 4,000,000 ticks (22.2 hours of 0.02 s ticks, INVALID_ARGUMENT).' },
};
const PROOF = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'pass (no rule missed and none unmeasured), verdict (fail when a rule is missed, inconclusive when none is but one is not measured, else pass), rulesMissed, inconclusive (rules not measured), graph [{rule, pass, detail}] (source, seed, clock, coin, picker, player), heard [{events, identified, ambiguous, untimed, worstOffsetFrames, worstGainError, residualShare, peakDb, rules: events, identity, timing, gain, residual, silence, headroom}] per rendered seed, statistics (rate, gaps, picks, no repeats, independence), emitters (emitters, seeds). A rule with nothing to read it from (a seed with no event; identity when every event fits another one-shot of the same audio; timing when an onset is not located within two blocks of its tick; a statistic the replay holds too few events for; every heard rule but headroom, and every statistic, when the coin is fed by another node (its coin rule fails)) is listed with pass false and inconclusive true, and is not counted in rulesMissed.',
};

export const SWEETENER_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'compile_sweeteners', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    summary: 'Write the random one-shots over an ambience (birds, creaks, drips) as a looping MetaSound and place them: a Trigger Repeat ticks from On Play, a Trigger Filter lets each tick through with p = rate tick / 60 (so events come at the asked rate on average, a Poisson process as the tick shrinks, on the music\'s beat grid when bpm is given), and a Random Get picks the one-shot by weight, never one of the last few, into a Wave Player. Both draw from the graph\'s Int32 input Seed, which every placed Ambient Sound sets to its own value, so emitters play independent sequences and each can be replayed exactly with the engine\'s own random streams. The proof renders the graph at the first four emitters\' seeds and checks every event is the one-shot predicted at its tick and unit gain, that the prediction explains the output, then reads statsHours of the replay at every emitter\'s seed: the rate inside its 99.9% Wilson interval, geometric gaps and weighted picks by chi-square, the no-repeat order, and the emitters\' independence (each pair\'s coincidences against the binomial tail). An asset already at assetPath with unsaved changes (UNSAVED_CHANGES), or that this prefix\'s compile in this map did not make (made by hand or by another compile), is not a sweetener graph or is used by anything but this prefix\'s emitters (ASSET_EXISTS), is refused before anything renders. The asset is written and saved and the emitters placed, in the level current when the call came, only once the proof has rendered, the earlier emitters removed last; a compile refused on the way (RENDER_FAILED, also when a render stops before the frames asked or a one-shot was reimported or reloaded after it rendered, ASSET_NOT_FOUND when one was deleted, WRITE_FAILED, SPAWN_FAILED, SAVE_FAILED, NO_WORLD when the level or its current sublevel changed) puts the asset back as it was, in the editor and on disk (inside an open editor transaction too), and leaves the level as it was, naming any emitter it placed that the editor would not destroy. ' + OWN_LEVELS + ' A spec, a spot list or a number outside what it takes is refused (INVALID_ARGUMENT) before anything renders.',
    topics: ['random one shot sounds', 'ambient sweeteners', 'bird chirps at random', 'random sound emitter', 'seeded random sound', 'no repeat random sound'],
    whenToUse: ['Adding random one-shot detail sounds over an ambience bed, at a set rate, at spots or on a soundscape layer\'s emitters.'],
    whenNotToUse: ['Looping ambience beds: use compile_soundscape.', 'A single sound at a spot: use create_ambient_sound.', 'Checking placed sweeteners: use audit_sweeteners.'],
    inputProps: {
      ...SPEC,
      ...PLACE,
      assetPath: { ...PLACE.assetPath, description: `${PLACE.assetPath.description} ${OUTPUT_PATH}` },
      ...PROOF_INPUT,
      locations: { type: 'array', minItems: 1, maxItems: 32, items: VECTOR, description: 'Where the emitters stand, cm (up to 32); none to stand on, from locations or the soundscape layer, or more than 32, is INVALID_ARGUMENT.' },
      soundscape: { type: 'object', additionalProperties: false, properties: { prefix: { type: 'string' }, layer: { type: 'string' } }, required: ['prefix', 'layer'], description: 'Instead of locations: one emitter at each emitter of this soundscape layer.' },
      seed: { type: 'integer', minimum: -2147483648, maximum: 2147483647, description: 'The base the emitters\' seeds are drawn from (default 1).' },
      radius: { type: 'number', minimum: 0, maximum: 100000, description: 'Attenuation inner radius, cm (default 400).' },
      falloff: { type: 'number', minimum: 1, maximum: 200000, description: 'Attenuation falloff distance, cm (default 3000).' },
      volume: { type: 'number', minimum: 0, maximum: 4, description: 'Each emitter\'s volume multiplier (default 1).' },
    },
    required: ['sounds'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'compile_sweeteners', sounds: ['/Game/Audio/Bird_A', '/Game/Audio/Bird_B', '/Game/Audio/Bird_C', '/Game/Audio/Bird_D'], ratePerMinute: 8, soundscape: { prefix: 'Soundscape', layer: 'Wind' } },
    exampleOutput: { success: true, message: '/Game/Audio/Sweeteners/Game_Maps_Arena/MS_Bird_A_Sweeteners: 4 one-shots, 8.00 a minute on a 0.250 s tick, 3 emitters; proof pass (0 rules missed).', assetPath: '/Game/Audio/Sweeteners/Game_Maps_Arena/MS_Bird_A_Sweeteners', proof: { pass: true, rulesMissed: 0 } },
    outputProps: {
      assetPath: { type: 'string', description: 'The MetaSound written, its package path (what audit and play take).' },
      seedInput: { type: 'string', description: 'The graph input each emitter sets.' },
      probability: { type: 'number', description: 'p a tick, as the graph holds it.' },
      tickSeconds: { type: 'number', description: 'The tick, as the graph holds it.' },
      emitters: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each placed Ambient Sound: actor, seed, x, y, z.' },
      removed: { type: 'number', description: 'Emitters of an earlier compile with this prefix that the editor destroyed, once the new ones stood.' },
      notRemoved: { type: 'array', items: { type: 'string' }, description: 'Labels of earlier emitters the editor would not destroy: they stay beside the new ones.' },
      proof: PROOF,
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back (the emitters and the graph; the asset\'s file keeps what the call saved).' },
    },
    outputRequired: ['assetPath', 'proof'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'audit_sweeteners', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    editorStates: ['edit'],
    summary: 'Check a sweetener MetaSound and its emitters (at most 32, more is INVALID_ARGUMENT; one that does not start by itself is a stray): the graph read back node by node (seed wiring, clock, coin, picker, player; a setting fed by another node rather than set is noted, and a tick the replay cannot read is refused, INVALID_ARGUMENT), renders at the first four emitters\' seeds against the engine\'s own coin and picker replayed (each event the one-shot predicted, on its tick, at unit gain, nothing else heard), and statsHours of the replay at every emitter\'s seed read for rate, gaps, picks, the no-repeat order and independence. The spec is the graph\'s own unless the request gives values to hold it to. A MetaSound, or anything its graph reaches, outside the caller\'s paths is refused (PATH_NOT_PERMITTED); a render that fails, or stops before the frames asked, is RENDER_FAILED. ' + OWN_LEVELS + ' Reads only.',
    topics: ['check random one shots', 'audit sweeteners', 'random sound rate check'],
    whenToUse: ['Checking compiled or edited sweeteners against the rate and picks they should play.'],
    whenNotToUse: ['Writing them: use compile_sweeteners.'],
    inputProps: { ...SPEC, ...READ_PLACE, ...PROOF_INPUT },
    required: ['assetPath'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'audit_sweeteners', assetPath: '/Game/Audio/Sweeteners/Game_Maps_Arena/MS_Bird_A_Sweeteners' },
    exampleOutput: { success: true, message: '/Game/Audio/Sweeteners/Game_Maps_Arena/MS_Bird_A_Sweeteners: 4 one-shots, 8.00 a minute on a 0.250 s tick, 3 emitters; audit pass (0 rules missed).', audit: { pass: true, rulesMissed: 0 } },
    outputProps: {
      assetPath: { type: 'string', description: 'The MetaSound audited.' },
      probability: { type: 'number', description: 'p a tick, as the graph holds it.' },
      tickSeconds: { type: 'number', description: 'The tick, as the graph holds it.' },
      audit: PROOF,
    },
    outputRequired: ['audit'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'play_sweeteners', dispatchAction: 'manage_audio', domain: 'audio', family: 'runtime', ...GATE,
    summary: 'Start a sweetener MetaSound\'s emitters on a Quartz clock: the running clock of that name (the adaptive music\'s, MCP_Music, by default) or a new one at the graph\'s tick, and every emitter from its next beat, so events land on the music\'s grid. Refused, with no emitter stopped, when an emitter of the prefix plays another sound or more than 32 carry it (INVALID_ARGUMENT), when none does (ACTOR_NOT_FOUND), when the clock of that name is paused or stopped (INVALID_STATE), when the graph\'s tick is not one it can read (INVALID_ARGUMENT), or when the MetaSound or anything its graph reaches is outside the caller\'s paths (PATH_NOT_PERMITTED); a world with no Quartz, or a clock Quartz does not make, is NOT_AVAILABLE. The reply gives the clock and the drift between its beat subdivision and the graph\'s tick over an hour. ' + OWN_LEVELS,
    topics: ['play sweeteners on the beat', 'sync random sounds to music', 'Quartz one shots'],
    whenToUse: ['Starting compiled sweeteners in time with the music or a Quartz clock.'],
    whenNotToUse: ['Writing them: use compile_sweeteners.'],
    inputProps: {
      ...READ_PLACE,
      clockName: { type: 'string', description: 'The Quartz clock (default MCP_Music; made at the tick\'s tempo when none of that name exists; one that exists but is paused or stopped is refused, after half a second for one started just before the call to run).' },
      bpm: { type: 'number', description: 'A new clock\'s tempo, 30 to 300 (default one beat a tick, over subdivision); outside that range it is refused (INVALID_ARGUMENT) before the clock is made. A clock of that name already running keeps its own tempo (the reply\'s bpm), and bpm is not used.' },
      subdivision: { type: 'integer', minimum: 1, maximum: 8, description: 'Ticks a beat, 1 to 8 (default 1).' },
    },
    required: ['assetPath'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'play_sweeteners', assetPath: '/Game/Audio/Sweeteners/Game_Maps_Arena/MS_Bird_A_Sweeteners', subdivision: 2 },
    exampleOutput: { success: true, message: '3 sweetener emitters start on the next beat of Quartz clock MCP_Music (120.000 BPM, shared); drift against the graph\'s tick 0.000 ms an hour.', clockName: 'MCP_Music', bpm: 120, quartzDriftMsPerHour: 0 },
    outputProps: {
      clockName: { type: 'string', description: 'The Quartz clock.' }, sharedClock: { type: 'boolean', description: 'The clock was already running.' }, bpm: { type: 'number', description: 'Its tempo.' },
      tickSeconds: { type: 'number', description: 'The graph\'s tick.' }, subdivision: { type: 'number', description: 'Ticks a beat.' },
      quartzDriftMsPerHour: { type: 'number', description: 'How far the clock\'s subdivision and the graph\'s tick part in an hour.' },
      emitters: { type: 'number', description: 'Emitters started.' }, startsOn: { type: 'string', description: 'When they start.' },
    },
    outputRequired: ['clockName', 'bpm'],
  }),
];

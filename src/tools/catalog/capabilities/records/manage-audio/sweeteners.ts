/**
 * Sweetener records: a soundscape's one-shots as a seeded Bernoulli process on a clock (Trigger Repeat, Trigger
 * Filter, wave Random Get with weights and a no-repeat order, Wave Player), placed as Ambient Sounds that each set their
 * own Seed, proven by renders against the engine's own coin and picker replayed and by the replays' statistics, and
 * played on a Quartz clock. Native Domains/Audio/Soundscape (McpSweeteners, McpSweetenerHandlers).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const VECTOR = { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, required: ['x', 'y', 'z'] };
const SPEC = {
  sounds: { type: 'array', items: { type: 'string' }, description: 'The one-shots (Sound Wave paths, 1 to 16, one sample rate).' },
  weights: { type: 'array', items: { type: 'number' }, description: 'How often each is picked, relative (default equal; repeats over the sounds when shorter).' },
  noRepeats: { type: 'number', description: 'None of the last this many picks comes again (default -1: half the sounds; the engine allows at most half, and none for two sounds or fewer).' },
  ratePerMinute: { type: 'number', description: 'Events a minute an emitter plays on average (default 6).' },
  tickSeconds: { type: 'number', description: 'The clock events land on, s (default 0.25); each tick plays with p = rate tick / 60 (at most 0.5).' },
  bpm: { type: 'number', description: 'Instead of tickSeconds: the music\'s tempo, so events land on its beats (with subdivision).' },
  subdivision: { type: 'number', description: 'With bpm: ticks a beat (default 1).' },
};
const PLACE = {
  assetPath: { type: 'string', description: 'The MetaSound source (default /Game/Audio/Sweeteners/MS_<first sound>_Sweeteners).' },
  prefix: { type: 'string', description: 'Names and tags the emitters (default Sweeteners); a recompile with it replaces them.' },
};
// Written, read and played with the MetaSound document builder and its Random Get: a build without them leaves all three out (SWEETENERS).
const GATE = { plugins: ['MetaSound'], compiled: ['SWEETENERS'] } as const;
const PROOF_INPUT = {
  auditSeconds: { type: 'number', description: 'Seconds rendered at each emitter\'s seed, up to four emitters (default 30).' },
  statsHours: { type: 'number', description: 'Hours of the exact replay the statistics read (default 1).' },
};
const PROOF = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'pass, rulesMissed, graph [{rule, pass, detail}] (source, seed, clock, coin, picker, player), heard [{events, identified, worstOffsetFrames, worstGainError, residualShare, peakDb, rules: events, identity, timing, gain, residual, silence, headroom}] per seed, statistics (rate, gaps, picks, no repeats, independence), emitters (emitters, seeds).',
};

export const SWEETENER_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'compile_sweeteners', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    summary: 'Write the random one-shots over an ambience (birds, creaks, drips) as a looping MetaSound and place them: a Trigger Repeat ticks from On Play, a Trigger Filter lets each tick through with p = rate tick / 60 (so events come at the asked rate on average, a Poisson process as the tick shrinks, on the music\'s beat grid when bpm is given), and a Random Get picks the one-shot by weight, never one of the last few, into a Wave Player. Both draw from the graph\'s Int32 input Seed, which every placed Ambient Sound sets to its own value, so emitters play independent sequences and each can be replayed exactly with the engine\'s own random streams. The proof renders the graph at each emitter\'s seed and checks every event is the one-shot predicted at its tick and unit gain, that the prediction explains the output, then reads an hour of the replay: the rate inside its 99.9% Wilson interval, geometric gaps and weighted picks by chi-square, the no-repeat order, and the emitters\' independence. The asset is written and saved and the emitters placed only once the proof has rendered, the earlier emitters removed last; a compile refused on the way (RENDER_FAILED, WRITE_FAILED, SPAWN_FAILED, SAVE_FAILED, NO_WORLD) leaves the asset on disk and the level as they were.',
    topics: ['random one shot sounds', 'ambient sweeteners', 'bird chirps at random', 'random sound emitter', 'seeded random sound', 'no repeat random sound'],
    whenToUse: ['Adding random one-shot detail sounds over an ambience bed, at a set rate, at spots or on a soundscape layer\'s emitters.'],
    whenNotToUse: ['Looping ambience beds: use compile_soundscape.', 'A single sound at a spot: use create_ambient_sound.', 'Checking placed sweeteners: use audit_sweeteners.'],
    inputProps: {
      ...SPEC,
      ...PLACE,
      ...PROOF_INPUT,
      locations: { type: 'array', items: VECTOR, description: 'Where the emitters stand, cm (up to 32).' },
      soundscape: { type: 'object', additionalProperties: false, properties: { prefix: { type: 'string' }, layer: { type: 'string' } }, required: ['prefix', 'layer'], description: 'Instead of locations: one emitter at each emitter of this soundscape layer.' },
      seed: { type: 'number', description: 'The base the emitters\' seeds are drawn from (default 1).' },
      radius: { type: 'number', description: 'Attenuation inner radius, cm (default 400).' },
      falloff: { type: 'number', description: 'Attenuation falloff distance, cm (default 3000).' },
      volume: { type: 'number', description: 'Each emitter\'s volume (default 1).' },
    },
    required: ['sounds'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'compile_sweeteners', sounds: ['/Game/Audio/Bird_A', '/Game/Audio/Bird_B', '/Game/Audio/Bird_C', '/Game/Audio/Bird_D'], ratePerMinute: 8, soundscape: { prefix: 'Soundscape', layer: 'Wind' } },
    exampleOutput: { success: true, message: '/Game/Audio/Sweeteners/MS_Bird_A_Sweeteners: 4 one-shots, 8.00 a minute on a 0.250 s tick, 3 emitters; proof pass (0 rules missed).', assetPath: '/Game/Audio/Sweeteners/MS_Bird_A_Sweeteners', proof: { pass: true, rulesMissed: 0 } },
    outputProps: {
      assetPath: { type: 'string', description: 'The MetaSound written.' },
      seedInput: { type: 'string', description: 'The graph input each emitter sets.' },
      probability: { type: 'number', description: 'p a tick, as the graph holds it.' },
      tickSeconds: { type: 'number', description: 'The tick, as the graph holds it.' },
      emitters: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each placed Ambient Sound: actor, seed, x, y, z.' },
      proof: PROOF,
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back.' },
    },
    outputRequired: ['assetPath', 'proof'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'audit_sweeteners', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    editorStates: ['edit'],
    summary: 'Check a sweetener MetaSound and its emitters: the graph read back node by node (seed wiring, clock, coin, picker, player), renders at each emitter\'s seed against the engine\'s own coin and picker replayed (each event the one-shot predicted, on its tick, at unit gain, nothing else heard), and an hour of the replay read for rate, gaps, picks, the no-repeat order and independence. The spec is the graph\'s own unless the request gives values to hold it to. Reads only.',
    topics: ['check random one shots', 'audit sweeteners', 'random sound rate check'],
    whenToUse: ['Checking compiled or edited sweeteners against the rate and picks they should play.'],
    whenNotToUse: ['Writing them: use compile_sweeteners.'],
    inputProps: { ...SPEC, ...PLACE, ...PROOF_INPUT },
    required: ['assetPath'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'audit_sweeteners', assetPath: '/Game/Audio/Sweeteners/MS_Bird_A_Sweeteners' },
    exampleOutput: { success: true, message: '/Game/Audio/Sweeteners/MS_Bird_A_Sweeteners: 4 one-shots, 8.00 a minute on a 0.250 s tick, 3 emitters; audit pass (0 rules missed).', audit: { pass: true, rulesMissed: 0 } },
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
    summary: 'Start a sweetener MetaSound\'s emitters on a Quartz clock: the running clock of that name (the adaptive music\'s, MCP_Music, by default) or a new one at the graph\'s tick, and every emitter from its next beat, so events land on the music\'s grid. The reply gives the clock and the drift between its beat subdivision and the graph\'s tick over an hour.',
    topics: ['play sweeteners on the beat', 'sync random sounds to music', 'Quartz one shots'],
    whenToUse: ['Starting compiled sweeteners in time with the music or a Quartz clock.'],
    whenNotToUse: ['Writing them: use compile_sweeteners.'],
    inputProps: {
      ...PLACE,
      clockName: { type: 'string', description: 'The Quartz clock (default MCP_Music; made at the tick\'s tempo when it does not run).' },
      bpm: { type: 'number', minimum: 30, maximum: 300, description: 'A new clock\'s tempo, 30 to 300 (default one beat a tick, over subdivision).' },
      subdivision: { type: 'number', description: 'Ticks a beat (default 1).' },
    },
    required: ['assetPath'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'play_sweeteners', assetPath: '/Game/Audio/Sweeteners/MS_Bird_A_Sweeteners', subdivision: 2 },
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

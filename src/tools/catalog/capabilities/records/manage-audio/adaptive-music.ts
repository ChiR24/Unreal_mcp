/**
 * Adaptive music records: stems and states analyzed by Ellis's dynamic-programming beat tracker, written as a looping
 * stereo MetaSound whose state changes wait for the quantum, proven by a model check of the graph read back and a render
 * with scripted state changes, and played on a Quartz clock started on its bar.
 * Native Domains/Audio/Music (McpBeatTrack, McpMusicScore, McpMusicGraph, McpMusicCheck, McpMusicHandlers).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';
import { NO_WORLD, OUTPUT_PATH, OWN_LEVELS } from './refusals.js';

const STEMS = { type: 'array', items: { type: 'string' }, description: 'Sound Wave asset paths of one piece\'s stems (up to 16, one sample rate, each a different Sound Wave: one named twice is refused), played together from the first downbeat; each state\'s gains follow this order. A path with no Sound Wave is ASSET_NOT_FOUND, one outside the caller\'s paths PATH_NOT_PERMITTED, and more than 16, or stems past about 46 minutes in all, INVALID_ARGUMENT.' };
const QUANTUM = {
  beatsPerBar: { type: 'integer', minimum: 1, maximum: 16, description: 'Beats in a bar, a whole number from 1 to 16 (default 4).' },
  quantum: { type: 'string', enum: ['beat', 'bar', 'phrase'], description: 'What a state change waits for at most: the next beat, bar (default) or phrase.' },
  phraseBars: { type: 'integer', minimum: 1, maximum: 64, description: 'Bars in a phrase, with quantum phrase: a whole number from 1 to 64 (default 4).' },
};
const NO_KEPT = 'A score with no timing kept (made by hand, or compiled before its timing was kept) plays on the one given instead';
const PLAY_QUANTUM = {
  beatsPerBar: { type: 'integer', minimum: 1, maximum: 16, description: `Beats in a bar, 1 to 16: the score's own as compiled (default); another is refused (INVALID_ARGUMENT). ${NO_KEPT} (default 4): give its own.` },
  quantum: { type: 'string', enum: ['beat', 'bar', 'phrase'], description: `The quantum the score was compiled with (default); another is refused (INVALID_ARGUMENT). ${NO_KEPT} (default bar): give its own, as the tempo is read from its clock, which ticks once a quantum.` },
  phraseBars: { type: 'integer', minimum: 1, maximum: 64, description: `Bars in a phrase, 1 to 64, with quantum phrase: the score's own as compiled (default); another is refused (INVALID_ARGUMENT). ${NO_KEPT} (default 4).` },
};
const SCORE = {
  stems: STEMS,
  states: {
    type: 'array', maxItems: 64, description: 'The states, up to 64: each {name, gains}, gains one linear number per stem (0 silences it, 1 plays it as recorded, up to 4; a state whose gains are not one a stem is refused, INVALID_ARGUMENT). The proof requests each state two quanta apart in one render of at most 150 s (less with many stems at a high sample rate: the score\'s render and one per stem hold at most 1 GiB of samples), so a score whose last change and fade end past that is refused (INVALID_ARGUMENT): give fewer states or a shorter quantum.',
    items: { type: 'object', additionalProperties: false, properties: { name: { type: 'string' }, gains: { type: 'array', items: { type: 'number', minimum: 0, maximum: 4 } } } },
  },
  initialState: { type: ['string', 'integer'], description: 'The state it starts in, by name or by index (a whole number); default the first. A name or index that is no state is refused.' },
  bpm: { type: 'number', minimum: 30, maximum: 300, description: 'The tempo when known (30 to 300); otherwise it is found, and a piece whose beat the tracker hears at double or half speed can be given its own.' },
  crossfadeBeats: { type: 'number', minimum: 0, description: 'How long a change crossfades, beats (default 1, or half a beat on a beat quantum): shorter than the quantum, and when compiling it must end a block before the next change can land, or it is refused (INVALID_ARGUMENT).' },
  ...QUANTUM,
  assetPath: { type: 'string', description: 'The MetaSound source, by package or object path (default /Game/Audio/Music/MS_<first stem>_Adaptive); a recompile replaces the graph of one compile_adaptive_music made for a score with the same first stem, and a MetaSound there made by hand, by another compiler or for a score with another first stem is refused (ASSET_EXISTS), and one with unsaved edits too (UNSAVED_CHANGES).' },
};
// What compile_adaptive_music writes: assetPath is its output.
const COMPILE_SCORE = { ...SCORE, assetPath: { ...SCORE.assetPath, description: `${SCORE.assetPath.description} ${OUTPUT_PATH}` } };
// What audit_adaptive_music plays: an existing MetaSound, not an output.
const AUDIT_SCORE = { ...SCORE, assetPath: { type: 'string', description: 'The MetaSound source to check, by package or object path; no MetaSound source there (or one deleted while it plays) is ASSET_NOT_FOUND.' } };
// What the score planner refuses (McpMusicScore::Plan), for every action that plans one.
const UNPLANNED = 'Stems at different sample rates, with no beat to find (under four seconds of music, or no onsets) or less than a bar after the first downbeat are ANALYSIS_FAILED.';
const TEMPO = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'bpm (the bar the loops keep, exact), beatsBpm (the least-squares line through the beats), autocorrelationBpm, triple, beatsPerBar, beats, firstBeatS, firstDownbeatS, jitterMs (the beats about the line), downbeatContrast (0..1), barSeconds.',
};
const STEM = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'path, seconds, loopStartS (the first downbeat), loopBars, loopFrames, wholeFile, seamCorrelation (-1 to 1, how well the audio after the loop end matches its start; only when 20 ms or more follow the loop end).' };
const QUANTUM_OUT = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'beats, seconds (the clock\'s period), crossfadeSeconds.' };
const PROOF = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'verdict (fail when a rule that proves the score is missed, else inconclusive when one had nothing to measure, else pass; each part\'s verdict alike), advisoriesMissed, inconclusive; modelCheck {verdict, configurations, clockDriftMsPerHour, rules: wiring (a pin another node feeds is noted: the proof reads set values), reach, response, clock, phase-lock, fade (every stem\'s crossfade), headroom (advisory: every stem\'s peak at once)}; render {verdict, seconds, blockFrames, latencyFrames, worstGainError, worstLandingMs, residualShare, playedBpm, peakDb, seamsCrossed, rules: latency, transitions (a change to a state with the same gains is said to have no audible change to measure; one whose landing the output cannot tell apart, its stems silent about the tick, is not read), gains (windows where stems play one signal are fitted but not read), residual, tempo (advisory), headroom (advisory); an empty or silent render has the one rule played, failed}. Each rule is {rule, pass, detail}, with advisory: true on a rule that reads the stems\' own beat or levels (a miss fails no verdict) and inconclusive: true on one with nothing to measure (never a pass). A failed reach or response names its counterexample trace, and a search that outgrew its bound says not proven in both.',
};
const PLAN_OUT = { tempo: TEMPO, stems: { type: 'array', items: STEM, description: 'Each stem\'s loop.' }, sampleRate: { type: 'number', description: 'The stems\' sample rate.' }, quantum: QUANTUM_OUT };
// Written, read and played with the MetaSound document builder: a build without it leaves all but analyze_music out (MUSIC_GRAPH).
const GATE = { plugins: ['MetaSound'], compiled: ['MUSIC_GRAPH'] } as const;
const UNDO = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back.' };

export const ADAPTIVE_MUSIC_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'analyze_music', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring',
    editorStates: ['edit'],
    summary: 'Find the tempo, beats and bars of music from its Sound Waves, by Ellis\'s dynamic-programming beat tracker (2007): onset strength from a 40-band Mel spectrogram\'s rectified rise, the tempo from its autocorrelation weighted around 120 BPM (duple or triple metre), the beats by dynamic programming between onset strength and a steady period, then the tempo read to a fraction of a sample by least squares through the beats and the grid set on the attacks to a sample; the first beat of the bar by Davies and Plumbley\'s beat-synchronous spectral difference (chords and bass move at the bar line) with the low-frequency accent. Each stem\'s loop is planned as compile_adaptive_music would: a whole number of bars from the first downbeat, a stem that is itself whole bars looping whole, otherwise moved within the tempo\'s uncertainty to where the audio after the end best matches the start. ' + UNPLANNED + ' Reads only.',
    topics: ['find the tempo of music', 'beat tracking', 'BPM detection', 'downbeat', 'bar length'],
    whenToUse: ['The tempo, beats, first downbeat or loop points of a music asset or a set of stems.'],
    whenNotToUse: ['Making the adaptive score: use compile_adaptive_music.'],
    inputProps: { stems: STEMS, bpm: SCORE.bpm, ...QUANTUM },
    required: ['stems'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'analyze_music', stems: ['/Game/Music/Drums', '/Game/Music/Bass'] },
    exampleOutput: { success: true, message: '2 stems: 97.300 BPM in 4, first downbeat at 0.137 s, loops of 8 bars.', tempo: { bpm: 97.3, firstDownbeatS: 0.137, jitterMs: 8.4 }, stems: [{ path: '/Game/Music/Drums.Drums', loopBars: 8, wholeFile: false }] },
    outputProps: PLAN_OUT,
    outputRequired: ['tempo', 'stems'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'compile_adaptive_music', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    summary: 'Make adaptive music from stems and states: the stems\' tempo, bars and loops are found as analyze_music does, and written as a looping stereo MetaSound source with an Int32 input State. A Trigger Repeat clock at the quantum (a beat, a bar or a phrase, exactly the loops\' bar) starts on On Play; per stem a looping Wave Player plays from the first downbeat, an Array Get reads the stem\'s gain for State from its table only on a clock tick (so a change waits for the quantum), and an InterpTo crossfades to it. The reply ends with proof: a model check of the graph read back from the asset (breadth-first search over every configuration of latched gains and requests: every state reachable, every request the whole state\'s mix at the next tick, with a counterexample trace when not; the clock, loop and start frames in the engine\'s own arithmetic, so the loops stay in phase with the clock) and the MetaSound played offline through the engine\'s generator with state changes requested off the quantum, and explained by each stem as its own Wave Player plays it (a probe of the stem alone, so the codec and the loop seams are as heard): each stem\'s gain read window by window by least squares and weighed by its precision, against what the same read gives on the model\'s mix; every change lands on its tick (the block shift that best explains the output), the gains follow the model, the stems explain the output, the beat tracker hears the score\'s tempo on the clock\'s grid and the peak stays under -1 dBFS (those two advisory: the stems\' own beat and levels). ' + UNPLANNED + ' A score the MetaSound cannot take, or that reads back once written unlike the graph proven, is WRITE_FAILED and a proof render that fails RENDER_FAILED; a score whose proof fails is not written (an inconclusive one is): the asset is left as it was and the reply carries the proof (PROOF_FAILED), as it is when a stem is deleted (ASSET_NOT_FOUND) or reimported (RENDER_FAILED) while the proof plays; a save that fails takes the write back (SAVE_FAILED). A write taken back puts the asset back as it was before the call (one it made is deleted), inside an open editor transaction too. Set State on the playing sound (set_music_state, or an audio component\'s Set Integer Parameter) to change the music.',
    topics: ['adaptive music', 'interactive music', 'music layers by game state', 'vertical remixing', 'music that changes on the bar', 'combat music transition', 'MetaSound music'],
    whenToUse: ['Game music made of stems whose mix follows the game\'s state, changing in time with the music.'],
    whenNotToUse: ['Only the tempo or loop points: use analyze_music.', 'Checking an existing score: use audit_adaptive_music.'],
    inputProps: COMPILE_SCORE,
    required: ['stems', 'states'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'compile_adaptive_music', stems: ['/Game/Music/Pad', '/Game/Music/Drums', '/Game/Music/Lead'], states: [{ name: 'Explore', gains: [1, 0, 0] }, { name: 'Tension', gains: [1, 0.8, 0] }, { name: 'Combat', gains: [0.6, 1, 1] }] },
    exampleOutput: {
      success: true, message: '/Game/Audio/Music/MS_Pad_Adaptive.MS_Pad_Adaptive: 3 stems, 3 states, 120.000 BPM, changes on 4-beat quanta; proof pass (0 rules missed).',
      assetPath: '/Game/Audio/Music/MS_Pad_Adaptive.MS_Pad_Adaptive', stateInput: 'State', tempo: { bpm: 120 }, quantum: { beats: 4, seconds: 2 },
      proof: { verdict: 'pass', modelCheck: { verdict: 'pass', configurations: 12 }, render: { verdict: 'pass', worstLandingMs: 0 } },
    },
    outputProps: { ...PLAN_OUT, assetPath: { type: 'string', description: 'The MetaSound source.' }, stateInput: { type: 'string', description: 'The Int32 input that selects the state, by index in states.' }, proof: PROOF, undo: UNDO },
    outputRequired: ['assetPath', 'tempo', 'proof'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'audit_adaptive_music', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    editorStates: ['edit'],
    summary: 'Check that a MetaSound plays an adaptive score: the stems and states are planned as compile_adaptive_music does, the graph is read back from the asset and model checked (every state reachable, every request the whole mix at the next tick, with a counterexample trace; clock and loops in phase in the engine\'s arithmetic; crossfade within the quantum; headroom), and the MetaSound is played offline with state changes requested off the quantum and explained by each stem as its own Wave Player plays it, each stem\'s gain read from the output: changes land on the tick, gains follow the model, the stems explain the output, tempo and phase hold, peak under -1 dBFS (those two advisory). The source and everything its graph reaches (the Sound Waves it plays, a MetaSound it plays as a node, a preset\'s parent) must be within the caller\'s paths (PATH_NOT_PERMITTED). ' + UNPLANNED + ' A MetaSound that plays no stereo Wave Player is no adaptive score (INVALID_ARGUMENT); a render that fails, or a graph or settings changed or a stem reimported while it plays, is RENDER_FAILED, and a stem deleted meanwhile ASSET_NOT_FOUND. Reads only.',
    topics: ['check adaptive music', 'audit music transitions', 'do music changes land on the bar'],
    whenToUse: ['Checking a compiled or hand-edited adaptive music MetaSound against the stems and states it should play.'],
    whenNotToUse: ['Making one: use compile_adaptive_music.'],
    inputProps: AUDIT_SCORE,
    required: ['stems', 'states', 'assetPath'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'audit_adaptive_music', stems: ['/Game/Music/Pad', '/Game/Music/Drums'], states: [{ name: 'Explore', gains: [1, 0] }, { name: 'Combat', gains: [1, 1] }], assetPath: '/Game/Audio/Music/MS_Pad_Adaptive' },
    exampleOutput: { success: true, message: '/Game/Audio/Music/MS_Pad_Adaptive.MS_Pad_Adaptive: 2 stems, 2 states, 120.000 BPM, changes on 4-beat quanta; audit pass (0 rules missed).', audit: { verdict: 'pass' } },
    outputProps: { ...PLAN_OUT, assetPath: { type: 'string', description: 'The MetaSound source.' }, stateInput: { type: 'string', description: 'The Int32 input that selects the state.' }, audit: PROOF },
    outputRequired: ['audit'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'play_adaptive_music', dispatchAction: 'manage_audio', domain: 'audio', family: 'runtime', ...GATE,
    summary: 'Play an adaptive music MetaSound on a Quartz clock: the clock is made (or reset) at the score\'s tempo, from its own clock\'s period, with its bars, and started; the sound plays on an audio component (actorName\'s, made when missing) from the clock\'s next bar, so the score\'s quantum falls on Quartz\'s bars and gameplay can follow the music\'s beats and bars from the clock. The reply gives the clock\'s tempo, bar and its drift against the score\'s clock. ' + OWN_LEVELS + ' A world with no Quartz, or a clock Quartz does not make (no audio device), is NOT_AVAILABLE, and an audio component that cannot be made CREATE_FAILED.',
    topics: ['play adaptive music', 'Quartz clock music', 'beat synced music', 'music clock for gameplay'],
    whenToUse: ['Starting a compiled adaptive score in the level, in time with a Quartz clock gameplay can follow.'],
    whenNotToUse: ['Changing the state of playing music: use set_music_state.'],
    inputProps: {
      assetPath: { type: 'string', description: 'The adaptive music MetaSound source, by package or object path (as compile_adaptive_music returns it); none there is ASSET_NOT_FOUND. It and everything its graph reaches (the Sound Waves it plays, a MetaSound it plays as a node, a preset\'s parent) must be within the caller\'s paths (PATH_NOT_PERMITTED); a source with no Int32 State input, or whose clock On Play does not start, has a period another node feeds, or does not latch its gain tables, is refused (INVALID_ARGUMENT).' },
      clockName: { type: 'string', description: 'The Quartz clock (default MCP_Music).' },
      actorName: { type: 'string', description: 'The actor whose audio component plays it: the one already playing an adaptive score; an actor with none gets a new audio component for it, its own left as they are (default MCP_AdaptiveMusic; made when missing). Editor undo takes back the component or actor made and what was set on it.' },
      state: { type: 'number', description: 'The state to start in, by index (default the score\'s initial state, a replay included); an index the score holds no state for is refused (INVALID_ARGUMENT) before anything plays.' },
      ...PLAY_QUANTUM,
    },
    required: ['assetPath'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'play_adaptive_music', assetPath: '/Game/Audio/Music/MS_Pad_Adaptive' },
    exampleOutput: { success: true, message: 'MS_Pad_Adaptive plays on Quartz clock MCP_Music at 120.000 BPM from its next bar; set_music_state changes the score on its quantum.', clockName: 'MCP_Music', bpm: 120, barSeconds: 2, quartzDriftMsPerHour: 0 },
    outputProps: {
      clockName: { type: 'string', description: 'The Quartz clock.' }, bpm: { type: 'number', description: 'The clock\'s tempo.' }, beatsPerBar: { type: 'number', description: 'Its bar.' },
      barSeconds: { type: 'number', description: 'Its bar at that tempo (the clock takes the tempo and starts on the audio renderer\'s next buffer; set_music_state reads them back).' }, quartzDriftMsPerHour: { type: 'number', description: 'How far Quartz\'s bar and the score\'s clock part in an hour.' },
      actorName: { type: 'string', description: 'The playing actor.' }, startsOn: { type: 'string', description: 'When the sound starts.' },
      state: { type: 'number', description: 'The state it starts in, by index.' }, undo: UNDO,
    },
    outputRequired: ['clockName', 'bpm'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'set_music_state', dispatchAction: 'manage_audio', domain: 'audio', family: 'runtime', ...GATE,
    summary: 'Change the state of adaptive music that play_adaptive_music started: sets State on the actor\'s audio component that plays an adaptive score; the score changes on its next quantum, crossfading as compiled. An actor that plays none, or a score whose gain tables do not latch on its clock, is refused (INVALID_ARGUMENT), and a score outside the caller\'s paths too (PATH_NOT_PERMITTED). The reply gives the Quartz clock\'s bar and beat at the request. ' + NO_WORLD,
    topics: ['change music state', 'switch to combat music', 'music transition now'],
    whenToUse: ['Moving playing adaptive music to another state.'],
    whenNotToUse: ['Starting it: use play_adaptive_music.'],
    inputProps: {
      state: { type: 'number', description: 'The state, by its index in the compiled states; an index the playing score holds no state for is refused (INVALID_ARGUMENT).' },
      actorName: { type: 'string', description: 'The playing actor (default MCP_AdaptiveMusic); none of that name in the level, or one in a level outside the caller\'s paths, is ACTOR_NOT_FOUND.' },
      clockName: { type: 'string', description: 'Its Quartz clock (default MCP_Music).' },
    },
    required: ['state'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'set_music_state', state: 2 },
    exampleOutput: { success: true, message: 'State 2 requested of MCP_AdaptiveMusic; the score changes on its next quantum.', state: 2, playing: true, clockBar: 12, clockBeat: 3, clockRunning: true, clockBpm: 120 },
    outputProps: {
      state: { type: 'number', description: 'The state requested.' }, playing: { type: 'boolean', description: 'Whether the music plays.' },
      clockBar: { type: 'number', description: 'The clock\'s bar at the request.' }, clockBeat: { type: 'number', description: 'And beat.' }, clockRunSeconds: { type: 'number', description: 'How long the clock has run.' },
      clockRunning: { type: 'boolean', description: 'Whether the clock runs, as the audio renderer last reported.' }, clockBpm: { type: 'number', description: 'Its tempo.' }, clockBarSeconds: { type: 'number', description: 'Its bar.' },
    },
    outputRequired: ['state'],
  }),
];

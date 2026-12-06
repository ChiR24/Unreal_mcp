/**
 * Loudness records: Sound Waves measured as broadcast measures them (EBU R128: loudness, loudness range, true peak),
 * judged against a ceiling and a target, and set to play at one loudness.
 * Native Domains/AudioAuthoring (McpLoudness, McpAudioLoudness).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const SOUND_PATHS = {
  type: 'array', minItems: 1, maxItems: 64, items: { type: 'string' },
  description: 'The Sound Waves, by asset path (1-64). A Sound Cue or MetaSound is refused with ASSET_NOT_FOUND naming it: measure the waves it plays.',
};
const FOLDER = { type: 'string', description: 'A content folder (e.g. /Game/Audio): every Sound Wave under it, subfolders included, at most 500 (truncated says when there were more); in place of soundPaths. A folder with none is INVALID_ARGUMENT.' };
const MAX_TRUE_PEAK = { type: 'number', minimum: -20, maximum: 6, description: 'The highest true peak a wave may reach through its Volume, in dBTP (default -1, the EBU R128 ceiling); over it the wave fails with true_peak_over.' };
const VERDICT_PROPS = {
  truncated: { type: 'boolean', description: 'path held more than 500 Sound Waves: only the first 500 were taken.' },
  wavesFound: { type: 'number', description: 'With truncated: how many Sound Waves path holds.' },
  failing: { type: 'number', description: 'How many waves fail a check (fails not empty).' },
  verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass when no wave fails a check.' },
};
const SOUNDS = {
  type: 'array', description: 'Each Sound Wave, in the order given.',
  items: { type: 'object', additionalProperties: false, properties: {
    soundPath: { type: 'string' },
    lufs: { type: 'number', description: 'Its integrated loudness in LUFS (EBU R128: K-weighted, gated at -70 LUFS and 10 LU under the mean), from its own samples.' },
    playsAtLufs: { type: 'number', description: 'The loudness it plays at through its Volume (lufs plus 20 log10 of the Volume).' },
    volume: { type: 'number', description: 'Its Volume (the wave\'s own gain, 1 as recorded).' },
    peakDb: { type: 'number', description: 'Its sample peak in dBFS.' },
    peakAtVolumeDb: { type: 'number', description: 'The sample peak through its Volume; above 0 it is louder than full scale before the mix.' },
    truePeakDb: { type: 'number', description: 'Its true peak in dBTP (ITU-R BS.1770: oversampled 4x under 96 kHz, 2x under 192 kHz, so it catches the inter-sample peaks a converter reaches that the sample peak misses).' },
    truePeakAtVolumeDb: { type: 'number', description: 'The true peak through its Volume, judged against maxTruePeakDb.' },
    clippedRuns: { type: 'number', description: 'Runs of 3 or more samples in a row flat at full scale: clipping baked into the recording, which no Volume undoes.' },
    loudnessRangeLu: { type: 'number', description: 'Its loudness range in LU (EBU Tech 3342: the spread between the 10th and 95th percentile of its 3 s windows); absent when it is too short to have one.' },
    fails: { type: 'array', items: { type: 'string' }, description: 'The checks it fails, each "kind: detail": true_peak_over (over maxTruePeakDb through its Volume), clipped (clippedRuns above 0), too_loud or too_quiet (measure_loudness with targetLufs: further than toleranceLu from it).' },
    note: { type: 'string', description: 'Silent, or under 400 ms of sound: it has no loudness (its Volume is left alone).' },
    saved: { type: 'boolean', description: 'normalize_loudness: the wave was saved.' },
  } },
};
const MONO = 'Mono counts one channel, as EBU R128 does, so a mono wave reads 3 LU under the same sound in stereo.';

export const LOUDNESS_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'measure_loudness', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring',
    editorStates: ['edit', 'pie', 'simulate'],
    summary: `Measure how loud Sound Waves are the way broadcast and streaming measure it: EBU R128 integrated loudness in LUFS from each wave's own samples (K-weighted, so a deep rumble counts less than speech at the same level; gated, so silences and quiet tails do not pull it down), the loudness each plays at through its Volume, its sample peak and true peak (oversampled), its loudness range, and runs of clipped samples; spreadLu says how far apart they play. Each wave is judged: true_peak_over past maxTruePeakDb (default -1 dBTP), clipped, and with targetLufs too_loud or too_quiet past toleranceLu; verdict is pass or fail. Give soundPaths, or path for every wave in a folder. A peak meter says how high a sound reaches, not how loud it sounds: two waves with the same peak can play 10 LU apart. ${MONO} Read only; normalize_loudness sets the Volumes.`,
    topics: ['loudness', 'lufs', 'how loud is a sound', 'compare sound levels', 'ebu r128', 'loudness of sound effects', 'which sound is louder'],
    whenToUse: [
      'Checking whether sound effects, dialogue or music play at consistent loudness before mixing.',
      'Checking a folder of sounds against a loudness target and a true-peak ceiling before shipping (a delivery spec, a platform requirement).',
      'Finding recordings that are clipped.',
      'Finding the sound that is far louder or quieter than its neighbours.',
    ],
    whenNotToUse: [
      'Making them play at one loudness: use normalize_loudness.',
      'Hearing whether a sound plays at all in the level: use play_sound with measure.',
    ],
    inputProps: {
      soundPaths: SOUND_PATHS,
      path: FOLDER,
      targetLufs: { type: 'number', minimum: -70, maximum: 0, description: 'The loudness each wave should play at, in LUFS; a wave further than toleranceLu from it fails with too_loud or too_quiet. Left out, loudness is not judged.' },
      toleranceLu: { type: 'number', minimum: 0, maximum: 20, description: 'How many LU from targetLufs a wave may play (default 1).' },
      maxTruePeakDb: MAX_TRUE_PEAK,
    },
    requiredOneOf: ['soundPaths', 'path'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'measure_loudness', soundPaths: ['/Game/Audio/SW_Jump', '/Game/Audio/SW_Coin'] },
    exampleOutput: {
      success: true, message: 'Measured 2 Sound Wave(s); they play 7.9 LU apart, and 1 fail the checks.', spreadLu: 7.9, failing: 1, verdict: 'fail',
      sounds: [{ soundPath: '/Game/Audio/SW_Jump.SW_Jump', lufs: -14.2, playsAtLufs: -14.2, volume: 1, peakDb: -0.3, peakAtVolumeDb: -0.3, truePeakDb: 0.4, truePeakAtVolumeDb: 0.4, clippedRuns: 0, fails: ['true_peak_over: 0.4 dBTP at its volume, over -1.0'] },
        { soundPath: '/Game/Audio/SW_Coin.SW_Coin', lufs: -22.1, playsAtLufs: -22.1, volume: 1, peakDb: -6.4, peakAtVolumeDb: -6.4, truePeakDb: -6.2, truePeakAtVolumeDb: -6.2, clippedRuns: 0, fails: [] }],
    },
    outputProps: { sounds: SOUNDS, spreadLu: { type: 'number', description: 'How many LU the loudest wave plays above the quietest (through their Volumes).' }, ...VERDICT_PROPS },
    outputRequired: ['sounds'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'normalize_loudness', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring',
    summary: `Make Sound Waves play at one loudness: each wave's EBU R128 integrated loudness is measured from its own samples (as measure_loudness does) and its Volume set so it plays at targetLufs, all in one undo step, each wave saved unless save is false. The samples stay as they are; peakAtVolumeDb says when a raised wave now peaks above full scale before the mix. A silent wave, or one under 400 ms of sound, keeps its Volume (note). Give soundPaths, or path for every wave in a folder. Each wave is then judged at its new Volume: true_peak_over past maxTruePeakDb (default -1 dBTP) and clipped; verdict is pass or fail. ${MONO} Refused, changing nothing: ASSET_NOT_FOUND (a path that is not a Sound Wave), ENGINE_CONTENT (an engine wave: duplicate it into /Game first).`,
    topics: ['normalize loudness', 'match sound levels', 'make sounds equally loud', 'balance sound effects', 'loudness normalization', 'set sounds to lufs'],
    whenToUse: [
      'Sound effects, dialogue lines or music tracks must play at one loudness (a mixing pass, imported packs at different levels).',
    ],
    whenNotToUse: [
      'Only reading how loud they are: use measure_loudness.',
      'Changing the loudness of a whole category at play time: use a Sound Class volume or a Sound Mix.',
    ],
    inputProps: {
      soundPaths: SOUND_PATHS,
      path: FOLDER,
      targetLufs: { type: 'number', minimum: -70, maximum: 0, description: 'The loudness each wave should play at, in LUFS (-23 is broadcast; games and streaming commonly sit around -14 to -18).' },
      maxTruePeakDb: MAX_TRUE_PEAK,
      save: { type: 'boolean', description: 'Save each changed wave (default true); false leaves the change in memory only.' },
    },
    required: ['targetLufs'], requiredOneOf: ['soundPaths', 'path'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'normalize_loudness', soundPaths: ['/Game/Audio/SW_Jump', '/Game/Audio/SW_Coin'], targetLufs: -18 },
    exampleOutput: {
      success: true, message: 'Set the Volume of 2 of 2 Sound Wave(s) to play at -18.0 LUFS.', spreadLu: 0, failing: 0, verdict: 'pass',
      sounds: [{ soundPath: '/Game/Audio/SW_Jump.SW_Jump', lufs: -14.2, playsAtLufs: -18, volume: 0.646, peakDb: -0.3, peakAtVolumeDb: -4.1, truePeakDb: 0.4, truePeakAtVolumeDb: -3.4, clippedRuns: 0, fails: [], saved: true },
        { soundPath: '/Game/Audio/SW_Coin.SW_Coin', lufs: -22.1, playsAtLufs: -18, volume: 1.603, peakDb: -6.4, peakAtVolumeDb: -2.3, truePeakDb: -6.2, truePeakAtVolumeDb: -2.1, clippedRuns: 0, fails: [], saved: true }],
    },
    outputProps: {
      sounds: SOUNDS,
      spreadLu: { type: 'number', description: 'How many LU apart the waves play now (0 when every one reached the target).' },
      ...VERDICT_PROPS,
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope, steps}; every Volume set is one step.' },
    },
    outputRequired: ['sounds'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'set_sound_volume', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring',
    summary: 'Make sounds louder or quieter: each Sound Wave\'s Volume (a MetaSound\'s too) or Sound Cue\'s Volume Multiplier set to volume (1 as recorded, 0.5 half, 0 silent) or changed by changeDb (6 is about twice as loud in level, -6 half; negative is quieter), every sound checked first, in one undo step, each saved unless save is false. The reply gives each one\'s volume before and after. To make several play at one loudness by ear, use normalize_loudness. Refused, changing nothing: ASSET_NOT_FOUND (not a Sound Wave, MetaSound or Sound Cue), ENGINE_CONTENT (an engine sound: duplicate it into /Game first), INVALID_ARGUMENT (both volume and changeDb; neither is MISSING_REQUIRED_ONEOF).',
    topics: ['make a sound louder or quieter', 'turn the music or a sound up or down', 'set sound volume'],
    whenToUse: ['A sound, a music track or a Sound Cue plays too loud or too quiet.'],
    whenNotToUse: ['Many sounds should play at one loudness: use normalize_loudness.', 'A whole category (music, effects) should change at play time: use a Sound Class or a Sound Mix.'],
    inputProps: {
      soundPaths: { type: 'array', minItems: 1, maxItems: 64, items: { type: 'string' }, description: 'The Sound Waves, MetaSounds or Sound Cues, by asset path (1-64).' },
      volume: { type: 'number', minimum: 0, maximum: 4, description: 'The volume to set: 1 as recorded, 0.5 half, 0 silent.' },
      changeDb: { type: 'number', minimum: -40, maximum: 24, description: 'How many dB louder each gets from where it is (negative is quieter); in place of volume.' },
      save: { type: 'boolean', description: 'Save each changed sound (default true); false leaves the change in memory only.' },
    },
    required: ['soundPaths'], requiredOneOf: ['volume', 'changeDb'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'set_sound_volume', soundPaths: ['/Game/Audio/SW_Music_Main'], changeDb: -6 },
    exampleOutput: { success: true, message: 'Set the volume of 1 sound(s).', sounds: [{ soundPath: '/Game/Audio/SW_Music_Main.SW_Music_Main', previousVolume: 1, volume: 0.501, saved: true }] },
    outputProps: {
      sounds: { type: 'array', description: 'Each sound changed.', items: { type: 'object', additionalProperties: false, properties: {
        soundPath: { type: 'string' }, previousVolume: { type: 'number' }, volume: { type: 'number' }, saved: { type: 'boolean' } } } },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope, steps}.' },
    },
    outputRequired: ['sounds'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'set_sound_looping', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring',
    summary: 'Make Sound Waves loop, or stop looping (looping false): each wave\'s Looping flag, which loops it wherever it is played by itself (play_sound, an Ambient Sound, a Blueprint\'s Play Sound), every wave checked first, in one undo step, each saved unless save is false. The reply gives each one\'s looping before and after. A Sound Cue loops through a Looping node in its graph (edit_sound_cue) and a MetaSound through its own graph, so both are refused. Refused, changing nothing: ASSET_NOT_FOUND (not a Sound Wave), INVALID_ARGUMENT (a Sound Cue or a MetaSound), ENGINE_CONTENT (an engine sound: duplicate it into /Game first).',
    topics: ['make the music loop', 'loop a sound or stop it looping', 'background music that repeats'],
    whenToUse: ['Music or an ambient sound should repeat by itself, or a sound that loops should play once.'],
    whenNotToUse: ['A Sound Cue should loop: add a Looping node with edit_sound_cue.', 'A sound should loop only while something happens: play it from a Blueprint and stop it with stop_sound.'],
    inputProps: {
      soundPaths: { type: 'array', minItems: 1, maxItems: 64, items: { type: 'string' }, description: 'The Sound Waves, by asset path (1-64).' },
      looping: { type: 'boolean', description: 'true (the default) loops each wave; false plays it once.' },
      save: { type: 'boolean', description: 'Save each changed sound (default true); false leaves the change in memory only.' },
    },
    required: ['soundPaths'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'set_sound_looping', soundPaths: ['/Game/Audio/SW_Music_Main'] },
    exampleOutput: { success: true, message: 'Set 1 sound(s) to loop.', sounds: [{ soundPath: '/Game/Audio/SW_Music_Main.SW_Music_Main', wasLooping: false, looping: true, saved: true }] },
    outputProps: {
      sounds: { type: 'array', description: 'Each sound changed.', items: { type: 'object', additionalProperties: false, properties: {
        soundPath: { type: 'string' }, wasLooping: { type: 'boolean' }, looping: { type: 'boolean' }, saved: { type: 'boolean' } } } },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope, steps}.' },
    },
    outputRequired: ['sounds'],
  }),
];

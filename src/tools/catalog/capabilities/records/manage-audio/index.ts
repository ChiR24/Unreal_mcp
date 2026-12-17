import { type CapabilityRecordSource } from '../../model.js';
import { AUDIO_AUTHORING_RECORDS } from './authoring.data.js';
import { ACOUSTICS_RECORDS } from './acoustics.js';
import { CONVOLUTION_REVERB_RECORDS } from './convolution-reverb.js';
import { IMPACT_SOUND_RECORDS } from './impact-sound.js';
import { ADAPTIVE_MUSIC_RECORDS } from './adaptive-music.js';
import { SOUNDSCAPE_RECORDS } from './soundscape.js';
import { SWEETENER_RECORDS } from './sweeteners.js';
import { ROOM_ACOUSTICS_RECORDS } from './room-acoustics.js';
import { LOUDNESS_RECORDS } from './loudness.js';
import { SUBTITLE_RECORDS } from './subtitles.js';
import { AUDIO_RUNTIME_RECORDS } from './runtime.data.js';
import { MANAGE_AUDIO_FOLDS } from '../folds/manage-audio.folds.js';
import { applyFolds } from '../shared/fold.js';

/** The authored records before folding; per-action contract tests pin these. */
export const MANAGE_AUDIO_UNFOLDED_SOURCES: readonly CapabilityRecordSource[] = [
  ...AUDIO_RUNTIME_RECORDS,
  ...AUDIO_AUTHORING_RECORDS,
  ...LOUDNESS_RECORDS,
  ...SUBTITLE_RECORDS,
  ...ACOUSTICS_RECORDS,
  ...ROOM_ACOUSTICS_RECORDS,
  ...CONVOLUTION_REVERB_RECORDS,
  ...IMPACT_SOUND_RECORDS,
  ...ADAPTIVE_MUSIC_RECORDS,
  ...SOUNDSCAPE_RECORDS,
  ...SWEETENER_RECORDS,
];

export const MANAGE_AUDIO_SOURCES: readonly CapabilityRecordSource[] = Object.freeze(applyFolds(MANAGE_AUDIO_UNFOLDED_SOURCES, MANAGE_AUDIO_FOLDS, 'manage_audio'));


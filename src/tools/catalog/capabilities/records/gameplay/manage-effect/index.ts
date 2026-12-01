import type { CapabilityRecordSource } from '../../../model.js';
import { EFFECT_RECORDS } from './effect.data.js';
import { JUICE_RECORDS } from './juice.data.js';
import { SPARSE_VOLUME_RECORDS } from './sparse-volume.data.js';
import { VERTEX_ANIMATION_RECORDS } from './vertex-animation.data.js';
import { applyFolds } from '../../shared/fold.js';
import { MANAGE_EFFECT_FOLDS } from '../../folds/manage-effect.folds.js';

/** The authored records before folding; per-action contract tests pin these. */
export const MANAGE_EFFECT_UNFOLDED_SOURCES: readonly CapabilityRecordSource[] = [
  ...EFFECT_RECORDS,
  ...JUICE_RECORDS,
  ...SPARSE_VOLUME_RECORDS,
  ...VERTEX_ANIMATION_RECORDS,
];

export const MANAGE_EFFECT_SOURCES: readonly CapabilityRecordSource[] = applyFolds(MANAGE_EFFECT_UNFOLDED_SOURCES, MANAGE_EFFECT_FOLDS, 'manage_effect');

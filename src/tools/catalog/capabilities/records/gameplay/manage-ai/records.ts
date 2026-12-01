/**
 * manage_ai capability record catalog: 86 authored CapabilityRecordSource
 * entries (add 16, companion 2, configure 17, create/read 18, set 15, squad tactics 2, stealth 2, verify 2, flow field 2,
 * racing line 2, crowd 4, traversal 2, playtest 2), folded by
 * MANAGE_AI_FOLDS into MANAGE_AI_SOURCES. The authored count is pinned by
 * manage-ai-records.test.ts.
 */
import type { CapabilityRecordSource } from '../../../model.js';

import { AI_ADD_RECORDS } from './add-actions.data.js';
import { AI_COMPANION_RECORDS } from './companion.data.js';
import { AI_CONFIGURE_RECORDS } from './configure-actions.data.js';
import { AI_CREATE_READ_RECORDS } from './create-read-actions.data.js';
import { AI_SET_RECORDS } from './set-actions.data.js';
import { AI_SQUAD_TACTICS_RECORDS } from './squad-tactics.data.js';
import { AI_STEALTH_RECORDS } from './stealth.data.js';
import { AI_VERIFY_RECORDS } from './verify-actions.data.js';
import { AI_FLOW_FIELD_RECORDS } from './flow-field.data.js';
import { AI_RACING_LINE_RECORDS } from './racing-line.data.js';
import { AI_CROWD_RECORDS } from './crowd.data.js';
import { AI_TRAVERSAL_RECORDS } from './traversal.data.js';
import { AI_PLAYTEST_RECORDS } from './playtest.data.js';
import { applyFolds } from '../../shared/fold.js';
import { MANAGE_AI_FOLDS } from '../../folds/manage-ai.folds.js';

/** The authored records before folding; per-action contract tests pin these. */
export const MANAGE_AI_UNFOLDED_SOURCES: readonly CapabilityRecordSource[] = [
  ...AI_ADD_RECORDS,
  ...AI_COMPANION_RECORDS,
  ...AI_CONFIGURE_RECORDS,
  ...AI_CREATE_READ_RECORDS,
  ...AI_SET_RECORDS,
  ...AI_SQUAD_TACTICS_RECORDS,
  ...AI_STEALTH_RECORDS,
  ...AI_VERIFY_RECORDS,
  ...AI_FLOW_FIELD_RECORDS,
  ...AI_RACING_LINE_RECORDS,
  ...AI_CROWD_RECORDS,
  ...AI_TRAVERSAL_RECORDS,
  ...AI_PLAYTEST_RECORDS,
];

export const MANAGE_AI_SOURCES: readonly CapabilityRecordSource[] = applyFolds(MANAGE_AI_UNFOLDED_SOURCES, MANAGE_AI_FOLDS, 'manage_ai');

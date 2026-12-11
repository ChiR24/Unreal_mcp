/**
 * system_control capability record catalog.
 */
import { type CapabilityRecordSource } from '../../model.js';

import { BUDGET_RECORDS } from './budgets.js';
import { CONSOLE_RECORDS } from './console.js';
import { CPP_SOURCE_RECORDS } from './cpp-source.js';
import { GAME_FEATURE_RECORDS } from './game-features.js';
import { INSIGHTS_RECORDS } from './insights.js';
import { LEDGER_RECORDS } from './ledger.js';
import { RELOAD_RECORDS } from './reload.js';
import { RESIDENCY_RECORDS } from './residency.js';
import { RESULT_RECORDS } from './results.js';
import { REPROVE_RECORDS } from './reprove.js';
import { SWARM_RECORDS } from './swarm.js';
import { PERFORMANCE_RECORDS } from './performance.js';
import { PLUGIN_RECORDS } from './plugins.js';
import { RECIPE_RECORDS } from './recipes.js';
import { SAVE_SYSTEM_RECORDS } from './save-system.js';
import { SCRIPT_RECORDS } from './scripts.js';
import { SYSTEM_OPS_RECORDS } from './system-ops.js';
import { PLATFORM_READINESS_RECORDS } from './platform-readiness.js';
import { UGC_PACK_RECORDS } from './ugc-packs.js';
import { WIDGET_AUDIO_VIEWPORT_RECORDS } from './widget-audio-viewport.js';
import { WRITE_CONTRACT_RECORDS } from './write-contracts.js';
import { applyFolds } from '../shared/fold.js';
import { SYSTEM_CONTROL_FOLDS } from '../folds/system-control.folds.js';

/** The authored records before folding; per-action contract tests pin these. */
export const SYSTEM_CONTROL_UNFOLDED_SOURCES: readonly CapabilityRecordSource[] = [
  ...CONSOLE_RECORDS,
  ...PERFORMANCE_RECORDS,
  ...BUDGET_RECORDS,
  ...RESIDENCY_RECORDS,
  ...SYSTEM_OPS_RECORDS,
  ...CPP_SOURCE_RECORDS,
  ...SAVE_SYSTEM_RECORDS,
  ...PLUGIN_RECORDS,
  ...GAME_FEATURE_RECORDS,
  ...UGC_PACK_RECORDS,
  ...PLATFORM_READINESS_RECORDS,
  ...SCRIPT_RECORDS,
  ...RECIPE_RECORDS,
  ...INSIGHTS_RECORDS,
  ...LEDGER_RECORDS,
  ...RESULT_RECORDS,
  ...RELOAD_RECORDS,
  ...REPROVE_RECORDS,
  ...SWARM_RECORDS,
  ...WIDGET_AUDIO_VIEWPORT_RECORDS,
  ...WRITE_CONTRACT_RECORDS,
];

export const SYSTEM_CONTROL_SOURCES: readonly CapabilityRecordSource[] = applyFolds(SYSTEM_CONTROL_UNFOLDED_SOURCES, SYSTEM_CONTROL_FOLDS, 'system_control');


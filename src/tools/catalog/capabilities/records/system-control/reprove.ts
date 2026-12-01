/**
 * system_control reprove: the audits a caller ran, run again only where a change since their last run touched what
 * they read (differential re-proof). The plugin's Domains/SystemControl/Reprove holds the footprints and the runner.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const ROW = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;

export const REPROVE_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'system_control',
    action: 'reprove',
    domain: 'project',
    family: 'audit',
    editorStates: ['edit'],
    topics: ['re-run audits', 'incremental audit', 'what did my change break', 'audit again after a change', 'differential re-proof', 'new and resolved findings'],
    summary: 'Run the audits again, but only those a change since their last run touched, and answer each with the findings that are new and the ones that went. ' +
      'An audit\'s footprint is what it reads: the level\'s actors, what those actors draw with, assets of some classes under a folder, the one asset it judges and all that asset uses, files beside the assets, or live state no change record carries (audit_rendering, audit_budgets: always run). ' +
      'Changes are the change journal\'s (actors and packages, by whoever made them); a changed package reaches an audit through the asset registry\'s referencers, so an edited texture re-runs the audits of the materials and levels using it. ' +
      'audits names the calls ({capability, params}); omitted, every audit this caller reproved before and its recent audit calls. Each runs as a direct execute would (schema, scope, paths). ' +
      'The first reprove of an audit runs it and keeps its findings (compared with the reply of the recent call it came from, when there is one); later ones reuse it while nothing it reads changed. Kept in memory: an editor restart runs each once again.',
    whenToUse: ['After an edit, to learn which audit findings it added or cleared without re-running every audit.', 'Keeping a set of audits green while working, cheaply.'],
    whenNotToUse: ['One audit is wanted now regardless of changes: call it directly (or force).', 'The change history itself is wanted: use inspect changes.'],
    inputProps: {
      audits: {
        type: 'array',
        description: 'The audit calls to reprove, each {capability, params} as for execute (asset.audit_project, control_actor.audit_placement, ...).',
        items: {
          type: 'object', additionalProperties: false, required: ['capability'],
          properties: { capability: { type: 'string' }, params: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
        },
      },
      force: { type: 'boolean', description: 'Run every audit named even if nothing it reads changed.' },
    },
    required: [],
    outputProps: {
      audits: {
        type: 'array',
        description: 'Per audit: capability, params, status (reran, reused, deferred: it answers on a later tick and the next reprove collects it, timed to its reply; failed, which a deferred audit with no reply 30 minutes after it started becomes, errorCode NO_REPLY), why (the change that touched it), findings (count), newCount, resolvedCount, new and resolved (up to 50 rows each), ms, errorCode and error.',
        items: ROW,
      },
      reran: { type: 'integer' },
      reused: { type: 'integer' },
      deferred: { type: 'integer' },
      failed: { type: 'integer' },
      msRun: { type: 'number', description: 'Time spent running audits now.' },
      msSaved: { type: 'number', description: 'What the reused audits took when they last ran.' },
      journalSeq: { type: 'integer', description: 'The change journal\'s sequence now: later changes are judged from here.' },
    },
    outputRequired: ['audits', 'reran', 'reused'],
    effect: 'read',
    dispatchAction: 'reprove',
    exampleInput: { action: 'reprove' },
    exampleOutput: {
      success: true, message: '1 audit(s) run again, 2 reused, 0 deferred, 0 failed.',
      audits: [
        { capability: 'control_actor.audit_placement', params: {}, status: 'reran', why: 'the actor /Game/Maps/Hub.Hub:PersistentLevel.Crate_3 changed', findings: 4, newCount: 1, resolvedCount: 0, new: [{ actor: 'Crate_3', issue: 'floating', gapCm: 22 }], resolved: [], ms: 380 },
        { capability: 'manage_effect.audit_niagara', params: { path: '/Game/FX' }, status: 'reused', why: 'no change since its last run touched what it reads', findings: 2 },
        { capability: 'manage_networking.audit_input', params: {}, status: 'reused', why: 'no change since its last run touched what it reads', findings: 0 },
      ],
      reran: 1, reused: 2, deferred: 0, failed: 0, msRun: 380, msSaved: 9400, journalSeq: 812,
    },
  }),
];

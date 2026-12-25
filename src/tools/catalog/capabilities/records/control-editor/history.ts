/**
 * Undo/redo history records: undo, redo, restore_point.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const F = 'history';
const D = 'editor';

// undo counts its steps, restore_point lists them, so steps has no one type.
const STEP_OUT = {
  command: { type: 'string', description: 'Undo or Redo.' },
  transaction: { type: 'string', description: 'The title of the step taken back or made again.' },
  steps: { description: 'undo and redo: how many steps the call took, when more than one. restore_point: the steps since it, newest first, each {title, byMcp}.' },
};

export const HISTORY_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_editor', action: 'undo', domain: D, family: F,
    topics: ['undo last change', 'revert last action', 'ctrl z', 'undo last edit', 'take back the last action'],
    summary: 'Undo the last editor transaction, with every other step its call left; the reply names it, and NOTHING_TO_UNDO means there was none. The history is every caller\'s: a caller held to paths undoes only a step its own calls made that changes nothing outside its paths (PATH_NOT_PERMITTED otherwise, naming nothing of another\'s step). From UE 5.7 a step the enum editor made is refused (UNDO_WOULD_CRASH): it holds the enum\'s saved state, and applying it crashes the editor; enum edits through this server undo and redo.',
    whenToUse: ['The most recent editor action must be reversed.'],
    whenNotToUse: ['There is nothing to undo.'],
    inputProps: {},
    required: [],
    effect: 'write',
   
    outputProps: STEP_OUT,
    exampleInput: { action: 'undo' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'redo', domain: D, family: F,
    summary: 'Redo the last undone editor transaction, with every other step of its call; the reply names it, and NOTHING_TO_REDO means there was none. A caller held to paths redoes only a step its own calls made that changes nothing outside its paths (PATH_NOT_PERMITTED otherwise, naming nothing of another\'s step). From UE 5.7 a step the enum editor made is refused (UNDO_WOULD_CRASH): it holds the enum\'s saved state, and applying it crashes the editor; enum edits through this server undo and redo.',
    whenToUse: ['A previously undone action must be re-applied.'],
    whenNotToUse: ['There is nothing to redo.'],
    inputProps: {},
    required: [],
    effect: 'write',
   
    outputProps: STEP_OUT,
    exampleInput: { action: 'redo' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'restore_point', domain: D, family: F,
    topics: ['restore point', 'roll back my changes', 'undo everything since', 'savepoint', 'try and revert'],
    summary: 'Mark a restore point to roll the editor back to, undoing only what calls through this server changed, chosen by op. Each caller has a restore point of its own: begin opens it (one at a time; label names it); status lists the editor\'s transactions since it, newest first, each with byMcp, and the assets created, removed or saved since (assetsCreated, assetsRemoved, packagesSaved); to a caller held to paths it lists only its own steps (stepsByOthers says another caller\'s or the user\'s lies since) and its own content, and its rollback undoes only its own steps; rollback undoes every step since it and refuses before undoing anything when a step was not made through this server (USER_STEP_SINCE_RESTORE_POINT names it) or the editor\'s history was cleared since (UNDO_HISTORY_CLEARED: a Blueprint compile or a level load clears it), or, from UE 5.7, a step the enum editor made (UNDO_WOULD_CRASH: undoing it crashes the editor); end closes it. Undo deletes no created asset and restores no saved file: status and rollback list them, and cleanupCall is the manage_asset bulk_delete of the assets calls through this server created that are still there, ready to send (it asks for consent); an asset made by hand in the editor is listed but never in it. A rollback is refused while Play runs (PIE_ACTIVE).',
    whenToUse: ['A multi-step change may need throwing away: begin first, rollback if the result is wrong.', 'Before trying an approach that touches many actors or assets.'],
    whenNotToUse: ['Only the last step must be reversed (use undo).'],
    inputProps: {
      op: { type: 'string', enum: ['begin', 'status', 'rollback', 'end'], description: 'begin opens the restore point, status lists what changed since it (the default), rollback undoes it, end closes it.' },
      label: { type: 'string', description: 'Name for the restore point (begin); default restore point.' },
    },
    required: [],
    effect: 'write',
    outputProps: {
      label: { type: 'string', description: 'The name of the restore point.' },
      historyIntact: { type: 'boolean', description: 'status: whether every step since it can still be undone.' },
      undone: { type: 'array', items: { type: 'string' }, description: 'rollback: the titles of the steps it undid, newest first.' },
      assetsCreated: { type: 'array', items: { type: 'string' }, description: 'status: assets made since it, which a rollback does not remove.' },
      assetsRemoved: { type: 'array', items: { type: 'string' }, description: 'status: assets removed since it, which a rollback does not bring back.' },
      packagesSaved: { type: 'array', items: { type: 'string' }, description: 'status: packages saved since it.' },
      steps: STEP_OUT.steps,
    },
    exampleInput: { action: 'restore_point', op: 'begin', label: 'before lighting pass' },
  }),
];

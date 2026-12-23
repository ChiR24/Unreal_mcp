/**
 * The receipt ledger: every execute that reaches the editor, and every call the policy gate refuses, appended to
 * Saved/EngineWire/Ledger/receipts.log under a BLAKE3 Merkle tree (RFC 6962 shape). The plugin's MCP/Ledger holds the
 * log, Foundation/Ledger the tree, Domains/SystemControl/Ledger these handlers.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const PT = 'system_control';
const DOM = 'security';
const FAM = 'ledger';
const ALL_STATES = ['edit', 'pie', 'simulate'] as const;
const HEX64 = { type: 'string', maxLength: 64 } as const;
const HEX_LIST = { type: 'array', items: { type: 'string' } } as const;

const LEDGER_SHAPE =
  'Each line is the leaf hash, a tab, and the entry as canonical JSON (keys sorted): index, time, principal, capability, tool, action, effect, status (ok, error, refused), errorCode, correlationId, paramKeys, params (BLAKE3 of the call\'s own 64-hex-digit nonce followed by the canonical JSON of the parameters it sent: their values never enter the log, and only the caller, given the nonce, can check them against it) and receipt (BLAKE3 of the receipt). ' +
  'A leaf is BLAKE3(0x00 || entry bytes), an inner node BLAKE3(0x01 || left || right), split at the largest power of two as RFC 6962 does. Every execute result carries ledger {index, size, root, paramsNonce} in its _meta (dev.enginewire/ledger), for the client to keep: one root kept can later have any edit, removal or reordering of what came before it shown. ' +
  'Every editor of the project writes the one log, in turn, each entry at the position it names, whichever editor wrote it.';

const SUMMARY_OUT = {
  path: { type: 'string', description: 'The log file, absolute.' },
  size: { type: 'integer', description: 'Entries on disk.' },
  root: { type: 'string', description: 'The Merkle root of the entries as they read now (64 hex digits).' },
  liveSize: { type: 'integer', description: 'Entries this editor holds in its own head: all it loaded and appended, and those the project\'s other editors appended since.' },
  liveRoot: { type: 'string', description: 'The root of this editor\'s own head: what the last result it sent named.' },
  valid: { type: 'boolean', description: 'False when an entry no longer matches its leaf, entries were removed or reordered, the disk no longer gives the head this editor holds, head.json is ahead of the log, or (verify_ledger) the anchor is not a prefix.' },
  firstBadIndex: { type: 'integer', description: 'The first entry found wrong, when one is.' },
  problem: { type: 'string', description: 'What broke, in words, when valid is false.' },
  tornEntries: { type: 'array', items: { type: 'integer' }, description: 'Entries a full disk cut short before the ledger took such writes back off: the tree holds them as the bytes that reached the disk, so they still check against the root, but they are not whole entries. A line where such an entry ran into the next one gets its newline back the first time the log is checked.' },
} as const;

export const LEDGER_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: PT,
    action: 'verify_ledger',
    domain: DOM,
    family: FAM,
    editorStates: ALL_STATES,
    topics: ['verify the audit log', 'tamper evident log', 'was the receipt log changed', 'merkle root', 'audit trail integrity'],
    summary: `Re-read the receipt ledger from disk and judge it: every entry against its leaf hash, every index in order, the tree head against the one this editor holds and against head.json (a cut tail). With anchorSize and anchorRoot (the size and root an earlier verify_ledger answered, or a result's ledger block), also prove that head is a prefix of the log now: anchor.consistent with the RFC 6962 consistency proof. ${LEDGER_SHAPE} Read only.`,
    whenToUse: [
      'Checking nobody edited, removed or reordered what agents did in this project.',
      'Proving a receipt kept from earlier is still part of the history (anchor).',
    ],
    whenNotToUse: ['Reading the entries themselves: use read_ledger.', 'An inclusion proof for one entry: use prove_ledger.'],
    inputProps: {
      anchorSize: { type: 'integer', minimum: 1, description: 'The size of a head you kept: size of an earlier verify_ledger or read_ledger, or of a result\'s ledger block. Needs anchorRoot.' },
      anchorRoot: { ...HEX64, description: 'The root of that same head, 64 hex digits. Needs anchorSize.' },
    },
    required: [],
    outputProps: {
      ...SUMMARY_OUT,
      anchor: {
        type: 'object',
        additionalProperties: false,
        properties: {
          size: { type: 'integer' }, root: { type: 'string' },
          consistent: { type: 'boolean', description: 'True: the first size entries on disk still give root.' },
          proof: { ...HEX_LIST, description: 'The consistency proof from the anchor to the head now (RFC 9162 2.1.4), to check yourself.' },
        },
        description: 'The anchor judged, when one was sent.',
      },
    },
    outputRequired: ['path', 'size', 'root', 'valid'],
    effect: 'read',
    dispatchAction: 'verify_ledger',
    exampleInput: { action: 'verify_ledger', anchorSize: 120, anchorRoot: '9f0c2a1e5d7b44c0a8e1f3b62d9c7e10b4a5f6c7d8e9f0a1b2c3d4e5f6a7b8c9' },
    exampleOutput: {
      success: true, message: 'The ledger holds 314 entries and reads intact (root 1c8e0b7d5a3f2e19). The anchor (120 entries) is a prefix of it: nothing before it changed.',
      path: 'C:/Projects/MyGame/Saved/EngineWire/Ledger/receipts.log', size: 314, root: '1c8e0b7d5a3f2e19aa0b6c4d2e8f1a3b5c7d9e0f2a4b6c8d0e1f3a5b7c9d1e2f', valid: true,
      anchor: { size: 120, root: '9f0c2a1e5d7b44c0a8e1f3b62d9c7e10b4a5f6c7d8e9f0a1b2c3d4e5f6a7b8c9', consistent: true, proof: ['3a7d…'] },
    },
  }),
  buildCoreRecord({
    parentTool: PT,
    action: 'prove_ledger',
    domain: DOM,
    family: FAM,
    editorStates: ALL_STATES,
    topics: ['ledger inclusion proof', 'prove a receipt is in the log', 'consistency proof', 'audit proof'],
    summary: `Proofs from the receipt ledger against its head as it reads now, to check without reading the log: index gives the entry at that position, its leaf and its inclusion proof (RFC 9162 2.1.3: each sibling hash from the leaf up to the root); fromSize gives the root the log had at that size and the consistency proof from it to now (2.1.4). Send either or both. ${LEDGER_SHAPE} Read only. OUT_OF_RANGE when index or fromSize is beyond the log.`,
    whenToUse: ['Showing a third party that a call is recorded, with log2(n) hashes instead of the log.', 'Getting the proof an earlier head grew into the current one.'],
    whenNotToUse: ['Just checking the ledger is intact: use verify_ledger.'],
    inputProps: {
      index: { type: 'integer', minimum: 0, description: 'The entry to prove: index in read_ledger, or in the ledger block of its result.' },
      fromSize: { type: 'integer', minimum: 1, description: 'An earlier size to prove consistency from.' },
    },
    required: [],
    requiredOneOf: ['index', 'fromSize'],
    outputProps: {
      ...SUMMARY_OUT,
      entry: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The entry at index as written, with position and leaf.' },
      inclusion: { ...HEX_LIST, description: 'Its inclusion proof.' },
      fromSize: { type: 'integer' },
      fromRoot: { type: 'string', description: 'The root of the first fromSize entries.' },
      consistency: { ...HEX_LIST, description: 'The consistency proof from fromSize to size.' },
    },
    outputRequired: ['size', 'root'],
    effect: 'read',
    dispatchAction: 'prove_ledger',
    exampleInput: { action: 'prove_ledger', index: 41 },
    exampleOutput: { success: true, message: 'Proofs against the head of 314 entries (root 1c8e0b7d5a3f2e19). Inclusion of entry 41: leaf, then each sibling hash up to the root.', size: 314, root: '1c8e…', inclusion: ['5b1f…', '07aa…'] },
  }),
  buildCoreRecord({
    parentTool: PT,
    action: 'read_ledger',
    domain: DOM,
    family: FAM,
    editorStates: ALL_STATES,
    topics: ['audit log', 'who did what', 'read the receipt log', 'agent activity history', 'refused calls'],
    summary: `Read the receipt ledger's entries, newest first, filtered by capability (an id, or its last part: spawn), principal and status (ok, error, refused): offset skips that many matches, limit (default 50, at most 500) caps the page; matched counts them all. Each entry comes with its position and leaf. ${LEDGER_SHAPE} Principals are named as the receipts name them (a profile or token label, never a secret). Read only.`,
    whenToUse: ['Finding what an agent did, or which calls the policy refused.', 'Auditing a session by principal.'],
    whenNotToUse: ['Undoing what was done: the ledger records, it does not restore.'],
    inputProps: {
      offset: { type: 'integer', minimum: 0, description: 'Matches to skip, counting back from the newest.' },
      limit: { type: 'integer', minimum: 1, maximum: 500, description: 'Entries to return (default 50).' },
      capability: { type: 'string', maxLength: 128, description: 'Only this capability (control_actor.spawn) or action (spawn).' },
      principal: { type: 'string', maxLength: 256, description: 'Only this principal, as entries name it.' },
      status: { type: 'string', enum: ['ok', 'error', 'refused'], description: 'Only calls that ended so.' },
    },
    required: [],
    outputProps: {
      ...SUMMARY_OUT,
      entries: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'The page of entries, newest first.' },
      matched: { type: 'integer', description: 'Entries the filters match in all.' },
    },
    outputRequired: ['entries', 'matched', 'valid'],
    effect: 'read',
    dispatchAction: 'read_ledger',
    exampleInput: { action: 'read_ledger', status: 'refused', limit: 20 },
    exampleOutput: { success: true, message: '2 of 2 matching entries (newest first) from a ledger of 314.', matched: 2, valid: true, entries: [{ index: 300, capability: 'system_control.execute_python', status: 'refused', errorCode: 'CONSENT_REQUIRED' }] },
  }),
];

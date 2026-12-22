#!/usr/bin/env node
// system_control's agent bookkeeping: lease, branch, agent_changes, rollback_agent, reprove, and the receipt ledger
// (read_ledger, verify_ledger, prove_ledger). A lease is taken on a folder and an actor, listed and released by id; a
// branch is opened, an actor spawned in it, shelved off the level and merged back, and a second branch discarded, each
// out-of-order step refused with its code; a branch still shelves after its caller merged another over the same actor; an agent with no changes on record has nothing to roll back; reprove runs a
// placement audit again on force and again after the level changed; and the ledger is read by capability, status and
// principal, verified against a head kept from an earlier read, and proved for one entry and from that head.
// (tests/mcp-tools/core/agent-ledger.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/AgentLedger_${ts}`;
const ACTOR = `MCP_ALCrate_${ts}`;
const ACTOR_TWO = `MCP_ALCrateTwo_${ts}`;
const BRANCH_ACTOR = `MCP_ALBranchCrate_${ts}`;
const LATE_ACTOR = `MCP_ALLateCrate_${ts}`;
const BRANCH = `mcp-branch-${ts}`;
const SCRAP = `mcp-scrap-${ts}`;
const MOVED = `mcp-moved-${ts}`;
const OPEN = `mcp-open-${ts}`;
const NOTE = `MCP lease ${ts}`;
const NO_AGENT = `MCP_NoAgent_${ts}`;
const R = 'structuredContent.result';
const ZERO_ROOT = '0'.repeat(64);
const PLACEMENT = { capability: 'control_actor.audit_placement', params: {} };
const cube = (actorName, x) => ({ action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName, location: { x, y: 2400, z: 100 } });

const testCases = [
  // The swarm follows level content only (not an untitled /Temp level), so the suite works in a saved level of its own.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: 'L_AgentLedger', levelPath: FOLDER, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  // === LEDGER === every call this suite makes is an entry: two ok spawns, and a spawn refused for its taken name.
  { scenario: 'Setup: a crate', toolName: 'control_actor', arguments: cube(ACTOR, 0), expected: 'success' },
  { scenario: 'Setup: another crate', toolName: 'control_actor', arguments: cube(ACTOR_TWO, 200), expected: 'success' },
  { scenario: 'Setup: a third crate under the first one\'s name, refused', toolName: 'control_actor', arguments: cube(ACTOR, 300), expected: 'error|ACTOR_NAME_TAKEN' },
  { scenario: 'READ: read_ledger the newest refused spawn', toolName: 'system_control', arguments: { action: 'read_ledger', capability: 'spawn', status: 'error', limit: 1 }, expected: 'success',
    captureResult: { key: 'principal', fromField: 'result.entries.0.principal' }, assertions: [
      { path: `${R}.entries`, length: 1, label: 'limit 1' },
      { path: `${R}.entries.0.status`, equals: 'error', label: 'only calls that ended in an error' },
      { path: `${R}.entries.0.errorCode`, equals: 'ACTOR_NAME_TAKEN', label: 'the name taken, newest first' },
      { path: `${R}.entries.0.capability`, includes: 'spawn', label: 'the capability by its last part' },
      { path: `${R}.entries.0.leaf`, exists: true, label: 'with its leaf' },
      { path: `${R}.valid`, equals: true, label: 'the ledger reads intact' },
    ] },
  { scenario: 'READ: read_ledger the caller\'s ok spawns, skipping the newest', toolName: 'system_control', arguments: { action: 'read_ledger', capability: 'spawn', status: 'ok', principal: '${captured:principal}', offset: 1, limit: 1 }, expected: 'success', assertions: [
    { path: `${R}.entries`, length: 1, label: 'one row after the one skipped' },
    { path: `${R}.matched`, gte: 1, label: 'all the matches counted' },
    { path: `${R}.entries.0.status`, equals: 'ok', label: 'ended ok' },
  ] },
  { scenario: 'READ: read_ledger of a principal that made no call', toolName: 'system_control', arguments: { action: 'read_ledger', principal: `nobody_${ts}` }, expected: 'success', assertions: [
    { path: `${R}.matched`, equals: 0, label: 'nothing matches' },
    { path: `${R}.entries`, length: 0, label: 'no rows' },
  ] },
  { scenario: 'READ: verify_ledger', toolName: 'system_control', arguments: { action: 'verify_ledger' }, expected: 'success',
    captureResult: [{ key: 'size', fromField: 'result.size' }, { key: 'root', fromField: 'result.root' }], assertions: [
      { path: `${R}.valid`, equals: true, label: 'intact' },
      { path: `${R}.size`, gte: 3, label: 'this suite\'s calls are on it' },
      { path: `${R}.path`, includes: 'receipts.log', label: 'the log file named' },
      { path: `${R}.anchor`, exists: false, label: 'no anchor sent, none judged' },
    ] },
  { scenario: 'READ: verify_ledger against the head read before', toolName: 'system_control', arguments: { action: 'verify_ledger', anchorSize: '${captured:size}', anchorRoot: '${captured:root}' }, expected: 'success', assertions: [
    { path: `${R}.anchor.consistent`, equals: true, label: 'the earlier head is a prefix of the log now' },
    { path: `${R}.anchor.proof`, exists: true, label: 'with its consistency proof' },
    { path: `${R}.valid`, equals: true, label: 'still intact' },
  ] },
  { scenario: 'READ: verify_ledger against a head the log never had', toolName: 'system_control', arguments: { action: 'verify_ledger', anchorSize: 1, anchorRoot: ZERO_ROOT }, expected: 'success', assertions: [
    { path: `${R}.anchor.consistent`, equals: false, label: 'not a prefix' },
    { path: `${R}.valid`, equals: false, label: 'so the ledger is judged not valid against it' },
  ] },
  { scenario: 'ERROR: verify_ledger with an anchorSize and no anchorRoot', toolName: 'system_control', arguments: { action: 'verify_ledger', anchorSize: 1 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: verify_ledger with an anchorRoot that is no hex', toolName: 'system_control', arguments: { action: 'verify_ledger', anchorSize: 1, anchorRoot: 'not-a-root' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'READ: prove_ledger the first entry and from the head read before', toolName: 'system_control', arguments: { action: 'prove_ledger', index: 0, fromSize: '${captured:size}' }, expected: 'success', assertions: [
    { path: `${R}.entry.position`, equals: 0, label: 'the entry at index 0' },
    { path: `${R}.entry.leaf`, exists: true, label: 'with its leaf' },
    { path: `${R}.inclusion`, exists: true, label: 'its inclusion proof' },
    { path: `${R}.fromRoot`, exists: true, label: 'the root the log had at that size' },
    { path: `${R}.consistency`, exists: true, label: 'and the consistency proof from it' },
  ] },
  { scenario: 'ERROR: prove_ledger an index past the log', toolName: 'system_control', arguments: { action: 'prove_ledger', index: 2000000000 }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: prove_ledger a fromSize past the log', toolName: 'system_control', arguments: { action: 'prove_ledger', fromSize: 2000000000 }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: prove_ledger with neither index nor fromSize', toolName: 'system_control', arguments: { action: 'prove_ledger' }, expected: 'error' },

  // === LEASE ===
  { scenario: 'READ: lease lists by default', toolName: 'system_control', arguments: { action: 'lease' }, expected: 'success', assertions: [
    { path: `${R}.leases`, exists: true, label: 'the leases in force' },
    { path: `${R}.caller`, exists: true, label: 'and who asked' },
  ] },
  { scenario: 'ACTION: lease acquire a folder and an actor', toolName: 'system_control', arguments: { action: 'lease', op: 'acquire', targets: [FOLDER, `actor:${ACTOR}`], seconds: 120, note: NOTE }, expected: 'success',
    captureResult: { key: 'leaseId', fromField: 'result.lease.id' }, assertions: [
      { path: `${R}.lease.note`, equals: NOTE, label: 'what it is for' },
      { path: `${R}.lease.targets`, length: 2, label: 'both targets' },
      { path: `${R}.lease.secondsLeft`, lte: 120, label: 'for the seconds asked' },
      { path: `${R}.lease.secondsLeft`, gte: 100, label: 'not the default 300' },
    ] },
  { scenario: 'ERROR: lease acquire with no target it can name', toolName: 'system_control', arguments: { action: 'lease', op: 'acquire', targets: ['Game'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'READ: lease list holds it', toolName: 'system_control', arguments: { action: 'lease', op: 'list' }, expected: 'success', assertions: [
    { path: `${R}.leases`, includesObject: { note: NOTE }, label: 'the lease taken' },
  ] },
  { scenario: 'ACTION: lease release by id', toolName: 'system_control', arguments: { action: 'lease', op: 'release', id: '${captured:leaseId}' }, expected: 'success', assertions: [
    { path: `${R}.released`, equals: 1, label: 'that lease ended' },
  ] },
  { scenario: 'ACTION: lease release the same id again', toolName: 'system_control', arguments: { action: 'lease', op: 'release', id: '${captured:leaseId}' }, expected: 'success', assertions: [
    { path: `${R}.released`, equals: 0, label: 'nothing left to end' },
  ] },

  // === BRANCH ===
  { scenario: 'ERROR: branch with no name', toolName: 'system_control', arguments: { action: 'branch', op: 'begin' }, expected: 'error|MISSING_REQUIRED_PARAMETER' },
  { scenario: 'ACTION: branch begin', toolName: 'system_control', arguments: { action: 'branch', op: 'begin', name: BRANCH }, expected: 'success', assertions: [
    { path: `${R}.branch`, equals: BRANCH, label: 'the branch opened' },
    { path: `${R}.agent`, exists: true, label: 'for its caller' },
  ] },
  { scenario: 'ERROR: branch begin a name already open', toolName: 'system_control', arguments: { action: 'branch', op: 'begin', name: BRANCH }, expected: 'error|BRANCH_EXISTS' },
  { scenario: 'ERROR: branch merge before it is shelved', toolName: 'system_control', arguments: { action: 'branch', op: 'merge', name: BRANCH }, expected: 'error|BRANCH_NOT_SHELVED' },
  { scenario: 'Setup: a crate spawned in the branch', toolName: 'control_actor', arguments: cube(BRANCH_ACTOR, 400), expected: 'success' },
  { scenario: 'READ: agent_changes', toolName: 'system_control', arguments: { action: 'agent_changes' }, expected: 'success', assertions: [
    { path: `${R}.agents`, minLength: 1, label: 'this caller changed content' },
    { path: `${R}.agents.0.actorsSpawned`, exists: true, label: 'counted by kind' },
  ] },
  { scenario: 'ACTION: branch shelve takes its changes off the level', toolName: 'system_control', arguments: { action: 'branch', op: 'shelve', name: BRANCH }, expected: 'success', assertions: [
    { path: `${R}.actors`, gte: 1, label: 'the crate it spawned' },
    { path: `${R}.operations`, gte: 1, label: 'and what it did' },
  ] },
  { scenario: 'ERROR: branch shelve it again', toolName: 'system_control', arguments: { action: 'branch', op: 'shelve', name: BRANCH }, expected: 'error|BRANCH_NOT_OPEN' },
  { scenario: 'ACTION: branch merge brings it back, the branch\'s values kept', toolName: 'system_control', arguments: { action: 'branch', op: 'merge', name: BRANCH, prefer: 'branch' }, expected: 'success', assertions: [
    { path: `${R}.branch`, equals: BRANCH, label: 'that branch' },
    { path: `${R}.actorsRestored`, gte: 1, label: 'the crate back on the level' },
    { path: `${R}.conflicts`, exists: true, label: 'what both wrote is listed' },
  ] },
  { scenario: 'ERROR: branch merge once merged', toolName: 'system_control', arguments: { action: 'branch', op: 'merge', name: BRANCH }, expected: 'error|BRANCH_NOT_FOUND' },
  { scenario: 'ACTION: branch begin a second', toolName: 'system_control', arguments: { action: 'branch', op: 'begin', name: SCRAP }, expected: 'success' },
  { scenario: 'ACTION: branch shelve the second', toolName: 'system_control', arguments: { action: 'branch', op: 'shelve', name: SCRAP }, expected: 'success' },
  { scenario: 'ACTION: branch discard the second', toolName: 'system_control', arguments: { action: 'branch', op: 'discard', name: SCRAP }, expected: 'success', assertions: [
    { path: `${R}.branch`, equals: SCRAP, label: 'that branch' },
    { path: 'structuredContent.message', includes: 'Discarded', label: 'dropped, not merged' },
  ] },
  { scenario: 'ERROR: branch discard a branch there is not', toolName: 'system_control', arguments: { action: 'branch', op: 'discard', name: `mcp-none-${ts}` }, expected: 'error|BRANCH_NOT_FOUND' },
  // Merging one of your own shelved branches while another is open writes what both moved: that is your own write, so
  // the open branch still shelves.
  { scenario: 'ACTION: branch begin one that moves the crate', toolName: 'system_control', arguments: { action: 'branch', op: 'begin', name: MOVED }, expected: 'success' },
  { scenario: 'Setup: the crate moved in it', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: ACTOR, location: { x: 0, y: 2600, z: 100 } }, expected: 'success' },
  { scenario: 'ACTION: branch shelve it', toolName: 'system_control', arguments: { action: 'branch', op: 'shelve', name: MOVED }, expected: 'success' },
  { scenario: 'ACTION: branch begin another', toolName: 'system_control', arguments: { action: 'branch', op: 'begin', name: OPEN }, expected: 'success' },
  { scenario: 'Setup: the same crate moved in that one', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: ACTOR, location: { x: 0, y: 2800, z: 100 } }, expected: 'success' },
  { scenario: 'ACTION: branch merge the first while the other is open', toolName: 'system_control', arguments: { action: 'branch', op: 'merge', name: MOVED, prefer: 'branch' }, expected: 'success' },
  { scenario: 'ACTION: branch shelve the open one after your own merge', toolName: 'system_control', arguments: { action: 'branch', op: 'shelve', name: OPEN }, expected: 'success', assertions: [
    { path: `${R}.conflicts`, equals: undefined, label: 'your own merge is no conflict' },
  ] },
  { scenario: 'ACTION: branch discard it', toolName: 'system_control', arguments: { action: 'branch', op: 'discard', name: OPEN }, expected: 'success' },

  // === ROLLBACK === only an agent with nothing on record: rolling back this caller would undo every suite's work.
  { scenario: 'ERROR: rollback_agent of an agent with no changes', toolName: 'system_control', arguments: { action: 'rollback_agent', agent: NO_AGENT }, expected: 'error|NOTHING_TO_ROLL_BACK' },
  { scenario: 'ERROR: rollback_agent force of an agent with no changes', toolName: 'system_control', arguments: { action: 'rollback_agent', agent: NO_AGENT, force: true }, expected: 'error|NOTHING_TO_ROLL_BACK' },

  // === REPROVE ===
  { scenario: 'ACTION: reprove a placement audit on force', toolName: 'system_control', arguments: { action: 'reprove', audits: [PLACEMENT], force: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.audits`, length: 1, label: 'the audit named' },
    { path: `${R}.audits.0.capability`, includes: 'audit_placement', label: 'placement' },
    { path: `${R}.audits.0.why`, includes: 'force', label: 'run because forced' },
    { path: `${R}.journalSeq`, gte: 0, label: 'later changes are judged from here' },
  ] },
  { scenario: 'Setup: a crate placed after the audit', toolName: 'control_actor', arguments: cube(LATE_ACTOR, 800), expected: 'success' },
  { scenario: 'ACTION: reprove it again once the level changed', toolName: 'system_control', arguments: { action: 'reprove', audits: [PLACEMENT] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.audits.0.why`, includes: 'changed', label: 'run again for what changed' },
    { path: `${R}.reused`, equals: 0, label: 'not reused' },
  ] },

  // === CLEANUP ===
  { scenario: 'Cleanup: the crates', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [ACTOR, ACTOR_TWO, BRANCH_ACTOR, LATE_ACTOR] }, expected: 'success|not found' },
  { scenario: 'Cleanup: the level', toolName: 'manage_asset', arguments: { action: 'delete', paths: [FOLDER], force: true }, expected: 'success' },
];

runToolTests('agent-ledger', testCases);

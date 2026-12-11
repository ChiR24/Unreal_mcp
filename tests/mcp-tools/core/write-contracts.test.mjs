#!/usr/bin/env node
// Write contracts: list what is mined (all capabilities, then one), mine as a dry run over a run name with no traces
// (nothing learned, nothing written, the contracts in use kept) with every option, and snapshot a placed crate's saved
// values before and after it is moved, so the comparison names what changed and an unmoved one reads unchanged.
// (tests/mcp-tools/core/write-contracts.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/WriteContracts_${ts}`;
const CRATE = `MCP_WCCrate_${ts}`;
const RUN = `suite-${ts}`;
const BEFORE = `wc-before-${ts}`;
const AFTER = `wc-after-${ts}`;
const SAME = `wc-same-${ts}`;
const R = 'structuredContent.result';

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: 'L_WriteContracts', levelPath: FOLDER, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a crate', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: CRATE, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: the level saved', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },

  // === LIST ===
  { scenario: 'LIST: contracts per capability', toolName: 'system_control', arguments: { action: 'list_write_contracts' }, expected: 'success', assertions: [
    { path: `${R}.tracesOn`, exists: true, label: 'says whether traces are written' },
    { path: `${R}.checking`, exists: true, label: 'says whether calls are judged' },
  ] },
  { scenario: 'LIST: one capability\'s contracts', toolName: 'system_control', arguments: { action: 'list_write_contracts', capability: 'control_actor.spawn' }, expected: 'success', assertions: [
    { path: `${R}.contracts`, exists: true, label: 'the contracts, possibly none' },
  ] },

  // === MINE === a dry run over a run with no traces learns nothing and leaves the contracts in use as they were.
  { scenario: 'MINE: dry run over a run that holds no traces', toolName: 'system_control', arguments: { action: 'mine_write_contracts', runs: [RUN], excludeRuns: [`${RUN}-held`], evaluateRuns: [`${RUN}-judged`], capabilities: ['control_actor.spawn'], alpha: 0.01, maxPerCapability: 64, dryRun: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.observations`, equals: 0, label: 'no traced call read' },
    { path: `${R}.contracts`, equals: 0, label: 'nothing mined' },
  ] },

  // === SNAPSHOT === saved values before and after a move: the comparison names what changed.
  { scenario: 'SNAPSHOT: the crate before it moves', toolName: 'system_control', arguments: { action: 'snapshot_objects', objects: [CRATE], name: BEFORE }, expected: 'success', assertions: [
    { path: `${R}.objects`, equals: 1, label: 'the crate was read' },
    { path: `${R}.values`, gte: 1, label: 'its saved values' },
  ] },
  { scenario: 'SNAPSHOT: the crate again, unmoved', toolName: 'system_control', arguments: { action: 'snapshot_objects', objects: [CRATE], name: SAME, compareWith: BEFORE }, expected: 'success', assertions: [
    { path: `${R}.unchanged`, equals: true, label: 'nothing differs' },
  ] },
  { scenario: 'Setup: the crate moved', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: CRATE, location: { x: 500, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'SNAPSHOT: the crate after the move names what changed', toolName: 'system_control', arguments: { action: 'snapshot_objects', objects: [CRATE], name: AFTER, compareWith: BEFORE }, expected: 'success', assertions: [
    { path: `${R}.unchanged`, equals: false, label: 'something differs' },
    { path: `${R}.differenceCount`, gte: 1, label: 'the move is a difference' },
  ] },
  { scenario: 'SNAPSHOT: a comparison with a snapshot never taken', toolName: 'system_control', arguments: { action: 'snapshot_objects', objects: [CRATE], name: `${AFTER}-2`, compareWith: `wc-never-${ts}` }, expected: 'error|NOT_FOUND' },
  { scenario: 'SNAPSHOT: a name that is not a plain name', toolName: 'system_control', arguments: { action: 'snapshot_objects', objects: [CRATE], name: '../escape' }, expected: 'error|INVALID_ARGUMENT' },

  { scenario: 'Cleanup: the crate', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [CRATE] }, expected: 'success|not found' },
  { scenario: 'Cleanup: the level', toolName: 'manage_asset', arguments: { action: 'delete', paths: [FOLDER] }, expected: 'success' },
];

runToolTests('write-contracts', testCases);

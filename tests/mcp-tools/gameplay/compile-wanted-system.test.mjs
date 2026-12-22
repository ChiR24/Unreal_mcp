#!/usr/bin/env node
// manage_blueprint compile_wanted_system and audit_wanted_system: a wanted level written into an Actor Blueprint is
// proved over every state it reaches (five levels, four crimes), as it stands and with settings of its own; responders
// that fall at a higher level fail the proof, a search cut short is inconclusive, and thresholds that do not rise, a
// response count missing, a Blueprint without the system and a missing Blueprint are refused.
// (tests/mcp-tools/gameplay/compile-wanted-system.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = '/Game/MCPTest';
const BP = `${FOLDER}/BP_Wanted_${ts}`;
const PLAIN = `${FOLDER}/BP_NoWanted_${ts}`;

const testCases = [
  { scenario: 'Setup: an Actor Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BP, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: one without a wanted system', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'COMPILE: the default wanted level, proved', toolName: 'manage_blueprint', arguments: { action: 'compile_wanted_system', blueprintPath: BP }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.compiled', equals: true, label: 'compiled' },
    { path: 'structuredContent.result.levels', equals: 5, label: 'five levels' },
    { path: 'structuredContent.result.proof.complete', equals: true, label: 'every state explored' },
    { path: 'structuredContent.result.proof.states', gte: 100, label: 'a real state space' },
    { path: 'structuredContent.result.proof.reached', length: 6, label: 'every level reached' },
    { path: 'structuredContent.result.proof.rules.band.failed', equals: 0, label: 'no flicker' },
    { path: 'structuredContent.result.proof.rules.unwitnessed.failed', equals: 0, label: 'unseen crimes change nothing' },
    { path: 'structuredContent.result.proof.rules.seen_holds.failed', equals: 0, label: 'in sight the heat holds' },
    { path: 'structuredContent.result.proof.rules.escape.failed', equals: 0, label: 'out of sight it always cools to 0' },
    { path: 'structuredContent.result.proof.rules.escape.checked', gte: 100, label: 'from every state' },
    { path: 'structuredContent.result.proof.rules.response.checked', equals: 6, label: 'a response per level' },
  ] },
  { scenario: 'AUDIT: the system as it stands passes', toolName: 'manage_blueprint', arguments: { action: 'audit_wanted_system', blueprintPath: BP, stepSeconds: 0.5 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.stepSeconds', equals: 0.5, label: 'half-second steps' },
  ] },
  { scenario: 'AUDIT: a search cut short is inconclusive', toolName: 'manage_blueprint', arguments: { action: 'audit_wanted_system', blueprintPath: BP, maxStates: 100 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'inconclusive', label: 'inconclusive' },
    { path: 'structuredContent.result.complete', equals: false, label: 'says so' },
  ] },
  { scenario: 'COMPILE: settings of its own replace the first', toolName: 'manage_blueprint', arguments: {
    action: 'compile_wanted_system', blueprintPath: BP, thresholds: [15, 40, 70], responseUnits: [0, 2, 6, 12], maxHeat: 80,
    dropMargin: 8, decayPerSecond: 4, cooldownSeconds: 3, crimes: [{ name: 'Car Theft', heat: 25 }, { name: 'Shooting', heat: 50 }],
  }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.levels', equals: 3, label: 'three levels' },
    { path: 'structuredContent.result.proof.reached', length: 4, label: 'each reached, a crime with a space in its name too' },
  ] },
  { scenario: 'COMPILE: fewer responders at a higher level fail the proof', toolName: 'manage_blueprint', arguments: { action: 'compile_wanted_system', blueprintPath: BP, thresholds: [15, 40, 70], responseUnits: [0, 6, 2, 12] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.proof.rules.response.failed', equals: 1, label: 'on response' },
  ] },
  { scenario: 'ERROR: thresholds that do not rise', toolName: 'manage_blueprint', arguments: { action: 'compile_wanted_system', blueprintPath: BP, thresholds: [30, 20] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a response count missing', toolName: 'manage_blueprint', arguments: { action: 'compile_wanted_system', blueprintPath: BP, responseUnits: [0, 2] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a Blueprint without the system', toolName: 'manage_blueprint', arguments: { action: 'audit_wanted_system', blueprintPath: PLAIN }, expected: 'error|NOT_A_WANTED_SYSTEM' },
  { scenario: 'ERROR: a Blueprint that is not there', toolName: 'manage_blueprint', arguments: { action: 'audit_wanted_system', blueprintPath: `${FOLDER}/BP_None_${ts}` }, expected: 'error|BLUEPRINT_NOT_FOUND' },
  { scenario: 'Cleanup: both Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [BP, PLAIN], force: true }, expected: 'success' },
];

runToolTests('compile-wanted-system', testCases, {});

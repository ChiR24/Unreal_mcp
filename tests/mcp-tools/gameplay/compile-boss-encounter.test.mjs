#!/usr/bin/env node
// manage_combat compile_boss_encounter and audit_boss_encounter: a boss scheduled with the default attacks and phases,
// its loops chosen by the solver with the least idle and proved least, the compiled BossStep and BossHurt held to their
// model and the fight explored against a player's damage. Encounters whose rules conflict are answered with the
// conflict and nothing written; a placed boss whose middle phase is edited too thin is caught leaving that phase before
// its loop is seen, with the trace; a fight won too fast fails its pacing; a custom encounter through every value
// still proves; phases that name no attacks schedule every attack; bad requests are refused.
// (tests/mcp-tools/gameplay/compile-boss-encounter.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Boss_${ts}`;
const BOSS = `${DIR}/BP_Warden`;
const CUSTOM = `${DIR}/BP_Custom`;
const FRESH = `${DIR}/BP_Fresh`;
const PLAIN = `${DIR}/BP_Plain`;
const PLACED = `MCP_Warden_${ts}`;
const PROVED = [
  { path: 'structuredContent.result.outcome', equals: 'written', label: 'written' },
  { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
  { path: 'structuredContent.result.schedule.optimal', equals: true, label: 'the least idle, proved' },
  { path: 'structuredContent.result.proof.rules.wiring.failed', equals: 0, label: 'the functions, dispatchers, strike and timer are there' },
  { path: 'structuredContent.result.proof.rules.fairness.failed', equals: 0, label: 'every loop keeps the rules' },
  { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint agrees with its model' },
  { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'the level put back' },
  { path: 'structuredContent.result.proof.steps', gte: 1000, label: 'steps held to the model' },
];
const PLAIN_ATTACKS = [
  { name: 'Jab', telegraphSeconds: 0.6, activeSeconds: 0.3, recoverySeconds: 0.6 },
  { name: 'Hook', telegraphSeconds: 0.7, activeSeconds: 0.3, recoverySeconds: 0.8 },
];

const testCases = [
  { scenario: 'Setup: the boss', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BOSS, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a second boss', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: CUSTOM, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a boss never compiled', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: FRESH, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: an actor that is no pawn', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'COMPILE: the default encounter, scheduled and proved', toolName: 'manage_combat', arguments: { action: 'compile_boss_encounter', blueprintPath: BOSS }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.schedule.phases', length: 3, label: 'three phases' },
    { path: 'structuredContent.result.schedule.phases.0.loop', length: 2, label: 'the opening loops two attacks' },
    { path: 'structuredContent.result.proof.rules.showcase.failed', equals: 0, label: 'each phase shows its loop at 40 damage a second' },
    { path: 'structuredContent.result.proof.explored.0.complete', equals: true, label: 'every state explored' },
  ] },
  { scenario: 'INFO: the step reads back with its array reads named as array reads', toolName: 'manage_blueprint', arguments: { action: 'read_graph_as_code', blueprintPath: BOSS, graphName: 'BossStep' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.code', notIncludes: 'MediaPlaylist', label: 'no array Get read as Media Playlist\'s Get' },
  ] },
  { scenario: 'IMPOSSIBLE: no attack can be punished', toolName: 'manage_combat', arguments: { action: 'compile_boss_encounter', blueprintPath: FRESH, attacks: PLAIN_ATTACKS }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'impossible', label: 'impossible' },
    { path: 'structuredContent.result.conflict', length: 1, label: 'one rule' },
    { path: 'structuredContent.result.conflict.0', equals: 'punish', label: 'the punish window' },
    { path: 'structuredContent.result.minimal', equals: true, label: 'proved needed' },
  ] },
  { scenario: 'IMPOSSIBLE: a 5 s gap with no idle', toolName: 'manage_combat', arguments: { action: 'compile_boss_encounter', blueprintPath: FRESH, phases: [{ name: 'Only', attacks: ['Slam', 'Sweep'] }], minGapSeconds: 5, maxIdleSeconds: 0, minPunishSeconds: 1 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'impossible', label: 'impossible' },
    { path: 'structuredContent.result.conflict', length: 2, label: 'two rules' },
    { path: 'structuredContent.result.conflict.0', equals: 'gap', label: 'the gap' },
    { path: 'structuredContent.result.conflict.1', equals: 'idle', label: 'and the idle' },
  ] },
  { scenario: 'ERROR: nothing was written by the impossible ones', toolName: 'manage_combat', arguments: { action: 'audit_boss_encounter', blueprintPath: FRESH }, expected: 'error|NOT_COMPILED' },
  { scenario: 'Setup: place the boss', toolName: 'control_actor', arguments: { action: 'spawn', classPath: BOSS, actorName: PLACED, location: { x: -300000, y: 0, z: 2200 } }, expected: 'success' },
  { scenario: 'Setup: its middle phase begins just above the last', toolName: 'inspect', arguments: { action: 'set_property', actorName: PLACED, propertyName: 'BossPhaseBelow', value: '(1.0,0.65,0.6)' }, expected: 'success' },
  { scenario: 'AUDIT: the placed boss leaves its middle phase unseen', toolName: 'manage_combat', arguments: { action: 'audit_boss_encounter', blueprintPath: BOSS }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.bosses', equals: 2, label: 'the class and the placed boss' },
    { path: 'structuredContent.result.rules.showcase.failed', equals: 1, label: 'only the placed boss' },
    { path: 'structuredContent.result.explored.1.skipped', equals: 'Fury', label: 'Fury is left unseen' },
    { path: 'structuredContent.result.rules.conformance.failed', equals: 0, label: 'the class still agrees with its model' },
  ] },
  { scenario: 'AUDIT: at 1000 damage a second the fight is over too soon', toolName: 'manage_combat', arguments: { action: 'audit_boss_encounter', blueprintPath: BOSS, playerDps: 1000, minFightSeconds: 30, maxFightSeconds: 900, requireShowcase: false }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.pacing.failed', equals: 2, label: 'both too fast' },
    { path: 'structuredContent.result.rules.showcase.failed', equals: 0, label: 'the showcase waived' },
  ] },
  { scenario: 'AUDIT: stricter rules than it was made for', toolName: 'manage_combat', arguments: { action: 'audit_boss_encounter', blueprintPath: BOSS, minTelegraphSeconds: 0.9, minGapSeconds: 1, minPunishSeconds: 1.5, minLoopSeconds: 4, maxLoopSeconds: 20, maxIdleSeconds: 3, requireShowcase: false }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.fairness.failed', gte: 2, label: 'telegraphs under 0.9 s break it' },
  ] },
  { scenario: 'COMPILE: a custom encounter through every value, proved', toolName: 'manage_combat', arguments: { action: 'compile_boss_encounter', blueprintPath: CUSTOM, maxHealth: 2000, engageRadius: 0, budgetMs: 20000,
    attacks: [
      { name: 'Smash', telegraphSeconds: 1.0, activeSeconds: 0.4, recoverySeconds: 1.5, damage: 40, radius: 500, punish: true },
      { name: 'Spin', telegraphSeconds: 0.7, activeSeconds: 0.6, recoverySeconds: 0.7, damage: 20, radius: 700, punish: false },
      { name: 'Volley', telegraphSeconds: 1.2, activeSeconds: 0.5, recoverySeconds: 0.8, damage: 30, radius: 1500 },
    ],
    phases: [
      { name: 'Guard', below: 1, transitionSeconds: 2, attacks: ['Smash', 'Spin'], slots: 2 },
      { name: 'Rage', below: 0.5, transitionSeconds: 1.5, loop: ['Smash', 'Volley', 'Spin'], idleSeconds: [0.5, 0, 0.2] },
    ],
    minTelegraphSeconds: 0.6, minGapSeconds: 1.2, minPunishSeconds: 2, minLoopSeconds: 3, maxLoopSeconds: 15, maxIdleSeconds: 2,
    playerDps: 80, minFightSeconds: 10, maxFightSeconds: 300, requireShowcase: true }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.schedule.phases.1.loop.1.attack', equals: 'Volley', label: 'the given loop kept' },
    { path: 'structuredContent.result.schedule.phases.1.loop.0.idleSeconds', equals: 0.5, label: 'with its idles' },
  ] },
  { scenario: 'ERROR: an actor that is no pawn', toolName: 'manage_combat', arguments: { action: 'compile_boss_encounter', blueprintPath: PLAIN }, expected: 'error|NOT_A_PAWN_BLUEPRINT' },
  { scenario: 'ERROR: a phase with an attack that does not exist', toolName: 'manage_combat', arguments: { action: 'compile_boss_encounter', blueprintPath: FRESH, phases: [{ name: 'Only', attacks: ['Nothing'] }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a phase that begins above the one before', toolName: 'manage_combat', arguments: { action: 'compile_boss_encounter', blueprintPath: FRESH, phases: [{ name: 'A' }, { name: 'B', below: 0.3 }, { name: 'C', below: 0.6 }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'COMPILE: phases that name no attacks use every attack', toolName: 'manage_combat', arguments: { action: 'compile_boss_encounter', blueprintPath: FRESH, phases: [{ name: 'One' }, { name: 'Two', below: 0.5 }] }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.schedule.phases.0.loop', length: 4, label: 'four slots in the first loop' },
    { path: 'structuredContent.result.schedule.phases.1.loop', length: 4, label: 'four slots in the second' },
    { path: 'structuredContent.result.schedule.phases.0.loop', includesObject: { attack: 'Slam' }, label: 'the first phase uses Slam' },
    { path: 'structuredContent.result.schedule.phases.0.loop', includesObject: { attack: 'Sweep' }, label: 'the first phase uses Sweep' },
    { path: 'structuredContent.result.schedule.phases.0.loop', includesObject: { attack: 'Burst' }, label: 'the first phase uses Burst' },
    { path: 'structuredContent.result.schedule.phases.0.loop', includesObject: { attack: 'Charge' }, label: 'the first phase uses Charge' },
    { path: 'structuredContent.result.schedule.phases.1.loop', includesObject: { attack: 'Slam' }, label: 'the second phase uses Slam' },
    { path: 'structuredContent.result.schedule.phases.1.loop', includesObject: { attack: 'Sweep' }, label: 'the second phase uses Sweep' },
    { path: 'structuredContent.result.schedule.phases.1.loop', includesObject: { attack: 'Burst' }, label: 'the second phase uses Burst' },
    { path: 'structuredContent.result.schedule.phases.1.loop', includesObject: { attack: 'Charge' }, label: 'the second phase uses Charge' },
  ] },
  { scenario: 'Cleanup: the placed boss', toolName: 'control_actor', arguments: { action: 'delete', actorName: PLACED }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-boss-encounter', testCases);

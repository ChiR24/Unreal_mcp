/**
 * Boss encounter records (2 actions): compile_boss_encounter schedules a boss's phases (each a loop of telegraphed
 * attacks) with clingo under the encounter's rules, or names the rules that conflict, and writes the fight onto a
 * Pawn Blueprint; audit_boss_encounter holds the compiled BossStep and BossHurt to their model and explores the
 * encounter as a state machine against a player's damage.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';

const T = 'manage_combat';
const F = 'boss_encounter';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const RULES = {
  minTelegraphSeconds: { type: 'number', minimum: 0, maximum: 10, description: 'Shortest telegraph a player gets to react, seconds (default 0.5).' },
  minGapSeconds: { type: 'number', minimum: 0, maximum: 10, description: 'Least time from the end of one strike to the start of the next (recovery, idle and telegraph), seconds (default 1).' },
  minPunishSeconds: { type: 'number', minimum: 0, maximum: 10, description: 'Each loop has a punishable attack whose recovery and idle last at least this, seconds (default 1.5).' },
  minLoopSeconds: { type: 'number', minimum: 0, maximum: 120, description: 'Shortest loop, seconds (default 4).' },
  maxLoopSeconds: { type: 'number', minimum: 0.1, maximum: 120, description: 'Longest loop, seconds (default 20).' },
  maxIdleSeconds: { type: 'number', minimum: 0, maximum: 10, description: 'Longest idle after an attack, seconds (default 3).' },
} as const;
const PROOF = {
  playerDps: { type: 'number', minimum: 0.1, maximum: 1000000, description: 'Damage a second the player deals at most, for the explored fight (default 40).' },
  minFightSeconds: { type: 'number', minimum: 0, maximum: 3600, description: 'The fastest win may not be quicker than this, seconds (default 15).' },
  maxFightSeconds: { type: 'number', minimum: 0, maximum: 36000, description: 'The fastest win may not be slower than this, seconds (default 600).' },
  requireShowcase: { type: 'boolean', description: 'Fail when the player can leave a phase before its loop was seen once (default true).' },
} as const;
const RULE_TEXT = 'data (the attack, phase and loop arrays fit together; each phase begins below the one before), wiring (BossStep, BossHurt, the six dispatchers, the strike\'s Apply Radial Damage, the BossTick timer), fairness (each loop against telegraph, gap, punish, variety, cover, length and idle), reach (every phase is reached), termination (from every reachable state the boss can still be beaten), showcase (no phase is left before its loop is seen once, else the shortest trace), pacing (the fastest win within minFightSeconds and maxFightSeconds), conformance (a probe of the class has its compiled BossStep and BossHurt held to the model after every step: hitting every step, waiting then bursting, and 10 seeded plays with heals, zero damage and its own strikes) and restored';

export const BOSS_ENCOUNTER_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.compile_boss_encounter`, action: 'compile_boss_encounter', family: F,
    topics: ['boss fight', 'boss phases', 'attack pattern', 'telegraph', 'punish window', 'boss choreography', 'encounter design', 'enrage phase', 'boss health bar', 'raid boss', 'souls-like boss'],
    summary: 'Schedule a boss fight and write it onto a Pawn Blueprint. Attacks have a telegraph, an active part that strikes everything within their radius once (Apply Radial Damage, full damage), a recovery, and may be punishable. Phases begin at a share of the most health (the first at full health) with a transition the boss cannot be hurt in (the first phase\'s is its intro), then loop slots of attacks with an idle after each. Each phase\'s loop is chosen by clingo under the rules: gap (minGapSeconds from one strike\'s end to the next one\'s start), punish (a punishable attack whose recovery and idle last minPunishSeconds), variety (no attack twice in a row), cover (every attack the phase has is used), length (minLoopSeconds to maxLoopSeconds), idle (at most maxIdleSeconds), with the least idle in all, proved least by a second solve. A phase may give its own loop (and idles), which is then checked. An impossible encounter writes nothing and answers outcome impossible with the conflicting rules, shrunk until each is needed (a telegraph under minTelegraphSeconds is the conflict telegraph). BossStep runs 10 times a second on a looping timer once a player comes within engageRadius (until then the boss waits in its intro and cannot be hurt); BossHurt takes AnyDamage, not the boss\'s own; OnBossEngaged, OnBossPhase, OnBossTelegraph, OnBossAttack, OnBossHurt and OnBossDefeated are broadcast for animation, effects and the health bar. Every value is a Blueprint default a designer can edit. The proof is audit_boss_encounter. Refused: NOT_A_PAWN_BLUEPRINT, INVALID_ARGUMENT, TIMEOUT, NOT_FOUND.',
    whenToUse: ['A boss should fight in phases with attack patterns a player can read and punish, and the fight should be proved fair and beatable.'],
    whenNotToUse: ['Checking one: audit_boss_encounter.', 'A guard that patrols and spots: manage_ai compile_stealth.', 'Melee hit feel: compile_combat_feel.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      maxHealth: { type: 'number', minimum: 1, maximum: 10000000, description: 'The most health (default 1000).' },
      engageRadius: { type: 'number', minimum: 0, maximum: 100000, description: 'The fight begins when the first player is this near, cm; 0 at BeginPlay (default 2000).' },
      attacks: { type: 'array', minItems: 1, maxItems: 12, items: { type: 'object', additionalProperties: false, required: ['name'], properties: {
        name: { type: 'string' }, telegraphSeconds: { type: 'number', minimum: 0.1, maximum: 10 }, activeSeconds: { type: 'number', minimum: 0.1, maximum: 10 },
        recoverySeconds: { type: 'number', minimum: 0.1, maximum: 10 }, damage: { type: 'number', minimum: 0, maximum: 1000000 }, radius: { type: 'number', minimum: 1, maximum: 100000 },
        punish: { type: 'boolean' } } }, description: 'The attacks (default Slam, Sweep, Burst and Charge; Slam and Charge punishable).' },
      phases: { type: 'array', minItems: 1, maxItems: 6, items: { type: 'object', additionalProperties: false, properties: {
        name: { type: 'string' }, below: { type: 'number', minimum: 0.001, maximum: 1, description: 'Share of the most health it begins at (the first phase: full health).' },
        transitionSeconds: { type: 'number', minimum: 0, maximum: 10 }, attacks: { type: 'array', items: { type: 'string' }, description: 'Attack names it may use (default all, or its loop\'s).' },
        slots: { type: 'integer', minimum: 1, maximum: 12, description: 'Slots in its loop (default one for each attack).' },
        loop: { type: 'array', items: { type: 'string' }, maxItems: 12, description: 'Its own loop, attack names in order.' },
        idleSeconds: { type: 'array', items: { type: 'number', minimum: 0, maximum: 10 }, description: 'With loop: the idle after each slot.' } } },
        description: 'The phases (default Opening, Fury below 0.65 and Desperation below 0.3).' },
      budgetMs: { type: 'integer', minimum: 100, maximum: 120000, description: 'Time for the schedule (default 10000).' },
      ...RULES, ...PROOF,
    },
    required: ['blueprintPath'],
    effect: 'write', behavior: { idempotency: 'idempotent', longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      outcome: { type: 'string', description: 'written, or impossible (nothing written).' },
      conflict: { type: 'array', items: { type: 'string' }, description: 'When impossible: the rules that cannot all hold.' },
      minimal: { type: 'boolean', description: 'When impossible: each rule of the conflict is needed for it.' },
      why: { type: 'string', description: 'When impossible: what conflicts.' },
      schedule: { ...BOUNDARY, description: '{phases: [{name, below, transitionSeconds, loopSeconds, loop: [{attack, idleSeconds}]}], idleSeconds, optimal, solveSeconds}.' },
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive.' },
      proof: { ...BOUNDARY, description: 'audit_boss_encounter on the class.' },
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status}.' },
      functions: { type: 'array', items: { type: 'string' }, description: 'Functions it added.' },
    },
    exampleInput: { action: 'compile_boss_encounter', blueprintPath: '/Game/Enemies/BP_Warden', maxHealth: 3000, minPunishSeconds: 2 } }),
  buildRecord({ parentTool: T, id: `${T}.audit_boss_encounter`, action: 'audit_boss_encounter', family: F,
    topics: ['check boss fight', 'boss too hard', 'boss phase skipped', 'unfair boss', 'boss cannot be beaten', 'fight length'],
    summary: `Prove a boss encounter as the class and each placed boss hold it now (edited defaults included); the level is left as it was. Rules: ${RULE_TEXT}. Fairness is judged by the rules each boss was compiled with (kept on it as BossRules); a rule sent here overrides them, and one out of its range is refused INVALID_ARGUMENT. Refused: NOT_COMPILED, NOT_FOUND, INVALID_ARGUMENT.`,
    whenToUse: ['A boss should be checked after its defaults were edited: does every phase show, can it be beaten, are its telegraphs and punish windows fair, how fast can it be won.'],
    whenNotToUse: ['Making one: compile_boss_encounter.'],
    inputProps: { blueprintPath: P.blueprintPath, ...RULES, ...PROOF }, required: ['blueprintPath'],
    effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'pass, fail, or inconclusive when the probe could not run or the search was cut short.' },
      failed: { type: 'integer', description: 'Checks broken.' },
      bosses: { type: 'integer', description: 'Encounters judged: the class and each placed boss.' },
      explored: { type: 'array', items: { ...BOUNDARY }, description: 'Each {boss, complete, states, killSeconds, phaseSeconds, skipped, trace}.' },
      playerDps: { type: 'number', description: 'The damage a second it was explored at.' },
      runs: { type: 'integer', description: 'Plays driven through the compiled functions.' },
      steps: { type: 'integer', description: 'BossStep calls held to the model.' },
      rules: { ...BOUNDARY, description: 'data, wiring, fairness, reach, termination, showcase, pacing, conformance and restored, each {checked, failed}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
    },
    exampleInput: { action: 'audit_boss_encounter', blueprintPath: '/Game/Enemies/BP_Warden', playerDps: 60 } }),
];

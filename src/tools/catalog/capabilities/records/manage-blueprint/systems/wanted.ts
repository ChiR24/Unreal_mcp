/**
 * Systemic crime records (2 actions, crime family): compile_wanted_system writes a wanted level into an Actor Blueprint
 * from the Wanted recipe, and proves it with audit_wanted_system, a model checker that drives the compiled class
 * through every state it can reach.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { BP_PLUGINS, buildRecord } from '../helpers.js';
import { P } from '../properties.js';

const FAMILY = 'crime';
const DOMAIN = 'blueprint';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const CHECK_INPUT = {
  stepSeconds: { type: 'number', minimum: 0.05, maximum: 60, description: 'Seconds each time step of the check passes (default 1).' },
  maxStates: { type: 'integer', minimum: 100, maximum: 100000, description: 'States the check may explore before it stops, inconclusive (default 5000).' },
} as const;
const AUDIT_OUTPUT = {
  verdict: { type: 'string', description: 'pass, fail, or inconclusive when maxStates cut the search short.' },
  failed: { type: 'integer', description: 'Checks broken.' },
  states: { type: 'integer', description: 'States reached from rest.' },
  transitions: { type: 'integer', description: 'Actions taken from them.' },
  complete: { type: 'boolean', description: 'Every reachable state was explored.' },
  levels: { type: 'integer', description: 'Wanted levels above 0.' },
  reached: { type: 'array', items: { type: 'integer' }, description: 'The levels some state holds.' },
  rules: { ...BOUNDARY, description: 'bounds, band, unwitnessed, escalation, seen_holds, decay, reachable, escape and response, each {checked, failed}.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where, trace}: trace is the actions from rest that break it.' }, description: 'At most 50.' },
} as const;

export const WANTED_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'blueprint.audit_wanted_system',
    action: 'audit_wanted_system',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['check a wanted level', 'audit police heat', 'wanted level never goes down', 'wanted stars flicker', 'crime system bug'],
    summary: 'Prove a wanted system, writing nothing: a transient instance of the compiled class, at its class defaults, is driven by its own ReportCrime, SetSeen and AdvanceWanted through every state reachable from rest (heat, level, time out of sight, seen), each crime witnessed and not, sight gained and lost, and stepSeconds passing. Rules: bounds (heat within 0 to MaxHeat, level within its levels), band (the level is the thresholds the heat has reached, held until DropMargin below, so it never flickers), unwitnessed (a crime no one sees changes nothing), escalation (a seen crime never lowers heat or level; a worse crime never a lower level), seen_holds (in sight the heat holds), decay (time never raises heat or level), reachable (every level), escape (out of sight, time brings every state back to 0) and response (GetResponseUnits gives each level a count, never fewer than a lower level). Each violation carries the actions from rest that reach it. Refused: NOT_A_WANTED_SYSTEM, INVALID_ARGUMENT.',
    whenToUse: ['A wanted or heat system should be checked for a level that never falls, flickers, cannot be reached or ignores witnesses.'],
    whenNotToUse: ['Making one: compile_wanted_system.', 'General Blueprint graph checks: lint_graph.'],
    inputProps: { blueprintPath: P.blueprintPath, ...CHECK_INPUT },
    required: ['blueprintPath'],
    outputProps: AUDIT_OUTPUT,
    effect: 'read',
    latency: 'interactive',
    resources: 'low',
    plugins: BP_PLUGINS,
    exampleInput: { action: 'audit_wanted_system', blueprintPath: '/Game/Blueprints/BP_Player' },
  }),
  buildRecord({
    id: 'blueprint.compile_wanted_system',
    action: 'compile_wanted_system',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['wanted level', 'police wanted stars', 'systemic crime', 'heat system', 'crime and police response', 'police chase escalation', 'lose the cops'],
    summary: 'Write a systemic crime wanted level into an Actor Blueprint (the player pawn or a game manager), and prove it. A crime someone witnesses adds its heat (crimes, by name) up to maxHeat; the level rises to the number of thresholds the heat has reached and falls only once the heat is dropMargin below one, so it never flickers. While the police see the player the heat holds; out of sight it starts cooling cooldownSeconds later at decayPerSecond until the level is back to 0. GetResponseUnits gives the responders each level calls (responseUnits). Written from a recipe as plain Blueprint nodes: ReportCrime(Crime, Witnessed), SetSeen(Seen), AdvanceWanted (ticked), GetResponseUnits and the OnWantedLevelChanged(NewLevel, OldLevel) dispatcher. All or nothing, re-runnable (a second run replaces the first), compiled and saved. Proved by audit_wanted_system on the compiled class (proof, verdict). Refused: INVALID_ARGUMENT (thresholds not rising, the first not above dropMargin, a response count missing), NOT_AN_ACTOR_BLUEPRINT, BLUEPRINT_NOT_FOUND.',
    whenToUse: ['A game needs a wanted level, police heat or a crime system that escalates and cools down.'],
    whenNotToUse: ['Checking one: audit_wanted_system.', 'Damage and health: add_behaviour health.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      thresholds: { type: 'array', items: { type: 'number' }, description: 'The heat each level starts at, rising, one per level above 0 (default 10, 30, 50, 70, 90).' },
      crimes: { type: 'array', items: { type: 'object', additionalProperties: false, properties: { name: { type: 'string' }, heat: { type: 'number', minimum: 0.001 } }, required: ['name', 'heat'] }, description: 'The heat each crime adds when witnessed (default Trespass 10, Theft 20, Assault 35, Murder 60).' },
      maxHeat: { type: 'number', minimum: 0.001, description: 'The most heat there can be (default 100).' },
      dropMargin: { type: 'number', minimum: 0, description: 'How far below a threshold the heat must cool before its level falls (default 5).' },
      decayPerSecond: { type: 'number', minimum: 0.001, description: 'Heat lost each second out of sight once cooling has begun (default 2).' },
      cooldownSeconds: { type: 'number', minimum: 0, description: 'Seconds out of sight before the heat cools (default 5).' },
      responseUnits: { type: 'array', items: { type: 'integer', minimum: 0 }, description: 'Responders each level calls, level 0 first, one more than thresholds (default 0, 2, 4, 8, 12, 16).' },
      ...CHECK_INPUT,
    },
    required: ['blueprintPath'],
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive.' },
      proof: { ...BOUNDARY, description: 'audit_wanted_system on the compiled class.' },
      levels: { type: 'integer', description: 'Wanted levels above 0.' },
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status added, redefaulted or kept}.' },
      functions: { type: 'array', items: { type: 'string' }, description: 'Functions it added, which other logic calls.' },
      dispatchers: { type: 'array', items: { type: 'string' }, description: 'Event dispatchers it added, which other logic binds.' },
    },
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    latency: 'interactive',
    resources: 'medium',
    plugins: BP_PLUGINS,
    exampleInput: { action: 'compile_wanted_system', blueprintPath: '/Game/Blueprints/BP_Player', thresholds: [15, 40, 70], responseUnits: [0, 2, 6, 12] },
  }),
];

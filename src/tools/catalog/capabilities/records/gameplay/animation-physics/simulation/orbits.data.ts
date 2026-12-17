/**
 * Orbital mechanics records (2 actions), answered by the EngineWirePhysics domain pack
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Orbits/): compile_orbits, audit_orbits.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../../model.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../../shared/play-test-props.js';
import { buildRecord } from '../../helpers.js';

const T = 'animation_physics';
const F = 'orbits';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const VEC = (description: string): JsonObject => ({ type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description });

const COMPILE_DIRECTOR_IN: Record<string, JsonObject> = {
  actorName: STR('The orbit director, by label (default <centre>_Orbits, or Orbits about a fixed point): placed when nothing answers to the name. An orbit director of that name is compiled again in place when it runs the Blueprint this call writes, and replaced by a director of that Blueprint when it runs another (a changed blueprintPath, a level saved as a copy, a director from before each got a Blueprint of its own; replaced says so). Any other actor answering to the name, or a director outside the caller\'s paths, is refused (ACTOR_NAME_TAKEN).'),
  blueprintPath: STR('Its Actor Blueprint. Default: the one the director of that name already runs when it serves that director alone, else one of its own, /Game/Orbits/<level>/BP_<actorName> (numbered _2, _3... when that one serves another actor), made when absent. The system is written as the class defaults, so a Blueprint that already serves another actor, in any loaded level (hidden ones too) or a saved one, is refused (BLUEPRINT_IN_USE).'),
};

const AUDIT_DIRECTOR_IN: Record<string, JsonObject> = {
  actorName: STR('The orbit director to read, by label or name (default the only one placed, hidden sublevels included; with several, AMBIGUOUS_DIRECTOR).'),
  blueprintPath: STR('Only directors of this Actor Blueprint.'),
};

const PROOF_IN: Record<string, JsonObject> = {
  spanSeconds: { type: 'number', minimum: 0, maximum: 1000000, description: 'Game seconds from Play\'s start the clearance is proved over, up to 1000000 (default one period of the slowest body).' },
  insertionErrorCm: { type: 'number', minimum: 0, description: 'Each body\'s start position may be off by this much on each axis: the apsis bounds (impact, soi) hold for every state in the box (default 0).' },
  velocityErrorFraction: { type: 'number', minimum: 0, maximum: 0.5, description: 'Each start velocity component may be off by this fraction of the speed (default 0).' },
  maxDepth: { type: 'integer', minimum: 0, maximum: 20, description: 'Halvings a clearance time segment may take before the pair is left unproved (default 12).' },
  maxSegments: { type: 'integer', minimum: 1, maximum: 1000000, description: 'Time segments all the clearance proofs together may take (default 20000), shared out evenly among the pairs proved in time; a pair still open when its share is spent is unproved, naming maxSegments.' },
  budgetMs: { type: 'integer', minimum: 100, maximum: 600000, description: 'Milliseconds for the whole call from its start, the proof included (default 120000). The proof runs off the game thread; a pair still open when they are spent is unproved, naming budgetMs.' },
  toleranceCm: { type: 'number', minimum: 0, description: 'placement: how far an actor may stand from where its orbit starts (default 1); the kept Play test allows this plus two frames of motion.' },
};

const AUDIT_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems', 'unproved'], description: 'ok: every rule proved for the real Kepler motion over the span; problems: a rule fails (each with its counterexample); unproved: nothing fails, but a pair could not be proved apart within maxDepth, maxSegments or budgetMs (its row\'s limit).' },
  problems: ROWS('Each problem: check (unbound, impact, third_law, soi, clearance, placement), count, text, at (up to 10).'),
  notes: ROWS('unproved pairs: check, count, text, at.'),
  bodies: ROWS('Per body: actor, orbits, semiMajorAxisCm, eccentricity, inclinationDeg, periodSeconds (orbit time), periapsisCm, apoapsisCm, provedPeriapsisCm and provedApoapsisCm (over the insertion box), parentSphereOfInfluenceCm (moons), startCm.'),
  pairs: ROWS('Pairs proved in time: a, b, neededCm, verdict (proved, violated, unproved), provedLeastCm, closestSeenCm and closestSeenAtSeconds (game time; when an instant was computed), segments, limit (unproved: maxDepth, maxSegments or budgetMs, the bound that stopped it). Pairs proved by disjoint apsis annuli are counted in pairsByAnnulus only.'),
  spanSeconds: NUM('Game seconds proved.'), orbitSpanSeconds: NUM('The same span in orbit seconds (times timeScale).'),
  pairsProved: NUM('Pairs proved apart.'), pairsByAnnulus: NUM('Of them, proved by the triangle inequality on disjoint apsis annuli.'),
  clearanceSegments: NUM('Time segments the clearance proofs took.'), provedLeastClearanceCm: NUM('A proved lower bound on the closest approach of any proved pair.'),
  maxSegments: NUM('The segment budget.'), budgetMs: NUM('The time budget of the whole call, in milliseconds.'),
  budgetSpent: { type: 'string', enum: ['none', 'maxSegments', 'budgetMs'], description: 'The budget that left some pair unproved (none: no budget did).' },
  proofMs: NUM('Wall time of the proof, in milliseconds.'), elapsedMs: NUM('Wall time of the call from its start until the proof ended, in milliseconds.'),
  director: STR('The director read.'),
};

const BODY: JsonObject = {
  type: 'object', additionalProperties: false, required: ['actor'],
  properties: {
    actor: STR('The body\'s actor, by label or name.'),
    parent: STR('Another listed body it orbits as a moon (default the centre).'),
    radiusCm: NUM('Its radius for clearance and impact (default its bounding radius).'),
    mu: NUM('Its own gravitational parameter (cm^3/s^2), when moons orbit it.'),
    surfaceGravity: NUM('Or its surface gravity (cm/s^2): mu is that times radiusCm squared.'),
    semiMajorAxisCm: NUM('Elements: the semi-major axis.'), eccentricity: { type: 'number', minimum: 0, maximum: 1, description: 'Eccentricity, from 0 (the default, a circle) to below 1; 1 (a parabola) is refused. Every value below 1 runs at full double precision.' },
    periapsisCm: NUM('Or the periapsis, with apoapsisCm: both fix a and e.'), apoapsisCm: NUM('The apoapsis, with periapsisCm.'),
    periodSeconds: NUM('Or the period in orbit seconds: a by Kepler\'s third law.'), altitudeCm: NUM('Or the height above the parent\'s radius of a circular orbit.'),
    inclinationDeg: NUM('Inclination to the XY plane (default 0).'), raanDeg: NUM('Longitude of the ascending node (default 0).'),
    argPeriapsisDeg: NUM('Argument of periapsis (default 0).'), trueAnomalyDeg: NUM('Where it starts on the orbit (default 0, at periapsis).'),
    meanAnomalyDeg: NUM('Or the start as a mean anomaly.'),
    fromPlacement: { type: 'boolean', description: 'A circular orbit through where the actor stands now, prograde about +Z (in place of elements).' },
    transfer: {
      type: 'object', additionalProperties: false, required: ['from', 'to', 'flightSeconds'],
      description: 'Or a craft on the Lambert transfer from one listed body to another (both about the centre, listed before the craft): it leaves from at departSeconds and meets to flightSeconds later (orbit seconds).',
      properties: { from: STR('The body it leaves.'), to: STR('The body it meets.'), departSeconds: NUM('Departure (default 0).'), flightSeconds: NUM('Time of flight.'), longWay: { type: 'boolean', description: 'The long way round (more than 180 degrees).' } },
    },
  },
};

export const ORBIT_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_orbits`, action: 'compile_orbits', family: F,
    topics: ['orbits', 'orbital mechanics', 'planets orbit a star', 'moons', 'kepler orbit', 'solar system', 'lambert transfer', 'orbit on rails', 'patched conics'],
    summary: 'Make bodies in the level orbit a centre (an actor, or centreLocation) and one another as moons, on exact Kepler orbits run by plain Blueprint nodes in the game (no plugin code at runtime). Each body\'s orbit is given by elements (semiMajorAxisCm, periapsisCm with apoapsisCm, periodSeconds or altitudeCm; eccentricity, inclination, node, periapsis argument, start anomaly), by fromPlacement (a circle through where it stands), or as a Lambert transfer from one body to another (universal variables, Newton on dual-number derivatives; the reply gives the departure delta-v and the arrival miss). The centre pulls with mu or surfaceGravity; a moon\'s parent needs its own. A director holds the system: an actor (actorName, default <centre>_Orbits) of an Actor Blueprint of its own (default /Game/Orbits/<level>/BP_<actorName>, made when absent), whose class defaults the system is written as, so a Blueprint that already serves another actor is refused. An orbit director already placed under that name is compiled again in place when it runs that Blueprint, and replaced by a director of it when it runs another (replaced is then true). A body another placed orbit director already moves is refused (BODY_IN_USE): both would move it every tick in Play. On 5.4 and later so is a body that an orbit director in a part of a World Partition level the editor has not loaded (a region or data layer) refers to: the descriptor World Partition keeps of an unloaded actor names the actors it refers to but not whether as a body or as its centre, so the compile asks for that director to be loaded first (before 5.4 only loaded directors are seen; one whose deletion is not saved yet does not count). Its Tick advances an orbit clock by timeScale and solves Kepler\'s equation for every body, parents first, without a loop: Markley\'s method (the root of a cubic, then one fifth-order correction), exact to rounding at any eccentricity below 1, and moves each body to its parent\'s place plus its orbit; the Blueprint keeps which recipe wrote that graph (its OrbitRecipe default), which audit_orbits checks. The director is placed (or compiled again in place), the bodies are set Movable and put where their orbits start, and what the director then holds is proved by audit_orbits\' rules (proof, verdict) off the game thread, within maxSegments and budgetMs; the reply answers only for a system the level still holds when the proof ends. With keepPlayTest, where each body must be at game seconds 1, 2 and 3 is kept as a Play test. Refused before anything is written: EDITOR_STATE_MISMATCH (Play is running), EDITOR_NOT_READY, INVALID_ARGUMENT, ACTOR_NOT_FOUND, NO_SOLUTION (no elliptic Lambert transfer), ACTOR_NAME_TAKEN, BODY_IN_USE (the other director named when the caller may see it), BLUEPRINT_IN_USE, NOT_AN_ACTOR_BLUEPRINT, PATH_NOT_PERMITTED (a new Blueprint\'s path, or the level a new director goes in, outside the caller\'s paths), ENGINE_CONTENT, INVALID_PATH, ASSET_ALREADY_EXISTS; making a new Blueprint: PACKAGE_ERROR, CREATE_FAILED; writing it (the Blueprint left as it was): NAME_CONFLICT, VARIABLE_TYPE_CONFLICT, FUNCTION_EXISTS, BEHAVIOUR_IN_USE, DEFAULT_NOT_APPLIED, BEHAVIOUR_BREAKS_COMPILE, STEP_FAILED or the failing step\'s own code. The Blueprint is then compiled and saved, and the level changed last, as one undo step (an undo cannot take the saved Blueprint back, so the director keeps the id of the build its class was compiled for, OrbitBuild, and the level\'s, OrbitLevelBuild, set in that step: when they differ, a recompile undone or the level not saved after it, it prints so when Play begins and moves nothing, and audit_orbits refuses it with BUILD_MISMATCH, until compiled again); after the Blueprint was written, SAVE_FAILED, SPAWN_FAILED and READBACK_FAILED leave the level as it was and put the Blueprint\'s earlier recipe back (the reply says so), so a placed director keeps running what it ran. When the proof ends: ACTOR_NOT_FOUND (the director left the level while its proof ran) or LEVEL_CHANGED (another level was opened, or the director\'s system or a body changed meanwhile): compile again.',
    whenToUse: ['Planets, moons, asteroids or craft should move on real orbits in the game, with the orbits proved clear of one another and of the centre.'],
    whenNotToUse: ['Bodies should fall under simulated physics forces (Chaos rigid bodies).', 'Only an existing system is checked (audit_orbits).'],
    inputProps: {
      centre: STR('The actor the system orbits; it may move, and the system follows it.'),
      centreLocation: VEC('Or a fixed centre point (default the origin).'),
      centreRadiusCm: NUM('The centre\'s radius (default its bounding radius over the square root of 3).'),
      mu: NUM('The centre\'s gravitational parameter, cm^3/s^2.'), surfaceGravity: NUM('Or its surface gravity, cm/s^2 (mu is that times its radius squared).'),
      keepOutCm: { type: 'number', minimum: 0, description: 'Clearance above the centre\'s radius no periapsis may enter (an atmosphere; default 0).' },
      timeScale: { type: 'number', minimum: 0.000001, description: 'Orbit seconds per game second, above 0 (default 1).' },
      bodies: { type: 'array', minItems: 1, maxItems: 32, items: BODY, description: 'The bodies, in any order (parents are placed before their moons).' },
      ...COMPILE_DIRECTOR_IN, ...PROOF_IN, ...PLAY_TEST_IN,
    },
    required: ['bodies'],
    outputProps: {
      verdict: AUDIT_OUT.verdict, proof: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'audit_orbits\' report on the director just written.' },
      blueprintPath: STR('The director Blueprint.'), director: STR('The placed director.'),
      replaced: { type: 'boolean', description: 'An orbit director of that name ran another Blueprint and was replaced by one of this Blueprint.' },
      transfers: ROWS('Per transfer: craft, from, to, departSeconds and flightSeconds (game time), deltaVCmS (the burn against the body left), arrivalMissCm, lambertIterations.'),
      ...PLAY_TEST_OUT,
    },
    outputRequired: ['verdict', 'blueprintPath', 'director'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_orbits', centre: 'Sun', mu: 4e12, bodies: [{ actor: 'Planet', semiMajorAxisCm: 20000, eccentricity: 0.1, mu: 2e10 }, { actor: 'Moon', parent: 'Planet', altitudeCm: 1500 }] },
    exampleOutput: { success: true, message: 'Orbits compiled: 2 bodies about Sun in Sun_Orbits, 0 transfer(s); proof ok. Press Play to run them.', verdict: 'ok', blueprintPath: '/Game/Orbits/Solar/BP_Sun_Orbits.BP_Sun_Orbits', director: 'Sun_Orbits' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_orbits`, action: 'audit_orbits', family: F,
    topics: ['audit orbits', 'orbit collision check', 'prove orbits clear', 'orbit stability', 'sphere of influence check', 'kepler third law check'],
    summary: 'Prove the orbits a placed orbit director runs, changing nothing: the director is the one actorName names, or the only one placed; the system is read back from its variables (what the game will run; arrays that are not one Kepler ellipse per body, or a timeScale not above 0, are refused: compile again), and each rule is proved for the real Kepler motion, rounding included, never by sampling. unbound and impact: each periapsis, bounded over a box of insertion errors by Taylor model arithmetic on the orbit\'s invariants (angular momentum, eccentricity vector), clears its parent\'s radius plus its own (plus keepOutCm about the centre). third_law: the bodies about one parent imply one mu. soi: a moon\'s proved apoapsis stays inside its parent\'s Laplace sphere of influence (at the parent\'s periapsis). clearance: no two bodies, nor a moon and the centre, come closer than their radii over spanSeconds: disjoint apsis annuli about one parent prove a pair at once; any other pair is proved by Taylor models of Kepler\'s solution in time (Newton on the polynomials, its error bounded by the mean value theorem), branch and bound over time segments, and a pair found too close gives the instant (violated). The clearance proof runs off the game thread within maxSegments and budgetMs; a pair either stops is unproved, naming it. placement: each actor stands where its orbit starts. A director compiled by another version of compile_orbits (no OrbitRecipe default, or another value: the version before solved Kepler\'s equation in eight Newton steps, which leaves a body far off its orbit above about e = 0.99) runs another graph than the motion proved, and is refused (DIRECTOR_OUTDATED): compile it again. The reply answers only for a system the level still holds when the proof ends. Refused: BLUEPRINT_NOT_FOUND, NOT_AN_ACTOR_BLUEPRINT, ACTOR_NOT_FOUND, AMBIGUOUS_DIRECTOR, NOT_AN_ORBIT_DIRECTOR, DIRECTOR_OUTDATED, BUILD_MISMATCH (the level holds another compile than the director\'s Blueprint, as after undoing a recompile: in Play it moves nothing), INVALID_ARGUMENT, PIE_ACTIVE (Play is running: the orbits are read from the editor level), EDITOR_NOT_READY; when the proof ends, ACTOR_NOT_FOUND (the director left the level while its proof ran) or LEVEL_CHANGED (another level was opened, or the director\'s system or a body changed meanwhile): audit again.',
    whenToUse: ['An orbit system (from compile_orbits) should be shown collision-free and stable before Play, or rechecked after edits.'],
    whenNotToUse: ['No system exists yet (compile_orbits).'],
    inputProps: { ...AUDIT_DIRECTOR_IN, ...PROOF_IN },
    required: [],
    outputProps: AUDIT_OUT, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'audit_orbits', insertionErrorCm: 50, velocityErrorFraction: 0.001 },
    exampleOutput: { success: true, message: 'Orbits audited: ok (2 bodies).', verdict: 'ok', pairsProved: 1, provedLeastClearanceCm: 15220 },
  }),
];

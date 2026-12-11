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

const DIRECTOR_IN: Record<string, JsonObject> = {
  blueprintPath: STR('The orbit director Actor Blueprint (default /Game/Orbits/BP_OrbitDirector; compile_orbits makes it when nothing is there).'),
  actorName: STR('The placed director, by label (default the first of the Blueprint in the level; compile_orbits places one when none is).'),
};

const PROOF_IN: Record<string, JsonObject> = {
  spanSeconds: { type: 'number', minimum: 0, description: 'Game seconds from Play\'s start the clearance is proved over (default one period of the slowest body).' },
  insertionErrorCm: { type: 'number', minimum: 0, description: 'Each body\'s start position may be off by this much on each axis: the apsis bounds (impact, soi) hold for every state in the box (default 0).' },
  velocityErrorFraction: { type: 'number', minimum: 0, maximum: 0.5, description: 'Each start velocity component may be off by this fraction of the speed (default 0).' },
  maxDepth: { type: 'integer', minimum: 0, maximum: 20, description: 'Halvings a clearance time segment may take before the pair is left unproved (default 12).' },
  toleranceCm: { type: 'number', minimum: 0, description: 'placement: how far an actor may stand from where its orbit starts (default 1); the kept Play test allows this plus two frames of motion.' },
};

const AUDIT_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems', 'unproved'], description: 'ok: every rule proved for the real Kepler motion over the span; problems: a rule fails (each with its counterexample); unproved: nothing fails, but a pair could not be proved apart at the finest segment.' },
  problems: ROWS('Each problem: check (unbound, impact, third_law, soi, clearance, placement), count, text, at (up to 10).'),
  notes: ROWS('unproved pairs: check, count, text, at.'),
  bodies: ROWS('Per body: actor, orbits, semiMajorAxisCm, eccentricity, inclinationDeg, periodSeconds (orbit time), periapsisCm, apoapsisCm, provedPeriapsisCm and provedApoapsisCm (over the insertion box), parentSphereOfInfluenceCm (moons), startCm.'),
  pairs: ROWS('Pairs proved in time: a, b, neededCm, verdict (proved, violated, unproved), provedLeastCm, closestSeenCm, closestSeenAtSeconds (game time), segments. Pairs proved by disjoint apsis annuli are counted in pairsByAnnulus only.'),
  spanSeconds: NUM('Game seconds proved.'), orbitSpanSeconds: NUM('The same span in orbit seconds (times timeScale).'),
  pairsProved: NUM('Pairs proved apart.'), pairsByAnnulus: NUM('Of them, proved by the triangle inequality on disjoint apsis annuli.'),
  clearanceSegments: NUM('Time segments the clearance proofs took.'), provedLeastClearanceCm: NUM('A proved lower bound on the closest approach of any proved pair.'),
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
    semiMajorAxisCm: NUM('Elements: the semi-major axis.'), eccentricity: { type: 'number', minimum: 0, maximum: 0.99, description: 'Eccentricity (default 0, a circle).' },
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
    summary: 'Make bodies in the level orbit a centre (an actor, or centreLocation) and one another as moons, on exact Kepler orbits run by plain Blueprint nodes in the game (no plugin code at runtime). Each body\'s orbit is given by elements (semiMajorAxisCm, periapsisCm with apoapsisCm, periodSeconds or altitudeCm; eccentricity, inclination, node, periapsis argument, start anomaly), by fromPlacement (a circle through where it stands), or as a Lambert transfer from one body to another (universal variables, Newton on dual-number derivatives; the reply gives the departure delta-v and the arrival miss). The centre pulls with mu or surfaceGravity; a moon\'s parent needs its own. A director Actor Blueprint (made at blueprintPath when absent) holds the system: its Tick advances an orbit clock by timeScale and solves Kepler\'s equation by Newton for every body, parents first, moving each to its parent\'s place plus its orbit. The director is placed (or reused), the bodies are set Movable and put where their orbits start, and the result is proved by audit_orbits\' rules on what the director holds (proof, verdict). With keepPlayTest, where each body must be at game seconds 1, 2 and 3 is kept as a Play test. One undo step for the level; the Blueprint is compiled and saved. Refused: ACTOR_NOT_FOUND, INVALID_ARGUMENT, NO_SOLUTION (no elliptic Lambert transfer), NOT_AN_ACTOR_BLUEPRINT, CREATE_FAILED, PIE_ACTIVE, EDITOR_NOT_READY. SPAWN_FAILED and READBACK_FAILED come after the director Blueprint was written.',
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
      ...DIRECTOR_IN, ...PROOF_IN, ...PLAY_TEST_IN,
    },
    required: ['bodies'],
    outputProps: {
      verdict: AUDIT_OUT.verdict, proof: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'audit_orbits\' report on the director just written.' },
      blueprintPath: STR('The director Blueprint.'), director: STR('The placed director.'),
      transfers: ROWS('Per transfer: craft, from, to, departSeconds and flightSeconds (game time), deltaVCmS (the burn against the body left), arrivalMissCm, lambertIterations.'),
      ...PLAY_TEST_OUT,
    },
    outputRequired: ['verdict', 'blueprintPath', 'director'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_orbits', centre: 'Sun', mu: 4e12, bodies: [{ actor: 'Planet', semiMajorAxisCm: 20000, eccentricity: 0.1, mu: 2e10 }, { actor: 'Moon', parent: 'Planet', altitudeCm: 1500 }] },
    exampleOutput: { success: true, message: 'Orbits compiled: 2 bodies about Sun in BP_OrbitDirector, 0 transfer(s); proof ok. Press Play to run them.', verdict: 'ok', blueprintPath: '/Game/Orbits/BP_OrbitDirector.BP_OrbitDirector', director: 'BP_OrbitDirector' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_orbits`, action: 'audit_orbits', family: F,
    topics: ['audit orbits', 'orbit collision check', 'prove orbits clear', 'orbit stability', 'sphere of influence check', 'kepler third law check'],
    summary: 'Prove the orbits a placed orbit director runs, changing nothing: the system is read back from the director\'s variables (what the game will run), and each rule is proved for the real Kepler motion, rounding included, never by sampling. unbound and impact: each periapsis, bounded over a box of insertion errors by Taylor model arithmetic on the orbit\'s invariants (angular momentum, eccentricity vector), clears its parent\'s radius plus its own (plus keepOutCm about the centre). third_law: the bodies about one parent imply one mu. soi: a moon\'s proved apoapsis stays inside its parent\'s Laplace sphere of influence (at the parent\'s periapsis). clearance: no two bodies, nor a moon and the centre, come closer than their radii over spanSeconds: disjoint apsis annuli about one parent prove a pair at once; any other pair is proved by Taylor models of Kepler\'s solution in time (Newton on the polynomials, its error bounded by the mean value theorem), branch and bound over time segments, and a pair found too close gives the instant (violated). placement: each actor stands where its orbit starts. Refused: BLUEPRINT_NOT_FOUND, NOT_AN_ACTOR_BLUEPRINT, ACTOR_NOT_FOUND, NOT_AN_ORBIT_DIRECTOR, EDITOR_NOT_READY.',
    whenToUse: ['An orbit system (from compile_orbits) should be shown collision-free and stable before Play, or rechecked after edits.'],
    whenNotToUse: ['No system exists yet (compile_orbits).'],
    inputProps: { ...DIRECTOR_IN, ...PROOF_IN },
    required: [],
    outputProps: AUDIT_OUT, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'audit_orbits', insertionErrorCm: 50, velocityErrorFraction: 0.001 },
    exampleOutput: { success: true, message: 'Orbits audited: ok (2 bodies).', verdict: 'ok', pairsProved: 1, provedLeastClearanceCm: 15220 },
  }),
];

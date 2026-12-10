/**
 * Camera envelope records (2 actions): compile_camera_envelope fits a Character's spring-arm camera to an area (the
 * longest arm that keeps the pawn in view everywhere it can stand, in every direction it can look) and proves it with
 * audit_camera_envelope, which also holds the engine's own spring arm to the model it judges with.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';

const T = 'manage_character';
const F = 'camera_envelope';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const VEC = { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } } } as const;
export const ENVELOPE_AREA_PROPS = {
  area: { type: 'string', description: 'An actor or volume whose bounds, raised 4 m so its own top counts as floor, are the area (or give center and extent).' },
  center: { ...VEC, description: 'The area\'s centre.' },
  extent: { ...VEC, description: 'Its half size (default 1500, 1500, 500).' },
  maxPoints: { type: 'integer', minimum: 16, maximum: 4000, description: 'Most grid cells sampled for stand points (default 400).' },
  from: { 'x-unreal-reflection-boundary': true, description: 'Where the player starts: an actor label, [x, y, z] or {x, y, z}, standing on the floor under it: refused (INVALID_ARGUMENT) when no floor lies under it, or no surface sampled is a walk or a drop from that floor. Only the surfaces it reaches from there (walking, falling, jumping with its own movement) are judged, not a roof or tree top it never gets to. Default the player starts in the area; with none, every surface.' },
  pitches: { type: 'array', items: { type: 'number', minimum: -89, maximum: 89 }, description: 'View pitches judged, degrees, negative looking down (default -45, -20, 0, 20).' },
  yaws: { type: 'integer', minimum: 4, maximum: 64, description: 'Headings all round (default 12).' },
  minArmFraction: { type: 'number', minimum: 0.05, maximum: 1, description: 'A view is crushed when the arm keeps less than this share of its length (default 0.4).' },
  coverage: { type: 'number', minimum: 0, maximum: 1, description: 'Share of views that must not be crushed (default 0.9).' },
  popCm: { type: 'number', minimum: 10, maximum: 5000, description: 'An arm change between neighbouring yaws past this is a pop (default 150).' },
} as const;
const RULES = 'collision (the arm sweeps its probe), crush (at least coverage of the views keep minArmFraction of the arm), sight (no view hides the pawn\'s head from the camera), clip (no camera inside something), pops (at most one neighbouring-yaw pair in twenty jumps by popCm) and engine (the class spawned at stand points with its real spring arm ticked puts the camera where the model does, within 1 cm)';
const AUDIT_OUTPUT = {
  verdict: { type: 'string', description: 'pass or fail.' },
  arm: { type: 'string', description: 'The spring arm judged.' },
  armLength: { type: 'number', description: 'Its TargetArmLength.' },
  probeSize: { type: 'number', description: 'Its ProbeSize.' },
  points: { type: 'integer', description: 'Stand points.' },
  from: { type: 'array', items: { type: 'string' }, description: 'What the stand points were reached from (from, or the player starts in the area); empty: every surface was judged.' },
  unreached: { type: 'integer', description: 'Surfaces in the area the pawn never reaches from there, left unjudged.' },
  budgetExhausted: { type: 'boolean', description: 'Present when the time ran out before every jump between surfaces was tried: no surface is then left out as unreached, every one in the area is judged as with no start, and from is empty.' },
  views: { type: 'integer', description: 'Views judged.' },
  kept: { type: 'number', description: 'Share of views not crushed.' },
  meanArm: { type: 'number', description: 'Mean arm length kept, cm.' },
  occluded: { type: 'integer', description: 'Views hiding the pawn.' },
  clipping: { type: 'integer', description: 'Views with the camera inside something.' },
  pops: { type: 'integer', description: 'Neighbouring-yaw jumps.' },
  rules: { ...BOUNDARY, description: 'collision, crush, sight, clip, pops and engine, each {checked, failed}.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'The first few of each rule.' },
} as const;

export const CAMERA_ENVELOPE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.compile_camera_envelope`, action: 'compile_camera_envelope', family: F,
    topics: ['third person camera', 'camera clips through walls', 'camera too close', 'spring arm length', 'camera boom', 'arena camera', 'camera collision', 'fit the camera to the level'],
    summary: `Fit a Character Blueprint's spring-arm camera to an area and prove it. Where the pawn can stand in the area (downward traces on a grid, where its own capsule fits on walkable floor, and of those only what it reaches from where it starts: from, default the player starts in the area) and in every view (yaws all round, the pitches asked), the camera is placed as USpringArmComponent places it: back from the arm's origin by TargetArmLength, out by SocketOffset, then swept with a ProbeSize sphere and stopped at the first block. For probe sizes 12 and 20 and a few socket heights (or socketHeight), the longest arm between minArm and maxArm that keeps the envelope is found by bisection, and the longest overall is written to the arm's defaults (shoulder sets SocketOffset Y), with collision on; a Blueprint with no arm first gets CameraBoom (following the controller) and FollowCamera. Compiled and saved. The proof is audit_camera_envelope: ${RULES}. Refused: NOT_A_CHARACTER_BLUEPRINT, RIG_INHERITED, NO_STAND_POINTS, ACTOR_NOT_FOUND, INVALID_ARGUMENT, PIE_ACTIVE, BLUEPRINT_NOT_FOUND.`,
    whenToUse: ['A third-person camera should keep the player in view in a level or arena: no clipping into walls, no sudden zooms, as long an arm as the space allows.'],
    whenNotToUse: ['Checking one: audit_camera_envelope.', 'Setting arm values by hand: configure_camera_component.'],
    inputProps: { blueprintPath: P.blueprintPath, ...ENVELOPE_AREA_PROPS,
      minArm: { type: 'number', minimum: 50, maximum: 3000, description: 'Shortest arm tried, cm (default 150).' },
      maxArm: { type: 'number', minimum: 50, maximum: 3000, description: 'Longest arm tried, cm (default 600).' },
      shoulder: { type: 'number', description: 'SocketOffset Y, over-the-shoulder offset, cm (default the arm\'s own).' },
      socketHeight: { type: 'number', description: 'SocketOffset Z to use (default: its own, 30 and 60 are tried).' } },
    required: ['blueprintPath'],
    effect: 'write', behavior: { idempotency: 'idempotent', longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict.' },
      proof: { ...BOUNDARY, description: 'audit_camera_envelope on the result.' },
      armLength: { type: 'number', description: 'The arm written, cm.' },
      probeSize: { type: 'number', description: 'The probe written.' },
      socketOffset: { type: 'array', items: { type: 'number' }, description: 'The socket offset written.' },
      fits: { type: 'boolean', description: 'Some arm kept the envelope; false: the best kept is written and the proof fails.' },
      rigAdded: { type: 'boolean', description: 'CameraBoom and FollowCamera were added.' },
      tried: { type: 'integer', description: 'Arms evaluated.' },
      points: { type: 'integer', description: 'Stand points.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
    },
    exampleInput: { action: 'compile_camera_envelope', blueprintPath: '/Game/Characters/BP_Hero', area: 'ArenaVolume' } }),
  buildRecord({ parentTool: T, id: `${T}.audit_camera_envelope`, action: 'audit_camera_envelope', family: F,
    topics: ['check the camera', 'camera goes into walls', 'player hidden behind wall', 'camera pops'],
    summary: `Judge a Character Blueprint's spring-arm camera over an area as it stands; the level is left as it was. Rules: ${RULES}. Only the surfaces the pawn reaches from from (default the player starts in the area) are judged. Refused: NO_SPRING_ARM, NOT_A_CHARACTER_BLUEPRINT, NO_STAND_POINTS, ACTOR_NOT_FOUND, INVALID_ARGUMENT, BLUEPRINT_NOT_FOUND.`,
    whenToUse: ['A third-person camera should be checked in a level or arena: does it clip, hide the player, or pop.'],
    whenNotToUse: ['Fitting one: compile_camera_envelope.'],
    inputProps: { blueprintPath: P.blueprintPath, ...ENVELOPE_AREA_PROPS }, required: ['blueprintPath'],
    effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: AUDIT_OUTPUT,
    exampleInput: { action: 'audit_camera_envelope', blueprintPath: '/Game/Characters/BP_Hero', center: { x: 0, y: 0, z: 100 }, extent: { x: 2000, y: 2000, z: 400 } } }),
];

/**
 * audit_arena (1 action): a combat space judged for play with the player's own pawn: its floor, the surfaces with no
 * way back, room to fight, headroom to jump, where enemies spawn, and (with a Character Blueprint) its camera.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ENVELOPE_AREA_PROPS } from '../gameplay/manage-character/camera-envelope.js';
import { buildWorldRecord } from './builder.js';

const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const { maxPoints: _maxPoints, from: _from, ...AREA } = ENVELOPE_AREA_PROPS;

export const LEVEL_ARENA_RECORDS: readonly CapabilityRecordSource[] = [
  buildWorldRecord({
    parentTool: 'manage_level_structure', action: 'audit_arena', dispatchAction: 'audit_arena',
    topics: ['arena check', 'combat arena', 'is this arena playable', 'soft lock pit', 'enemy spawn points', 'boss room', 'fight space', 'room to fight', 'low ceiling'],
    family: 'arena',
    summary: 'Judge a combat space for play with the player\'s own pawn; the level is left as it was. The area is sampled as prove_reachable samples it: where the pawn\'s capsule stands on walkable floor, walks between cells, and falls or jumps between surfaces. The main floor is the walk-connected surface the start stands on (start, else a PlayerStart in the area), else the largest. Rules: start (the start stands on a surface sampled), floor (the main floor is at least minFloor m2), traps (no surface the player can fall or jump to from the main floor lacks a way back, a soft lock), room (somewhere on it a disc of clearRadius is clear of walls and edges, by an exact distance transform over its cells), headroom (at most headroomShare of it lies under a ceiling lower than a jump needs), spawns (each of spawns and each actor tagged mcp.spawn in the area stands where it can come to the main floor, spawnSpacing from the others and safeRadius from the start) and camera (camera, a Character Blueprint, keeps its spring-arm envelope over the main floor as audit_camera_envelope judges it). verdict is inconclusive when budgetMs ran out before every jump was tried. Refused: INVALID_ARGUMENT (no area, or a pawn that is no Character), ACTOR_NOT_FOUND, NO_STAND_POINTS, BLUEPRINT_NOT_FOUND, COMPONENT_NOT_FOUND (a camera Blueprint with no spring arm).',
    whenToUse: ['A combat arena, boss room or encounter space should be checked before play: can the player fall somewhere with no way out, is there room to fight, can enemies spawned there reach the player.'],
    whenNotToUse: ['Whether goals are reachable along a level: manage_ai prove_reachable.', 'Doors and keys: manage_ai verify_lock_and_key.', 'Fitting the camera: manage_character compile_camera_envelope.'],
    inputProps: {
      ...AREA,
      pawnClass: { type: 'string', description: 'The Character class whose capsule and movement sample the area (default the level game mode\'s pawn).' },
      start: { description: 'The player start: an actor name or a point {x, y, z} (default a PlayerStart in the area).' },
      spawns: { type: 'array', items: { description: 'An actor name or a point {x, y, z}.' }, description: 'Enemy spawn points, besides actors tagged mcp.spawn in the area.' },
      camera: { type: 'string', description: 'A Character Blueprint whose spring-arm camera is judged over the main floor (up to 200 points).' },
      minFloor: { type: 'number', minimum: 0, description: 'Smallest main floor, m2 (default 100).' },
      clearRadius: { type: 'number', minimum: 0, description: 'Radius of the clear disc needed, cm (default 300).' },
      headroom: { type: 'number', minimum: 0, description: 'Height over the floor a jump needs, cm (default the pawn\'s jump apex plus its capsule height plus 20).' },
      headroomShare: { type: 'number', minimum: 0, maximum: 1, description: 'Share of the main floor allowed under less headroom (default 0.1).' },
      spawnSpacing: { type: 'number', minimum: 0, description: 'Least distance between spawns, cm (default 400).' },
      safeRadius: { type: 'number', minimum: 0, description: 'Least distance from a spawn to the start, cm (default 600).' },
      maxCells: { type: 'integer', minimum: 100, maximum: 100000, description: 'Most grid cells sampled (default 6000).' },
      budgetMs: { type: 'integer', minimum: 500, maximum: 20000, description: 'Milliseconds for trying jumps (default 8000).' },
    },
    required: [], effect: 'read', behavior: { longRunning: true }, costLatency: 'long-running', costResources: 'medium',
    outputProps: {
      verdict: { type: 'string', enum: ['pass', 'fail', 'inconclusive'], description: 'inconclusive: nothing failed but budgetMs ran out.' },
      floorArea: { type: 'number', description: 'The main floor, m2.' },
      groups: { type: 'integer', description: 'Walk-connected surfaces sampled.' },
      trapped: { type: 'integer', description: 'Surfaces reached from the main floor with no way back.' },
      room: { type: 'number', description: 'Radius of the widest clear disc on the main floor, cm.' },
      widest: { type: 'array', items: { type: 'number' }, description: 'Its centre.' },
      headroom: { type: 'number', description: 'The headroom judged, cm.' },
      lowCeiling: { type: 'integer', description: 'Main floor cells under less.' },
      spawns: { type: 'integer', description: 'Spawns judged.' },
      cells: { type: 'integer', description: 'Stand points sampled.' },
      camera: { ...BOUNDARY, description: 'camera: points, views, kept, occluded, clipping, pops.' },
      rules: { ...BOUNDARY, description: 'start, floor, traps, room, headroom, spawns and camera, each {checked, failed}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'The first few of each rule.' },
    },
    exampleInput: { action: 'audit_arena', area: 'ArenaVolume', pawnClass: '/Game/Characters/BP_Hero_C', camera: '/Game/Characters/BP_Hero' },
    exampleOutput: { success: true, message: 'The arena holds: 324 m2 of floor, room 600 cm, 4 spawns', verdict: 'pass', floorArea: 324, groups: 2, trapped: 0, room: 600, spawns: 4 },
  }),
];

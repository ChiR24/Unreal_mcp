/**
 * inspect query_world (world.query): the level as a four-layer spatial memory kept between calls. The plugin's
 * Domains/Inspect/World holds it.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const VEC = { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 } as const;
const BOUNDARY_ROWS = { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } } as const;
const QUERIES = ['summary', 'near', 'within', 'locate', 'room', 'route', 'rooms', 'areas'] as const;

export const WORLD_GRAPH_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'inspect',
    action: 'query_world',
    dispatchAction: 'query_world',
    domain: 'inspect',
    family: 'world-graph',
    editorStates: ['edit', 'pie', 'simulate'],
    topics: ['what is near', 'nearest objects', 'which room is it in', 'what is on the table', 'route between rooms', 'list the rooms', 'which building', 'spatial query', 'scene graph', 'objects in a room', 'actors in box'],
    summary:
      'Ask the level spatial questions from a memory of it kept between calls, in four layers (after the Hydra 3D scene graph): objects (every actor\'s box, as control_actor list reads it, filed in a 10 m hash grid), places (the walkable nav mesh sampled every metre), rooms (those places split at narrow doorways into rooms and corridors, with their doors, as analyze_level_layout reads them) and areas (rooms under a roof joined through their doors into buildings; open-air ones into outdoor areas). ' +
      'Each call first checks the box every actor\'s components hold now against what it filed and files again only those that changed (moved, re-meshed, a child component moved, a spline edited), were added or went (timing says how many and how long); the room layers are built on the first question that needs them (and kept when the level has none) and again when the nav mesh\'s polygons change or a static floor, wall or roof (a primitive that is not Movable and affects navigation or blocks visibility) is added, moved or removed where they were sampled. ' +
      'query: summary (the layers\' sizes); near (actorName or point, the closest objects, nearest first, with radius only those within it; equally near, the smaller first); within (point and extent: the objects overlapping that box); locate (actorName: what it rests on, what rests on it and what its box holds, from the boxes); room (room, actorName or point: that room and the objects standing in it); route (actorName or point to toActor or toPoint: the rooms and doors a walk passes, fewest metres); rooms; areas. className, tag and filter (a label or name part) narrow the objects; withRooms adds each object\'s room and area. limit caps rows (default 25, at most 500). ' +
      'The PIE world while Play runs, else the editor level. Read only. Refusals: NAV_DATA_MISSING, NAV_REBUILD_NEEDED or NAV_BUILD_IN_PROGRESS for the room questions, NOT_IN_A_ROOM, NO_ROUTE, INVALID_ARGUMENT.',
    whenToUse: [
      'Finding what is near something, or what is on or in it, in a large level without listing every actor.',
      'Asking which room or building an actor is in, what a room holds, or which rooms a walk passes.',
      'Asking many spatial questions in a row: the graph is kept, so each costs what it touches.',
    ],
    whenNotToUse: [
      'Judging relations by traces with facing, mounted and patterns (rows, rings): use control_actor describe_relations.',
      'Chokes, dead ends and sightlines of the layout: use manage_ai analyze_level_layout.',
    ],
    inputProps: {
      query: { type: 'string', enum: QUERIES, description: 'The question (default summary).' },
      actorName: { type: 'string', description: 'The actor the question is about or starts from (label, name or path).' },
      point: { ...VEC, description: 'A world point [x, y, z] instead of an actor; with within, the box centre.' },
      radius: { type: 'number', minimum: 0, description: 'near: only objects whose boxes come within this many cm.' },
      extent: { ...VEC, description: 'within: half the box size per axis, in cm.' },
      room: { type: 'integer', minimum: 0, description: 'room: the room by number, as rooms lists them.' },
      toActor: { type: 'string', description: 'route: the actor the walk goes to.' },
      toPoint: { ...VEC, description: 'route: the point the walk goes to.' },
      className: { type: 'string', maxLength: 256, description: 'Only objects whose class name holds this.' },
      tag: { type: 'string', maxLength: 256, description: 'Only objects with this actor tag.' },
      filter: { type: 'string', maxLength: 256, description: 'Only objects whose label or name holds this.' },
      withRooms: { type: 'boolean', description: 'Add room and area to each object row (builds the room layers).' },
      limit: { type: 'integer', minimum: 1, maximum: 500, description: 'Rows at most (default 25).' },
    },
    required: [],
    outputProps: {
      objects: { ...BOUNDARY_ROWS, description: 'Object rows: name, class, center, extent (cm), distance (near), room and area (withRooms).' },
      matched: { type: 'integer', description: 'within: objects overlapping the box; near with radius: objects within it (both before limit).' },
      truncated: { type: 'boolean', description: 'within, or near with radius: more objects match than limit listed.' },
      object: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'locate: the actor.' },
      restsOn: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'locate: the highest box its bottom meets.' },
      onTop: { ...BOUNDARY_ROWS, description: 'locate: boxes resting on its top.' },
      holds: { ...BOUNDARY_ROWS, description: 'locate: boxes inside its box.' },
      room: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'room: number, kind (room or corridor), center, floorM2, area, joins (the rooms through its doors), objects.' },
      rooms: { ...BOUNDARY_ROWS, description: 'rooms, or route: the rooms passed in order.' },
      doors: { type: 'array', items: VEC, description: 'route: the doors crossed, in order.' },
      metres: { type: 'number', description: 'route: the walk, door to door.' },
      areas: { ...BOUNDARY_ROWS, description: 'areas: number, kind (building or outdoors), rooms, min, max, objects.' },
      layers: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'objects, places, rooms, doors, areas, roomsAgeSeconds (-1 until built).' },
      timing: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'sweepMs (bringing the object layer up to date), totalMs, and the actors added, moved and removed since the last call.' },
    },
    outputRequired: ['layers', 'timing'],
    effect: 'read',
    exampleInput: { action: 'query_world', query: 'near', actorName: 'Table_01', radius: 300, limit: 10 },
    exampleOutput: {
      success: true, message: '3 nearest object(s) within 300 cm.',
      objects: [{ name: 'Chair_1', class: 'StaticMeshActor', center: [120, 40, 45], extent: [30, 30, 45], distance: 12 }],
      layers: { objects: 48210, places: 9120, rooms: 64, doors: 81, areas: 6, roomsAgeSeconds: 12 },
      timing: { sweepMs: 6.1, totalMs: 6.4, added: 0, moved: 1, removed: 0 },
    },
  }),
];

/**
 * ArchViz records (2 actions, archviz family): compile_archviz_views places presentation cameras in rooms by coverage,
 * and proves them with audit_archviz_views, which judges any cine cameras by the conventions of architectural photography.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { int, num, str } from '../shared/schema-props.js';

const F = 'archviz';
const XYZ = { type: 'object', additionalProperties: false, required: ['x', 'y', 'z'], properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } } } as const;
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const ROOMS = {
  type: 'array',
  items: {
    type: 'object', additionalProperties: false,
    properties: {
      name: str('The room\'s name, used in camera labels (default Room<N>).'),
      room: { type: 'object', additionalProperties: false, required: ['min', 'max'], properties: { min: XYZ, max: XYZ }, description: 'The room as a box, world cm: its floor at min\'s z, its height the box\'s (else heightCm).' },
      roomActor: str('Or the floor actor the room stands on: the room is its extent, its floor the actor\'s top.'),
      heightCm: num('Room height when the box gives none (default 300).'),
    },
  },
  description: 'The rooms: each a box or a floor actor, with a name.',
} as const;
const LIMITS = {
  eyeMinCm: num('Lowest eye height over the floor (default 110).'), eyeMaxCm: num('Highest eye height (default 180).'),
  fovMinDeg: num('Narrowest horizontal view (default 45).'), fovMaxDeg: num('Widest horizontal view (default 95; wider distorts the room\'s edges).'),
  minViewCoverage: { type: 'number', minimum: 0, maximum: 1, description: 'Share of its room each view must show (default 0.15).' },
  minRoomCoverage: { type: 'number', minimum: 0, maximum: 1, description: 'Share of each room the views together must show (default 0.6).' },
  sampleCm: { type: 'number', minimum: 5, maximum: 1000, description: 'Spacing of the points sampled on each room\'s floor and walls (default 50).' },
};
const AUDIT_OUT = {
  verdict: str('pass or fail.'), failed: int('Checks failed.'),
  rules: { ...BOUNDARY, description: 'level, eye_height, clearance, lens, focus, exposure, inside and coverage, each {checked, failed}.' },
  cameras: { type: 'array', items: { ...BOUNDARY, description: '{camera, eyeHeightCm, fovDeg, ev100, room, coverage}.' }, description: 'Each camera judged.' },
  rooms: { type: 'array', items: { ...BOUNDARY, description: '{room, coverage}.' }, description: 'What the views together show of each room.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
};

export const ARCHVIZ_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_archviz_views', action: 'audit_archviz_views', family: F,
    topics: ['check archviz cameras', 'audit interior renders', 'are my real estate shots level', 'camera verticals converge', 'render series exposure mismatch', 'room coverage of cameras'],
    summary: 'Judge presentation cameras by the conventions of architectural photography, writing nothing: the cine cameras named, else those compile_archviz_views placed. Rules: level (pitch and roll within 0.5 degrees, so verticals stay vertical: two-point perspective), eye_height (the floor below between eyeMinCm and eyeMaxCm), clearance (nothing within clearanceCm around the lens), lens (horizontal view between fovMinDeg and fovMaxDeg), focus (manual focus within 25% of the surface it faces, or none), exposure (manual exposure, every camera within 0.1 EV100 of the first, so a series of renders matches), and with rooms: inside (each stands in a room) and coverage (each view shows minViewCoverage of its room\'s floor and wall samples in its frustum and in sight; the views together minRoomCoverage of each room). Refused: INVALID_ARGUMENT (no cameras, a camera or room not found).',
    whenToUse: ['Interior or real-estate render cameras should be checked for tilted verticals, odd lenses, mismatched exposure, or rooms left unshown.'],
    whenNotToUse: ['Placing the cameras: compile_archviz_views.', 'Framing a subject: manage_sequence frame_shot.'],
    inputProps: {
      cameras: { type: 'array', items: { type: 'string' }, description: 'Cine cameras to judge (default those tagged mcp.archviz).' },
      rooms: ROOMS, ...LIMITS,
      clearanceCm: num('Room kept around each lens (default 40, as compile_archviz_views places them).'),
    },
    outputProps: AUDIT_OUT,
    required: [], effect: 'read', latency: 'interactive', resources: 'low',
    exampleInput: { action: 'audit_archviz_views', rooms: [{ name: 'Living', room: { min: { x: 0, y: 0, z: 0 }, max: { x: 600, y: 500, z: 280 } } }] },
  }),
  buildRecord({
    id: 'build_environment.compile_archviz_views', action: 'compile_archviz_views', family: F,
    topics: ['archviz cameras', 'interior render cameras', 'real estate camera placement', 'best camera angles for a room', 'place cameras to show a room', 'architectural visualization shots', 'presentation views'],
    summary: 'Place presentation cameras that show each room, and prove them. Each room\'s floor and walls are sampled every sampleCm; camera spots stand on a gridCm grid at least clearanceCm inside the walls, at eyeHeightCm, kept only where nothing is within clearanceCm and open floor (not furniture) lies below between eyeMinCm and eyeMaxCm. Each spot sees the samples a trace reaches; each of 16 headings frames those in its frustum (hfovDeg, 16:9); a view must show minViewCoverage of the room. The views are laid in two stages (constraint layout): CP-SAT solves maximum coverage exactly over those candidates, up to viewsPerRoom views, no two within separationCm of each other facing within separationDeg (near-duplicate shots), each charged minGain of the room so none is shown for less than that only it frames (greedy coverage is its first hint, and the answer, named so, when the solver library is not present); then simulated annealing moves each view off the grid, up to half a cell and half a heading, keeping it clear and on its own minViewCoverage, for more of the room shown together (annealSteps, seed). Each room row reports the solver, whether it proved the set optimal, and the samples greedy, the solver and the annealing cover. Each becomes a cine camera <namePrefix>_<room>_<k>, level (two-point perspective), on a 36 x 20.25 mm sensor at the focal length of hfovDeg, focused on the surface it faces, at fstop and iso on one manual exposure (ev100), tagged mcp.archviz; one run again moves the same cameras and removes those of its rooms no longer picked. With sun, the directional light is turned to the solar position for latitude, dayOfYear and hour. One undo step; proved by audit_archviz_views on the cameras placed (proof, verdict). Refused: INVALID_ARGUMENT, SUN_NOT_FOUND, SPAWN_FAILED.',
    whenToUse: ['Rooms should get presentation or real-estate render cameras that between them show the space, level and on one exposure.'],
    whenNotToUse: ['Checking cameras already placed: audit_archviz_views.', 'A camera framing actors: manage_sequence frame_shot.', 'A camera path through the rooms: manage_sequence fly_through.'],
    inputProps: {
      rooms: ROOMS, ...LIMITS,
      hfovDeg: { type: 'number', minimum: 30, maximum: 120, description: 'Horizontal field of view, degrees (default 75, about 23.5 mm full frame).' },
      eyeHeightCm: num('Camera height over the floor (default 160).'),
      viewsPerRoom: { type: 'integer', minimum: 1, maximum: 12, description: 'Most views a room gets (default 3).' },
      gridCm: { type: 'number', minimum: 5, maximum: 1000, description: 'Spacing of the camera spots tried (default 50).' },
      clearanceCm: num('Room kept around each lens from walls and furniture (default 40).'),
      minGain: { type: 'number', minimum: 0, maximum: 1, description: 'Share of a room a further view must add (default 0.03).' },
      separationCm: { type: 'number', minimum: 0, maximum: 10000, description: 'Two views closer than this and facing within separationDeg are near-duplicates, never both shown (default 100).' },
      separationDeg: { type: 'number', minimum: 0, maximum: 180, description: 'See separationCm (default 45).' },
      solveSeconds: { type: 'number', minimum: 0.1, maximum: 120, description: 'Time CP-SAT has for each room (default 5).' },
      annealSteps: { type: 'integer', minimum: 0, maximum: 5000, description: 'Annealing steps for each room; 0 keeps the solver\'s grid poses (default 150).' },
      seed: { type: 'integer', description: 'The annealing\'s random seed (default 1).' },
      ev100: num('Exposure value at ISO 100 for the series (default 7, a daylit interior).'),
      fstop: { type: 'number', minimum: 1, maximum: 32, description: 'Aperture (default 8, deep focus).' },
      iso: { type: 'number', minimum: 50, maximum: 25600, description: 'ISO (default 100).' },
      namePrefix: str('Camera label prefix (default ArchViz).'),
      sun: {
        type: 'object', additionalProperties: false,
        properties: {
          latitude: { type: 'number', minimum: -89, maximum: 89, description: 'Latitude, north positive (default 45).' },
          dayOfYear: { type: 'integer', minimum: 1, maximum: 365, description: 'Day of the year (default 172).' },
          hour: { type: 'number', minimum: 0, maximum: 24, description: 'Local solar time (default 10); the sun must be up.' },
          northYawDeg: num('World yaw of north (default 0, north along +X).'),
          sunActor: str('The directional light (default the first).'),
        },
        description: 'Turn the sun to an hour of a day for the series.',
      },
    },
    outputProps: {
      verdict: str('The proof\'s verdict: pass or fail.'), proof: { ...BOUNDARY, description: 'audit_archviz_views on the cameras placed.' },
      views: { type: 'array', items: { ...BOUNDARY, description: '{camera, room, location, yaw, focalMm, focusCm, frames, adds}.' }, description: 'The views placed, in pick order per room.' },
      rooms: { type: 'array', items: { ...BOUNDARY, description: '{room, samples, spots, candidates, views, solver (cp-sat or greedy), solverWhy, optimal, greedyCovers, solverCovers, annealedCovers, annealAccepted}.' }, description: 'Each room solved.' },
      removed: { type: 'array', items: { type: 'string' }, description: 'Earlier views of these rooms no longer picked.' },
      focalMm: num('The lens.'), sunElevationDeg: num('With sun.'), sunAzimuthDeg: num('With sun, from north.'),
      undo: { ...BOUNDARY, description: 'What editor undo takes back: {undoable, transactionScope}.' },
    },
    required: ['rooms'], effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'compile_archviz_views', rooms: [{ name: 'Living', room: { min: { x: 0, y: 0, z: 0 }, max: { x: 600, y: 500, z: 280 } } }], viewsPerRoom: 3, sun: { latitude: 51.5, hour: 15 } },
  }),
];

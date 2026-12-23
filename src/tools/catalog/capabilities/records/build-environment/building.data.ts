/**
 * Building records (4 actions, procedural family): compile_building and compile_city_block build from a modular kit
 * and prove what they built with audit_building, which judges any kit building as it stands; compile_floor_plan builds
 * a shell from a floor plan of rooms, openings and stairs out of one piece mesh, proved on the nav mesh.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { P } from './properties.js';
import { bool, int, num, str } from '../shared/schema-props.js';

const F = 'procedural';
const XYZ = { type: 'object', additionalProperties: false, required: ['x', 'y', 'z'], properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } } } as const;
const CELL = { ...XYZ, properties: { x: { type: 'number', minimum: 1 }, y: { type: 'number', minimum: 1 }, z: { type: 'number', minimum: 1 } }, description: 'One cell, in cm: every piece fits inside one.' };
const PIVOT = { type: 'string', enum: ['corner', 'center', 'bottom_center'], description: 'Where each piece\'s own origin sits in its cell: corner (the cell\'s lowest corner), center, or bottom_center.' };
const OPEN = { type: 'array', items: { type: 'string', enum: ['+X', '-X', '+Y', '-Y', '+Z', '-Z'] }, description: 'Sides of the grid a piece may face out of with anything (default ["-Z"]: the ground); on the others only an empty face may.' };
const KIT = {
  modules: { type: 'array', minItems: 1, maxItems: 32, description: 'The kit: 1-32 pieces, each a static mesh made to fill one cell.', items: { type: 'object', additionalProperties: false, required: ['meshPath'], properties: {
    meshPath: { type: 'string', description: 'The piece\'s static mesh.' },
    weight: { type: 'number', minimum: 0.001, description: 'How often it is chosen against the others (default 1).' },
    floors: { type: 'array', minItems: 2, maxItems: 2, items: { type: 'integer', minimum: 0 }, description: '[lowest, highest] storey it may stand on, 0 the ground floor (default every storey). The roof layers are the storeys from floors up: a roof piece names them.' },
    place: { type: 'string', enum: ['any', 'edge', 'inside'], description: 'On the footprint\'s edge (walls, doors, windows), inside it (rooms, halls), or either (default any).' },
  } } },
  cellSize: CELL, pivot: PIVOT, openSides: OPEN,
  rotations: bool('Also try each piece turned about Z (default true).'),
  emptyWeight: { type: 'number', minimum: 0, description: 'How often a roof cell is left empty against a roof piece (default 1).' },
  roofLayers: { type: 'integer', minimum: 0, maximum: 4, description: 'Layers over the top storey that hold roof pieces or nothing (default 1).' },
  seed: int('Seed (default 1): the same kit, footprint and seed give the same building.'),
  coplanar: bool('Also check for faces drawn on one plane (Z-fighting) in the proof (default true).'),
};
const PROOF = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'audit_building on what was built: verdict, rules {on_grid, one_per_cell, socket, gap, coplanar} each {checked, failed}, violations.' };
const UNDO = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope}.' };

export const BUILDING_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_building', action: 'audit_building', family: F,
    topics: ['audit a building', 'check a modular building', 'socket mismatches', 'gaps between modules', 'modular kit seams', 'can the player get inside', 'z-fighting in a building'],
    summary: 'Judge a building made from a modular kit as it stands, writing nothing. Its static mesh instances are read back as a kit layout on cellSize and pivot (the ones it was made with): each instance must stand on a cell, turned by quarter turns, one per cell (on_grid, one_per_cell); every face of a piece must match the face it meets, read from both pieces\' geometry as assemble_modules reads them (socket), and must not meet an empty cell or the closed outside unless it is air (gap; openSides names the sides open to anything, default the ground); no two faces may be drawn on one plane (coplanar, audit_placement\'s Z-fighting check). With reach {from, to: [{x, y, z}]}, whether the level\'s pawn walks, falls and jumps from the entrance to each place (prove_reachable\'s surface graph). verdict pass, fail with every violation (at most 50 listed), or inconclusive when a reach place has no surface near it. Refused: ACTOR_NOT_FOUND, NOT_A_KIT (no static mesh, a piece bigger than the cell, or nothing on the grid), INVALID_ARGUMENT.',
    whenToUse: ['A kit building, dungeon or block was built or edited by hand and should be checked for seams, gaps, flicker and a way in.'],
    whenNotToUse: ['Loose props with no grid: audit_placement.'],
    inputProps: {
      actorName: str('The building actor (label or name).'), cellSize: CELL, pivot: PIVOT, openSides: OPEN,
      coplanar: bool('Check for faces drawn on one plane (default true).'),
      reach: { type: 'object', additionalProperties: false, required: ['from', 'to'], properties: { from: XYZ, to: { type: 'array', minItems: 1, items: XYZ } }, description: 'An entrance and the places that must be reached from it, world cm.' },
      pawnClass: str('The pawn whose movement judges reach (default the game mode\'s).'),
    },
    outputProps: {
      verdict: str('pass, fail or inconclusive.'), actorName: str('The building.'), instances: int('Instances read.'), pieces: int('Distinct meshes.'),
      grid: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Cells the building spans, {x, y, z}.' },
      rules: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Each rule {checked, failed}; coplanar also complete, false when its faces were compared for 20 s and not all of them (verdict inconclusive); reach as [{to, status: reachable, unreachable or no_surface}].' },
      violations: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: '{rule, where}.' }, description: 'At most 50.' },
      seconds: num('Time the call took.'),
    },
    required: ['actorName', 'cellSize', 'pivot'], effect: 'read', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'audit_building', actorName: 'House_1', cellSize: { x: 400, y: 400, z: 300 }, pivot: 'bottom_center' },
  }),
  buildRecord({
    id: 'build_environment.compile_building', action: 'compile_building', family: F,
    topics: ['build a house from a kit', 'modular building generator', 'procedural building', 'building with floors and a roof', 'compile a building'],
    summary: 'Build a building from a modular kit over a footprint and prove it. Every cell of the footprint\'s floors storeys holds a piece, each piece only on its floors and on the edge or inside as its place says (walls and doors on the edge, rooms inside, a door only on floor 0), the roofLayers above hold a roof piece or nothing, and nothing stands outside the footprint (footprint {x, y} in cells, or footprintCells listing the cells of an L, a U or a court inside it). The layout is solved as assemble_modules solves (wave function collapse with backtracking, every face where two pieces meet fitting), spawned as one actor at location turned by yaw (its grid\'s lowest corner there), in folder Buildings, one undo step, and proved by audit_building on what stands (proof, verdict). With solid, the pieces are united by Manifold booleans into one watertight static mesh SM_<name>_Shell (a piece that is not closed is first closed by the exact repair), proved a closed oriented manifold crossing itself nowhere whose pieces share no volume (overlapCm3: the pieces\' volumes summed less the union\'s, nil when they meet face to face), and the audited kit actor gives way to that shell in the same undo step, its render triangles its collision. dryRun solves and spawns nothing (with solid it reports the shell). Refused: NO_SOLUTION (no layout keeps every rule: give the kit edge and inside pieces for each storey), SOLID_FAILED (the pieces do not make one watertight shell, with why), SOLID_UNAVAILABLE, MESH_NOT_FOUND, INVALID_ARGUMENT.',
    whenToUse: ['A house, tower or hall should be built from a modular kit with storeys, walls on the outside and a roof.'],
    whenNotToUse: ['A free layout with no footprint or storeys: assemble_modules.', 'A whole block of buildings: compile_city_block.'],
    inputProps: { ...KIT,
      footprint: { type: 'object', additionalProperties: false, required: ['x', 'y'], properties: { x: { type: 'integer', minimum: 1 }, y: { type: 'integer', minimum: 1 } }, description: 'The footprint\'s cells along X and Y.' },
      footprintCells: { type: 'array', minItems: 1, items: { type: 'array', minItems: 2, maxItems: 2, items: { type: 'integer', minimum: 0 } }, description: 'The cells [x, y] of the footprint inside its rectangle (default all of it).' },
      floors: { type: 'integer', minimum: 1, description: 'Storeys (default 1).' },
      location: { ...P.location, description: 'The grid\'s lowest corner in world cm (default the origin).' },
      yaw: num('Turn about Z, degrees (default 0).'),
      name: str('Label of the building actor (default Building).'),
      solid: bool('Replace the kit actor with one watertight static mesh united from its pieces by Manifold booleans, checked a closed manifold whose pieces share no volume (default false).'),
      solidPath: str('Folder of the solid shell\'s static mesh asset (default /Game/Buildings/<name>).'),
      dryRun: bool('Solve and report, spawning nothing (default false).'),
    },
    outputProps: { actorName: str('The building.'),
      solid: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With solid: manifold, holds, pieces, repaired, genus, shells, triangles, volumeM3, pieceVolumeM3, overlapCm3, asset, why.' }, verdict: str('The proof\'s verdict: pass, fail or inconclusive (the building could not be read back).'), proof: PROOF,
      openFaces: int('Faces that do not fit in the solved layout: 0 when solved.'), backtracks: int('Choices undone.'), seconds: num('Time the call took.'), undo: UNDO },
    required: ['modules', 'cellSize', 'pivot', 'footprint'], effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'compile_building', modules: [{ meshPath: '/Game/Kit/SM_Wall', place: 'edge' }, { meshPath: '/Game/Kit/SM_Room', place: 'inside' }, { meshPath: '/Game/Kit/SM_Roof', floors: [2, 2] }], cellSize: { x: 400, y: 400, z: 300 }, pivot: 'bottom_center', footprint: { x: 4, y: 3 }, floors: 2 },
  }),
  buildRecord({
    id: 'build_environment.compile_city_block', action: 'compile_city_block', family: F,
    topics: ['city block generator', 'procedural town block', 'buildings on lots', 'subdivide a block into lots', 'fill a block with houses'],
    summary: 'Fill a city block with kit buildings and prove each. The block (a rectangle: center, size, yaw) less streetCm on every side is cut into lots across its longer side, at a random point between 35% and 65%, until every lot is at most maxLotAreaM2 (default 400) and no side is under minLotSideCm (default 3 cells); each lot gets a building as compile_building builds it, its footprint the lot less setbackCm on every side in whole cells, its storeys drawn between floors [lowest, highest] (default [1, 3]), centred on the lot and turned with the block. All of it is one undo step, in folder Buildings/<name>; each building is proved by audit_building. Buildings are solved until 25 s have gone. The reply lists each lot (center, areaM2, status built, too_small, no_solution or out_of_time, actorName, floors, verdict, proof) and verdict pass (every lot built and passed), inconclusive (all built ones passed, some lots not built) or fail.',
    whenToUse: ['A town or city block should be filled with varied buildings from one modular kit.'],
    whenNotToUse: ['One building: compile_building.'],
    inputProps: { ...KIT,
      block: { type: 'object', additionalProperties: false, required: ['center', 'size'], properties: { center: XYZ, size: { type: 'object', additionalProperties: false, required: ['x', 'y'], properties: { x: { type: 'number', minimum: 1 }, y: { type: 'number', minimum: 1 } } }, yaw: num('Turn about Z, degrees.') }, description: 'The block: center (world cm, z the ground), size in cm, yaw.' },
      maxLotAreaM2: { type: 'number', minimum: 1, description: 'Largest lot, square metres (default 400).' },
      minLotSideCm: { type: 'number', minimum: 1, description: 'Shortest lot side, cm (default 3 cells).' },
      streetCm: { type: 'number', minimum: 0, description: 'Kept free round the block, cm (default 0).' },
      setbackCm: { type: 'number', minimum: 0, description: 'Kept free round each building on its lot, cm (default 0).' },
      floors: { type: 'array', minItems: 2, maxItems: 2, items: { type: 'integer', minimum: 1 }, description: '[lowest, highest] storeys a building gets (default [1, 3]).' },
      name: str('Prefix of the buildings\' labels (default Block).'),
    },
    outputProps: { verdict: str('pass, inconclusive, fail or not_run.'), lots: int('Lots cut.'), built: int('Buildings built.'), passed: int('Buildings whose audit passed.'),
      buildings: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: '{lot, center, areaM2, status, actorName, floors, verdict, proof}.' }, description: 'Each lot.' },
      seconds: num('Time the call took.'), undo: UNDO },
    required: ['modules', 'cellSize', 'pivot', 'block'], effect: 'write', latency: 'long-running', resources: 'high', behavior: { longRunning: true },
    exampleInput: { action: 'compile_city_block', modules: [{ meshPath: '/Game/Kit/SM_Wall', place: 'edge' }, { meshPath: '/Game/Kit/SM_Room', place: 'inside' }], cellSize: { x: 400, y: 400, z: 300 }, pivot: 'bottom_center', block: { center: { x: 0, y: 0, z: 0 }, size: { x: 6000, y: 4000 } } },
  }),
  buildRecord({
    id: 'build_environment.compile_floor_plan', action: 'compile_floor_plan', family: F,
    topics: ['build a house with rooms and stairs', 'floor plan to building', 'lay out rooms from a room program of areas', 'generate a floor plan from room sizes and adjacencies', 'multi-storey house from rectangles', 'walls with doorways between rooms', 'stairs or ramps between floors', 'building shell from plane pieces', 'floors walls ceilings and roof'],
    summary: 'Build a building shell from a floor plan and prove it is walkable. Give program to have the rooms laid for you: a footprint {x, y} in cm and the rooms it needs (name, areaM2, storey, minAreaM2/maxAreaM2 default 80%/125%, minSideCm default 200, maxAspect default 3, outside for a window in an outer wall), the pairs that need a door between them (adjacent), the entrance {room, side} and stairs {from, to}; CP-SAT lays each storey as rectangles on a gridCm grid that tile the footprint exactly, every pair asked sharing a wall a door wide, each outside room on an outer wall a window wide, the entrance on the outside, each flight\'s two rooms overlapping by the run and its landings, the areas missed as little as can be, and every room joined to the entrance through walls a door wide (a logic-based Benders loop adds a cut for each set of rooms left unjoined until none is); the doors, windows and entrance it needs are written into the plan, which layout returns with each room\'s area against the one asked. Or give storeys: each storey (heightCm floor to floor) with its rooms as rectangles {name, min: {x, y}, max: {x, y}} in cm from location; rooms of a storey may share edges, not floor. The shell is boxes of one piece mesh (meshPath, default the engine cube; a plane is fitted with its flat side across each box\'s thin side, and draws one side only), thicknessCm thick: a floor slab per room out to the middle of its walls, less each stairwell; walls on every room edge, a wall two rooms share built once, joined at corners and cut round each opening (openings: {between: [room, room]} or {room, side: +X, -X, +Y or -Y} for an outer one, kind door or window, widthCm, heightCm, sillCm, alongCm; a door gets a lintel, a window a sill and a lintel); a ceiling where no room of the storey above stands over a room; a roof (roof: {eavesCm, thicknessCm}, or false) on each ceiling, past it by the eaves; and stairs (steps no higher than stepRiseCm, treadCm deep) or a ramp (slopeDeg) for each stairs entry {from, to: a room on the storey above, kind, widthCm}, placed where none is given (at {x, y} and direction) so the flight and a landing at each end lie inside both rooms, clear of their doors and other flights, along a wall, and leaving each of the two rooms joined: its doors and landings stay linked by a passage as wide as the nav agent of the level walks (a door or flight given no widthCm is made that wide). Each box is a static mesh actor labelled by labels {floor, wall, ceiling, roof, stairs} (patterns with {n}, {n:03}, {room}, {storey}, {name}; default {name}_Floor{n:03} and so on) in folder Buildings/<name>, all in one undo step; compiling again under the same name replaces the shell. The reply lists the pieces, each flight as placed (stairs) and each opening as cut (openings: kind, between or room and side, at the middle of its foot in the wall\'s middle, wallAlong, widthCm, heightCm, sillCm for a window, widthForAgent when a door given no width was made as wide as the agent passes), so a room can be furnished round its doors. Proof: no two boxes share volume (no_overlap), every room on every storey is walked to on a nav mesh built for the level\'s own agent in a probe world from outside the ground storey\'s outer doors (reach; narrowOpenings lists doors narrower than the agent passes), and the level\'s own navigation covers the shell and stacks its layers (level_navigation; navigation false only checks it, a dry run reports it). With solid, the shell is one static mesh SM_<name>_Shell (actor <name>_Shell) built by Manifold booleans a second way, whole walls united with the rest less a box per opening, and proved (solid): a closed oriented manifold crossing itself nowhere, and nothing in it the union of the cut boxes lacks or the other way round (extraCm3, missingCm3), so no box stands in an opening and no opening is cut where a box was left. Refused: NO_LAYOUT (the program cannot be laid: infeasible, or out of time), OPENING_DOES_NOT_FIT (the wall it needs and has), SOLID_FAILED (a storey Manifold cannot make solid, with why), SOLID_UNAVAILABLE, STAIRS_DO_NOT_FIT (the run and landings it needs, or a flight longer than the footprint), MESH_NOT_FOUND, INVALID_ARGUMENT, NO_WORLD, CONFLICT.',
    whenToUse: ['A house, office or multi-storey building should be built from a plan of rooms, with doorways, windows and stairs or ramps between storeys, from plain pieces.', 'A blockout whose rooms must be walkable by the level\'s nav agent.'],
    whenNotToUse: ['A building from a modular kit of cell-sized pieces: compile_building.', 'Furnishing a room: compile_interior.'],
    inputProps: {
      program: { type: 'object', additionalProperties: false, required: ['footprint', 'rooms'], description: 'Rooms to lay instead of storeys: CP-SAT lays them into the plan.', properties: {
        footprint: { type: 'object', additionalProperties: false, required: ['x', 'y'], properties: { x: { type: 'number', minimum: 30 }, y: { type: 'number', minimum: 30 } }, description: 'The building\'s outer size in cm from location (whole grid cells are used).' },
        rooms: { type: 'array', minItems: 1, maxItems: 64, items: { type: 'object', additionalProperties: false, required: ['name', 'areaM2'], properties: {
          name: { type: 'string', description: 'Its own name across the building.' },
          areaM2: { type: 'number', minimum: 0.01, description: 'The area it needs, at most the footprint\'s; the rooms of each storey should sum to the footprint.' },
          storey: { type: 'integer', minimum: 0, maximum: 7, description: 'Default 0, the ground storey.' },
          minAreaM2: { type: 'number', minimum: 0, description: 'Least it may be (default 80% of areaM2).' },
          maxAreaM2: { type: 'number', minimum: 0, description: 'Most it may be (default 125% of areaM2).' },
          minSideCm: { type: 'number', minimum: 50, description: 'Its shortest side at least (default 200), at most the footprint\'s longer side.' },
          maxAspect: { type: 'number', minimum: 1, maximum: 10, description: 'Longest side over shortest at most (default 3).' },
          outside: { type: 'boolean', description: 'On an outer wall, with a window in it (default false).' },
        } } },
        adjacent: { type: 'array', maxItems: 128, items: { type: 'array', minItems: 2, maxItems: 2, items: { type: 'string' } }, description: 'Pairs of rooms of one storey that need a door between them; more doors are added so every room is reached.' },
        entrance: { type: 'object', additionalProperties: false, required: ['room'], properties: { room: { type: 'string', description: 'A room on storey 0.' }, side: { type: 'string', enum: ['+X', '-X', '+Y', '-Y'], description: 'Its outer wall (default any).' } }, description: 'The front door (default the first ground room, any side).' },
        stairs: { type: 'array', maxItems: 16, items: { type: 'object', additionalProperties: false, required: ['from', 'to'], properties: {
          from: str('The room it starts in.'), to: str('The room on the storey above it arrives in.'),
          kind: { type: 'string', enum: ['stairs', 'ramp'], description: 'Default stairs.' },
          widthCm: { type: 'number', minimum: 50, description: 'Default as wide as the nav agent of the level walks; at most the footprint\'s longer side.' },
          slopeDeg: { type: 'number', minimum: 5, maximum: 45, description: 'A ramp\'s slope (default 30).' },
        } }, description: 'Every storey above the ground needs one up to it.' },
        storeys: { type: 'array', maxItems: 8, items: { type: 'object', additionalProperties: false, properties: { heightCm: { type: 'number', minimum: 150, maximum: 10000 } } }, description: 'Each storey\'s height floor to floor (default 300).' },
        gridCm: { type: 'number', minimum: 10, maximum: 100, description: 'The grid rooms are laid on (default 50).' },
        budgetSeconds: { type: 'number', minimum: 0.5, maximum: 120, description: 'Solver time (default 10).' },
        seed: { type: 'integer', minimum: -2147483648, maximum: 2147483647, description: 'Solver seed (default 1).' },
      } },
      storeys: { type: 'array', minItems: 1, maxItems: 8, description: 'Bottom storey first.', items: { type: 'object', additionalProperties: false, required: ['rooms'], properties: {
        heightCm: { type: 'number', minimum: 150, description: 'Floor to floor (default 300).' },
        rooms: { type: 'array', minItems: 1, maxItems: 32, items: { type: 'object', additionalProperties: false, required: ['name', 'min', 'max'], properties: {
          name: { type: 'string', description: 'Its own name across the building.' },
          min: { type: 'object', additionalProperties: false, required: ['x', 'y'], properties: { x: { type: 'number' }, y: { type: 'number' } }, description: 'Lowest corner, cm from location.' },
          max: { type: 'object', additionalProperties: false, required: ['x', 'y'], properties: { x: { type: 'number' }, y: { type: 'number' } }, description: 'Highest corner, cm from location.' },
        } } },
      } } },
      openings: { type: 'array', maxItems: 128, items: { type: 'object', additionalProperties: false, properties: {
        between: { type: 'array', minItems: 2, maxItems: 2, items: { type: 'string' }, description: 'Two rooms of one storey sharing a wall.' },
        room: str('The room of an outer opening.'), side: { type: 'string', enum: ['+X', '-X', '+Y', '-Y'], description: 'Its side the outer opening is in.' },
        kind: { type: 'string', enum: ['door', 'window'], description: 'Default door.' },
        widthCm: { type: 'number', minimum: 10, description: 'A door is by default as wide as the nav agent of the level passes (at least 100; 120 for the default agent), a window 120.' },
        heightCm: { type: 'number', minimum: 10, description: 'Default 210 (door) or 120 (window).' },
        sillCm: { type: 'number', minimum: 0, description: 'A window\'s bottom over the floor (default 90).' },
        alongCm: { type: 'number', minimum: 0, description: 'Its centre from the start of the wall it is in (default the middle).' },
      } } },
      stairs: { type: 'array', maxItems: 16, items: { type: 'object', additionalProperties: false, required: ['from', 'to'], properties: {
        from: str('The room it starts in.'), to: str('The room on the storey above it arrives in.'),
        kind: { type: 'string', enum: ['stairs', 'ramp'], description: 'Default stairs.' },
        widthCm: { type: 'number', minimum: 50, description: 'Default 120.' },
        slopeDeg: { type: 'number', minimum: 5, maximum: 45, description: 'A ramp\'s slope (default 30).' },
        at: { type: 'object', additionalProperties: false, required: ['x', 'y'], properties: { x: { type: 'number' }, y: { type: 'number' } }, description: 'The foot of the flight, centred across it, cm from location (with direction; default placed for you).' },
        direction: { type: 'string', enum: ['+X', '-X', '+Y', '-Y'], description: 'The way up.' },
      } } },
      meshPath: str('The piece mesh (default /Engine/BasicShapes/Cube.Cube).'),
      thicknessCm: { type: 'number', minimum: 1, maximum: 200, description: 'Walls and slabs (default 20).' },
      roof: { description: 'false for none, or {eavesCm (default 30), thicknessCm (default thicknessCm)}.', type: ['boolean', 'object'], additionalProperties: false, properties: { eavesCm: { type: 'number', minimum: 0 }, thicknessCm: { type: 'number', minimum: 1 } } },
      solid: { type: 'boolean', description: 'Lay the shell as one watertight static mesh made by Manifold booleans (its boxes with whole walls, less a box per door and window), checked a closed manifold equal to the union of the cut boxes, its render triangles its collision (default false: an actor per box). Needs a closed piece mesh.' },
      solidPath: { type: 'string', description: 'Folder of the solid shell\'s static mesh asset (default /Game/Buildings/<name>).' },
      stepRiseCm: { type: 'number', minimum: 5, description: 'Highest step (default 18); lowered a step at a time, up to 4 times, while the nav mesh does not climb the flights to every room.' },
      treadCm: { type: 'number', minimum: 15, description: 'Step depth (default 30).' },
      labels: { type: 'object', additionalProperties: false, properties: { floor: { type: 'string' }, wall: { type: 'string' }, ceiling: { type: 'string' }, roof: { type: 'string' }, stairs: { type: 'string' } }, description: 'Label pattern per kind: {n} or {n:03} counts it from 1; {room}, {storey}, {name}.' },
      location: { ...P.location, description: 'Plan origin in world cm; its z is the ground storey\'s floor (default the origin).' },
      name: str('The shell\'s name: its folder and what a later compile replaces (default FloorPlan).'),
      dryRun: bool('Lay and prove it, spawning nothing (default false).'),
      navigation: bool('Make the level navigation hold the shell (default true): a NavMeshBoundsVolume round it unless one covers it, the level nav mesh made if it has none, and each Recast nav mesh set to stack as many layers per tile as the shell does (a three-storey shell with a roof stacks 4 or 5; the engine default is 3, past which it drops tiles and whole rooms lose their nav mesh). With false the level is only checked.'),
    },
    outputProps: { verdict: str('pass, fail or inconclusive (the nav mesh could not be built).'),
      navigation: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The level navigation: layersPerTile the shell stacks, holds, boundsVolume, boundsAdded, navMeshes [{name, averageLayersPerTile, raisedFrom, tilePoolSize}], why.' },
      proof: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'rules {no_overlap, reach, level_navigation} each {checked, failed}, rooms [{room, storey, reached}], overlaps, narrowOpenings, fromOuterDoors, agentRadius.' },
      pieces: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: '{label, kind, storey, room, center, size, pitchDeg}.' }, description: 'Every box, by label.' },
      solid: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With solid: manifold, holds, openingsCut, genus, shells, triangles, volumeM3, boxVolumeM3, extraCm3, missingCm3, asset, actor, why.' },
      stairs: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: '{from, to, kind, at, direction, lengthCm; for steps: steps, riserCm, and riserLoweredFromCm when risers were lowered below stepRiseCm because the nav mesh did not climb them}.' }, description: 'Where each flight went.' },
      counts: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Boxes per kind.' },
      layout: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With program: solver cp-sat, optimal, seconds, cuts (Benders cuts added to join every room), missM2 (areas missed in all), gridCm, footprint, entrance {room, side}, rooms [{name, storey, areaM2, askedM2, sizeCm, outerSide}], doors [[room, room]], and plan {storeys, openings, stairs} as laid (send it back as storeys to edit by hand).' },
      affectedActors: { type: 'array', items: { type: 'string' }, description: 'Actors spawned.' }, seconds: num('Time the call took.'), undo: UNDO,
      timing: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The program is laid and the shell planned and proved off the editor\'s game thread, which keeps drawing and answering (each probe world is built in a hop back): {solveSeconds, seconds (to the reply), redone (times the level or its navigation agent changed while it was planned, so it was read and planned again; a third time is refused with CONFLICT), gameThread {readMs, hops, maxHopMs, buildMs (laying the shell)}}.' } },
    requiredOneOf: ['storeys', 'program'], effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'compile_floor_plan', storeys: [{ heightCm: 300, rooms: [{ name: 'Hall', min: { x: 0, y: 0 }, max: { x: 600, y: 400 } }, { name: 'Living', min: { x: 0, y: 400 }, max: { x: 1000, y: 900 } }] }, { rooms: [{ name: 'Landing', min: { x: 0, y: 400 }, max: { x: 1000, y: 900 } }] }], openings: [{ between: ['Hall', 'Living'] }, { room: 'Hall', side: '-Y' }], stairs: [{ from: 'Living', to: 'Landing' }] },
  }),
];

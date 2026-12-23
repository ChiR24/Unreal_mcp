/**
 * Interior records (2 actions, procedural family): compile_interior furnishes a room from relations, laid out by CP-SAT
 * with Unreal's nav mesh in the loop, and proves it with audit_interior, which judges any furnished room as it stands.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { bool, int, num, str } from '../shared/schema-props.js';

const F = 'procedural';
const XYZ = { type: 'object', additionalProperties: false, required: ['x', 'y', 'z'], properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } } } as const;
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const ROOM = {
  room: { type: 'object', additionalProperties: false, required: ['min', 'max'], properties: { min: XYZ, max: XYZ }, description: 'The room as a box, world cm: its floor at min\'s z, its height the box\'s (else heightCm).' },
  roomActor: str('Or the actor the room stands on (a floor): the room is its extent inside the walls standing round it (solids on it along a side that are declared walls, as control_actor set_transform access wall and the dungeon builder declare them, or, declaring nothing, are at least 150 cm tall, at most 60 cm thin and three times as long; a piece declared front or side, as each this lays is, never; named in roomInsideWalls), its floor the actor\'s top; with no doors given, its doors are the gaps left in those walls 60 cm wide or more where nothing stands on the floor (roomDoorsFromWalls), and a side with no wall is open.'),
  heightCm: num('Room height when the box gives none (default 300).'),
  doors: { type: 'array', maxItems: 16, description: 'The doors: each is put on the wall nearest at and opens inward. Left out with roomActor, they are read from the gaps in its walls; [] says the room has none.', items: { type: 'object', additionalProperties: false, required: ['at'], properties: {
    at: { type: 'array', minItems: 2, maxItems: 3, items: { type: 'number' }, description: '[x, y] (or [x, y, z]) on or near the wall it opens in.' },
    widthCm: { type: 'number', minimum: 30, maximum: 1000, description: 'Door width (default 90).' },
  } } },
  walkwayCm: { type: 'number', minimum: 20, maximum: 300, description: 'The narrowest way a person walks (default 60); widened to what the level\'s nav agent walks through.' },
  doorClearanceCm: { type: 'number', minimum: 0, maximum: 500, description: 'Floor kept clear inward of each door (default 90).' },
  obstacles: { type: 'array', items: { type: 'string' }, description: 'Actors that are part of the room (a pillar, a fireplace): kept clear of and walked round, not judged.' },
};
const BRIEF = {
  brief: { type: 'object', additionalProperties: false, description: 'The user\'s own rules, as they asked them, apart from the rules this call checks (which may loosen them): pinned for the room (its roomActor, else its box, in this level) for the editor session, joined with any brief given before (at most 64 rules in all: each item\'s place, access and on, and each relation; more is INVALID_ARGUMENT). Before a pass, each is entailed by the rules checked (on the rule lattice: near within M entails within N for M <= N, facing within D entails within E for D <= E, a corner entails a wall; else proved on CP-SAT with the rule\'s negation added to the laid room\'s model) or named in brief.loosened, and each is judged on what stands (a broken one fails the verdict).', properties: {
    items: { type: 'array', items: { type: 'object', additionalProperties: false, required: ['name'], properties: {
      name: str('The piece.'), place: { type: 'string', enum: ['any', 'wall', 'corner', 'center'] }, access: { type: ['string', 'boolean'], enum: ['front', 'side', true, false] }, on: str('The piece it stands on.'),
    } } },
    relations: { type: 'array', items: { type: 'string' }, description: '"A near B within 80" (cm, more than 0, at most 100000), "A facing B" (within 45 degrees unless given), "A on B".' },
  } },
  briefReset: bool('Unpin the room\'s brief before this one (default false): the user changed their mind.'),
};
const BRIEF_OUT = {
  brief: { type: 'object', additionalProperties: false, required: ['rules', 'entailed', 'loosened'], properties: {
    rules: int('The brief\'s rules.'), entailed: int('Entailed by the rules checked.'),
    loosened: { type: 'array', items: { ...BOUNDARY, description: '{rule, asChecked (the rule checked in its place, or dropped), decided (lattice, model or undecided), holds (on what stands)}.' }, description: 'Each brief rule the rules checked do not entail.' },
  }, description: 'With a brief: how the rules checked stand to it.' },
};
const AUDIT_OUT = {
  verdict: str('pass, fail or inconclusive (no piece).'), pieces: int('Pieces judged.'), failed: int('Rules broken.'),
  walkableShare: num('Of the free floor, the share a person reaches from a door.'),
  rules: { ...BOUNDARY, description: 'inside, overlap, supported, doors, reach (on the nav mesh) and relations, each {checked, failed}.' },
  navmesh: { ...BOUNDARY, description: 'The nav mesh check: {agentRadius, cellCm, walkwayCm (as walked), narrowDoors (doors narrower than the agent walks through, by index: walked as if that wide, since the doorway is the level\'s), buildMs, why when it could not be built}.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
  ...BRIEF_OUT,
};

export const INTERIOR_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_interior', action: 'audit_interior', family: F,
    topics: ['audit a room', 'check furniture layout', 'blocked doorway', 'furniture overlap', 'can the player reach', 'walkable room', 'floating furniture'],
    summary: 'Judge a furnished room as it stands, writing nothing: the actors named, else those compile_interior laid in the room. Rules: inside (each piece within the room and under its ceiling), overlap (no two share space, resting on is not sharing), supported (each stands on the floor or on a piece under it), doors (nothing in a door\'s clearance), reach (on a Recast nav mesh built for the level\'s own nav agent and cells, its radius at least half the walkway, in a world of its own so the level is not touched, floor reached from outside each door (the doorway walked as at least as wide as the agent passes, see narrowDoors) within a standoff of the middle of a face of each piece on the floor: of its front, +X, for those named in frontAccess, else of a side beside it (left or right of its front); a pass means that agent walks to every piece), and relations (each as expect judges it: A on B, A facing B, A near B within N). Verdict pass, fail, or inconclusive when there is no piece; walkableShare is how much of the free floor that nav mesh reaches from a door.',
    whenToUse: ['A room was furnished by hand or by a tool and should be checked for blocked doors, cut-off corners, overlaps and floating pieces.'],
    whenNotToUse: ['Furnishing a room: compile_interior.', 'Relations alone between any actors: control_actor describe_relations or expect.'],
    inputProps: {
      ...ROOM,
      actors: { type: 'array', items: { type: 'string' }, description: 'The pieces (labels or names); default every piece compile_interior laid in the room.' },
      frontAccess: { type: 'array', items: { type: 'string' }, description: 'Pieces reached at their front (+X) rather than any side. Left out: each piece as declared on it (compile_interior declares the pieces it lays, set_transform access the others), one declaring nothing at a side.' },
      relations: { type: 'array', items: { type: 'string' }, description: 'Relations to judge: "Lamp on Desk", "Chair facing Desk", "Sofa near TV within 300".' },
      ...BRIEF,
    },
    outputProps: AUDIT_OUT,
    required: [], effect: 'read', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'audit_interior', room: { min: { x: 0, y: 0, z: 0 }, max: { x: 500, y: 400, z: 300 } }, doors: [{ at: [0, 200] }] },
  }),
  buildRecord({
    id: 'build_environment.compile_interior', action: 'compile_interior', family: F,
    topics: ['furnish a room', 'interior layout', 'place furniture', 'arrange objects in a room', 'bedroom layout', 'office layout', 'arrange furniture by rules', 'room blockout', 'seamless interior'],
    summary: 'Furnish a room from what each piece is and how it relates, and prove it. The floor pieces are placed by Google OR-Tools CP-SAT in whole centimetres at quarter turns: no two share floor, no door\'s clearance is covered, each kept to its place (wall: back flush to a wall; corner; center: a walkway clear of every wall; any), a walkway clear in front (+X) of every piece, squarely (over the middle of its front, where it is used from; or beside it, for access side), and each relation held (A facing B: the line ahead of A meets B, and B\'s centre lies within 45 degrees of A\'s front; A near B within N), while the near gaps and how far facing pieces sit off square are minimised. The walk is exact on a grid of cells a sixth of a walkway across, by logic-based Benders: each layout is walked from the doors and every piece not reached adds a cut-set (a block on the edge of the floor walked must open, or the piece must come to that floor) until the walk passes (walkCuts). Then Unreal itself checks the walk with the level\'s own navigation: the pieces are stood in a world of its own with the room\'s walls cut at the doors, a Recast nav mesh is built for the level\'s nav agent and cells (its radius at least half of walkwayCm; the walkway widened to the gap that nav mesh walks through wherever it falls on its cells, navmesh.walkwayCm), and the floor a person reaches from outside each door is flooded and must come within a standoff of the middle of each piece\'s front (or a side); a piece no path reaches is cut, with the pieces round its front, and CP-SAT solves again, for at most navRounds rounds, keeping the layout that reaches the most (navmesh). A piece with on stands on another and is then annealed onto its top with its relations. Everything is spawned (a static mesh scaled to size) or moved (an actor already in the level) in one undo step, tagged and foldered, and proved by audit_interior on what stands (proof, verdict). When no layout exists the answer names the rules that conflict, from CP-SAT\'s infeasible core shrunk to the rules it needs (outcome impossible, conflict, minimal), and the nearest rooms that do hold (corrections): the cheapest minimal sets of rules loosened or dropped (minimal correction sets in cost order, each the cheapest hitting set of the room\'s unsatisfiable cores by implicit hitting sets on CP-SAT, then blocked and the next asked for), each laid and walked on the level\'s nav mesh and kept only when every piece is reached, with the call that lays it, so a finished room is chosen rather than one edited by hand. A loosening: near a walkway further, facing within 90 degrees, a corner a wall, a front reached at a side; a place or relation may be dropped at a higher cost. Running it again with the same names lays the same pieces again rather than doubling them. Needs OR-Tools (scripts/fetch-ortools.mjs). Refused: INVALID_ARGUMENT, ACTOR_NOT_FOUND, SOLVER_FAILED, NO_WORLD, CONFLICT, PATH_NOT_PERMITTED (the level the pieces are laid in is outside the caller\'s paths).',
    whenToUse: ['A room, office, shop or level interior should be furnished or blocked out with pieces that never block a door or cut off a corner.'],
    whenNotToUse: ['Moving a few actors until relations hold, with no room: control_actor arrange_by_relations.', 'Checking a furnished room: audit_interior.'],
    inputProps: {
      ...ROOM,
      items: { type: 'array', minItems: 1, maxItems: 24, description: 'The pieces, 1-24; their front is their +X.', items: { type: 'object', additionalProperties: false, required: ['name'], properties: {
        name: str('Its label, unique among the items.'),
        mesh: str('A static mesh to spawn (with size), such as /Engine/BasicShapes/Cube.'),
        size: { ...XYZ, description: 'Its size in cm, depth (X) by width (Y) by height (default the mesh\'s own).' },
        actor: str('Or an actor already in the level, moved.'),
        place: { type: 'string', enum: ['any', 'wall', 'corner', 'center'], description: 'Where it stands (default any).' },
        on: str('The item it stands on (a lamp on a desk); it is then no floor piece.'),
        access: { type: ['string', 'boolean'], enum: ['front', 'side', true, false], description: 'Where a person walks up to it: front (default; true), or side (false), at a side beside it (left or right of its front, whichever is laid open), for a chair pulled up to a table. Every floor piece is reached one way or the other; none is left unchecked.' },
      } } },
      relations: { type: 'array', maxItems: 32, items: { type: 'string' }, description: 'Between items: "Chair facing Desk" (B\'s centre within 45 degrees of A\'s front; "Chair facing Desk within 60" for another angle, 1-90), "Bed near Window within 100" (cm, more than 0, at most 100000).' },
      corrections: { type: 'integer', minimum: 0, maximum: 5, description: 'On impossible, how many corrections to find (default 3; 0 none).' },
      correctionSeconds: { type: 'number', minimum: 1, maximum: 120, description: 'Time for the corrections, each room tried given budgetSeconds of it (default three budgets, at most 60).' },
      ...BRIEF,
      layoutHint: { type: 'array', maxItems: 24, description: 'A layout for the solve to try first, a pose per floor item (every one, else none): a correction\'s call carries the layout its search laid and the nav mesh walked, so it lays again in its own time. Still checked as any layout is.', items: { type: 'object', additionalProperties: false, required: ['name', 'turn', 'corner'], properties: {
        name: str('The floor item.'),
        turn: { type: 'integer', minimum: 0, maximum: 3, description: 'Quarter turns of its front from +X.' },
        corner: { type: 'array', minItems: 2, maxItems: 2, items: { type: 'number' }, description: 'Its box\'s low corner, [x, y] cm from the room\'s min, inside the room.' },
      } } },
      navRounds: { type: 'integer', minimum: 0, maximum: 12, description: 'Rounds of nav mesh checks and re-solves (default 6; 0 skips the nav mesh).' },
      navCells: { type: 'string', enum: ['keep', 'fit'], description: 'keep (default): a room that holds only on finer nav cells than the level\'s is answered impossible with navCells (the cell and the call that sets it). fit: the level\'s nav mesh is set to that cell (an undo step of its own, as configure_nav_mesh_settings cellSize) and the room laid on it (navmesh.fittedFromCellCm); a nav mesh it cannot set (none, or one in a level outside the caller\'s paths) leaves the answer as keep gives it, saying why. When nothing is laid after all (out of time, or no room on those cells either), the level keeps them: the message says so and undo takes them back. Not with dryRun.' },
      seed: { type: 'integer', minimum: -2147483648, maximum: 2147483647, description: 'Seed (default 1): the same room, items and seed give the same layout.' },
      budgetSeconds: { type: 'number', minimum: 0.5, maximum: 30, description: 'CP-SAT budget for all the solving together (default 20).' },
      folder: str('Outliner folder (default Interior).'),
      dryRun: bool('Solve and list the poses, laying nothing (default false).'),
    },
    outputProps: {
      outcome: str('layout, impossible or timeout.'), verdict: str('The proof\'s verdict: pass, fail, inconclusive, or not_run on a dry run or without a layout.'),
      placed: { type: 'array', items: { ...BOUNDARY, description: '{name, location, yaw, on}.' }, description: 'Each piece.' },
      conflict: { type: 'array', items: { type: 'string' }, description: 'On impossible: the rules that cannot all hold.' },
      minimal: bool('Whether the conflict was shrunk to the rules it needs.'), why: str('Why there is no layout.'),
      ...BRIEF_OUT,
      corrections: { type: 'array', items: { type: 'object', additionalProperties: false, required: ['changes', 'cost', 'cheapest', 'minimal', 'reached', 'navRounds', 'layout', 'call'], properties: {
        changes: { type: 'array', items: { type: 'string' }, description: 'Each rule loosened or dropped.' },
        cost: { type: 'integer', description: 'Its cost: a distance, angle or corner loosened 2, a front reached at a side 3, a place dropped 4, a relation dropped 5.' },
        cheapest: bool('Proved the cheapest of the corrections not listed before it.'),
        minimal: bool('Proved minimal: keeping any one of its rules stricter leaves no layout (one not proved cheapest is shrunk to one).'),
        reached: { type: 'integer', description: 'Floor pieces the nav mesh walked to: all of them (0 with navRounds 0: walked on the solver\'s grid only).' },
        navRounds: { type: 'integer', description: 'Nav mesh rounds it took.' },
        layout: { type: 'array', items: { ...BOUNDARY, description: '{name, center: [x, y], yaw}.' }, description: 'The floor pieces as it lays them.' },
        call: { ...BOUNDARY, description: 'This compile_interior call with place, access and relations as the correction asks them, and the layout it laid as layoutHint: run it to lay the room.' },
      } }, description: 'On impossible: the nearest rooms that hold, cheapest first; [] when no loosening lays the room.' },
      correctionsTried: { type: 'array', items: { type: 'string' }, description: 'On impossible: the other sets of changes tried, cheapest first, and what each came to (no layout, undecided in its time, or laid but not walked on the nav mesh).' },
      navCells: { ...BOUNDARY, description: 'On impossible only for the walkway the level\'s nav cells make (Recast needs far more than the agent\'s width on coarse cells: a 35 cm radius walks 114 cm on 19 cm cells): {levelCellCm, levelWalkwayCm, cellCm, walkwayCm (the coarsest finer cell on which the rules hold, and its walkway), fixCall (manage_ai configure_nav_mesh_settings with that cellSize; run it, then compile_interior again)}.' },
      proof: { ...BOUNDARY, description: 'audit_interior on what stands.' },
      solveMs: num('Time of the layout kept.'), optimal: bool('Whether CP-SAT proved the soft goals optimal.'), softCostCm: num('The near gaps and facing offsets left, cm.'), walkCuts: int('Layouts the grid walk cut off before the one kept.'),
      navmesh: { ...BOUNDARY, description: '{rounds, agentRadius, cellCm, fittedFromCellCm (the level\'s cell before navCells fit set it to cellCm), walkwayCm (as walked: no narrower than that nav mesh passes), narrowDoors (doors narrower than the agent walks through, by index: walked as if that wide, since the doorway is the level\'s), reachedByRound, unreached (name: reason), buildMs, why when the nav mesh could not be built}.' },
      settleSteps: int('Annealing steps for the pieces on others.'),
      timing: { ...BOUNDARY, description: 'The call solves off the editor\'s game thread, which keeps drawing: {deadlineSeconds (fixed when the call is read: every stage, nav mesh builds included, ends by it), solveSeconds, seconds (to the reply), redone (times the room, or a piece or obstacle asked, changed while it was solved, so it was read and solved again; a third time is refused with CONFLICT), gameThread {readMs, hops (nav mesh work done back on the game thread), maxHopMs, hopsMs, waitMs and maxWaitMs (the solve waiting for the editor\'s frame to take its hops: given back to the solve\'s budget, so the budget is solving time), commitMs (laying and the proof)}}.' },
      roomInsideWalls: { type: 'array', items: { type: 'string' }, description: 'roomActor\'s walls the room was taken inside (one in a level outside the caller\'s paths is not named).' },
      roomDoorsFromWalls: { type: 'array', items: { ...BOUNDARY, description: '{at: [x, y], widthCm}.' }, description: 'With roomActor and no doors given: the doors read from the gaps in its walls.' },
      undo: { ...BOUNDARY, description: 'What editor undo takes back: {undoable, transactionScope}.' },
    },
    required: ['items'], effect: 'write', latency: 'interactive', resources: 'high',
    exampleInput: { action: 'compile_interior', room: { min: { x: 0, y: 0, z: 0 }, max: { x: 400, y: 300, z: 280 } }, doors: [{ at: [0, 150] }],
      items: [{ name: 'Bed', mesh: '/Engine/BasicShapes/Cube', size: { x: 200, y: 160, z: 50 }, place: 'wall' }, { name: 'Desk', mesh: '/Engine/BasicShapes/Cube', size: { x: 60, y: 120, z: 75 }, place: 'wall' },
        { name: 'Chair', mesh: '/Engine/BasicShapes/Cube', size: { x: 50, y: 50, z: 45 }, access: 'side' }, { name: 'Lamp', mesh: '/Engine/BasicShapes/Cylinder', size: { x: 20, y: 20, z: 40 }, on: 'Desk' }],
      relations: ['Chair facing Desk', 'Chair near Desk within 30'] },
  }),
];

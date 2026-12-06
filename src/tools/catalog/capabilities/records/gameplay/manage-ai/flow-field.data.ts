/**
 * Flow field records (2 actions), answered by the EngineWireGameplayAI domain pack
 * (plugins/EngineWire/Source/EngineWireGameplayAI/Private/FlowField/): verify_flow_field, generate_flow_field.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });

const GOALS: JsonObject = { type: 'array', items: { 'x-unreal-reflection-boundary': true }, description: 'Where units arrive: actor labels or names, or [x, y, z] points, each on the navmesh.' };
const GRID = {
  cellCm: { type: 'number', minimum: 10, maximum: 1000, description: 'Cell size in cm (default the navmesh agent radius, 25 to 200: then every wall the navmesh leaves a gap for closes a cell).' },
  area: { type: 'string', description: 'An actor whose bounds are the area to lay the field over (default every Nav Mesh Bounds Volume).' },
  filterClass: { type: 'string', description: 'A NavigationQueryFilter class path whose area costs and exclusions the field uses (default the navmesh\'s default filter).' },
  maxCells: { type: 'integer', minimum: 100, maximum: 4000000, description: 'Most cells before TOO_MANY_CELLS (default 250,000).' },
};
const VERDICT_OUT = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: every navmesh cell follows the field to a goal.' },
  problems: ROWS('Each finding: check (unreachable, stuck, unwalkable, stale), cells (how many), text, at (up to 64 {x, y, z}).'),
  goals: { type: 'array', items: { type: 'string' }, description: 'The goals judged.' },
  cells: NUM('Cells in the grid.'), open: NUM('Cells on the navmesh.'), reached: NUM('Open cells whose walk ends at a goal.'),
  unreachableCells: NUM('Open cells with no way to any goal.'), stuckCells: NUM('Open cells whose walk stops, loops or enters a blocked cell.'),
  unwalkableSteps: NUM('Steps the navmesh does not join (a navmesh raycast along them hits).'), staleCells: NUM('Cells where a stored field differs from a fresh solve.'),
  longestWalk: NUM('Steps of the longest walk to a goal.'), farthestArrival: NUM('Its length in cm times the ground\'s cost.'), farthest: OBJ('The farthest cell, {x, y, z}.'),
  cellCm: NUM('The cell size.'), width: NUM('Cells across (x).'), height: NUM('Cells down (y).'), agentRadius: NUM('The navmesh agent radius.'),
  ledgeRounds: NUM('Solves run, each cutting the steps the navmesh did not join.'), ms: NUM('Milliseconds the call took.'),
};

export const AI_FLOW_FIELD_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.verify_flow_field', action: 'verify_flow_field', family: 'ai',
    topics: ['flow field', 'rts pathfinding', 'crowd pathfinding', 'units get stuck', 'can every unit reach', 'vector field navigation', 'flow field stale'],
    summary: 'Prove whether every unit on the navmesh reaches a goal by following a flow field, changing nothing. The navmesh is sampled into cells of cellCm: a cell is open where the mesh covers its centre and costs its nav area\'s cost under the filter, and a step between neighbours whose floors differ by more than the agent can step and climb is cut. With goals, the field is solved now: the arrival time is the eikonal solution (Fast Marching, so paths are not bent to 45 degree steps), every step the field takes is raycast along the navmesh and any the mesh does not join is cut and solved again, and every open cell is walked to prove it ends at a goal. With field (a field actor generate_flow_field placed), its stored directions are walked on today\'s navmesh instead and compared with a fresh solve, under the filter it was solved with unless filterClass names another. Problems: unreachable (cells with no way to any goal), stuck (walks that stop, loop or enter a blocked cell), unwalkable (steps across a gap or ledge), stale (the stored field no longer matches the level). Refused with NO_NAVMESH, ACTOR_NOT_FOUND, NOT_A_FLOW_FIELD, GOAL_OFF_NAVMESH, TOO_MANY_CELLS.',
    whenToUse: ['An RTS or crowd level must let every unit reach its goal, or a flow field may have gone stale after the level changed.'],
    whenNotToUse: ['One agent\'s path between two points is wanted (get_navigation_path).', 'Whether the player can jump to a point is wanted (prove_reachable).'],
    inputProps: { goals: GOALS, field: { type: 'string', description: 'A field actor (label) to judge as stored, in place of goals.' }, ...GRID },
    required: [],
    outputProps: { ...VERDICT_OUT, field: { type: 'string', description: 'The field actor judged.' } },
    outputRequired: [],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'verify_flow_field', goals: ['Base_Rally'] },
    exampleOutput: { success: true, message: '1 problem(s): 36 unreachable, 0 stuck, 0 unwalkable step(s), 0 stale of 6400 navmesh cell(s).', verdict: 'problems', unreachableCells: 36 },
  }),
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.generate_flow_field', action: 'generate_flow_field', family: 'ai',
    topics: ['make a flow field', 'rts unit movement', 'move many units to a goal', 'flow field follow', 'swarm movement', 'crowd to goal'],
    summary: 'Solve a flow field to the goals over the navmesh (as verify_flow_field, with every step the mesh does not join routed round) and put it in the game: an actor labelled name of the Blueprint at blueprintPath (made as an Actor Blueprint when missing) gets the FlowField behaviour, plain Blueprint variables FlowOrigin, FlowCellCm, FlowWidth, FlowHeight, FlowDirections, FlowArrival and FlowGoals holding the field, and the pure function FlowAt(Location) giving Direction, Arrival and Found. Each Pawn Blueprint in units gets the FollowFlowField behaviour: every tick it moves along FlowAt\'s direction (AddMovementInput) until it is within stopCm of a goal; its FlowField variable picks the field (default the level\'s first). Both run in a packaged game. A rerun replaces the field and the behaviours. The field actor keeps the filterClass it was solved with (verify_flow_field on it uses that one unless given another). The field actor and its data are one undo step, taken back when a later step is refused. The reply carries verify: verify_flow_field on the stored field. Refused with NO_NAVMESH, GOAL_OFF_NAVMESH, NOT_A_PAWN, PATH_NOT_PERMITTED, PIE_ACTIVE, TOO_MANY_CELLS.',
    whenToUse: ['Many units (an RTS army, a crowd, a swarm) should move to shared goals without one path query each.'],
    whenNotToUse: ['Only a check is wanted (verify_flow_field).', 'One agent should walk a path (an AI controller MoveTo).'],
    inputProps: {
      goals: GOALS,
      name: { type: 'string', description: 'The field actor\'s label (default FlowField).' },
      blueprintPath: { type: 'string', description: 'The field Blueprint (default /Game/AI/BP_FlowField).' },
      units: { type: 'array', items: { type: 'string' }, description: 'Pawn Blueprints that follow the field.' },
      stopCm: { type: 'number', minimum: 0, description: 'How near a goal, in cm times the ground\'s cost, a unit stops (default 1.5 cells).' },
      ...GRID,
    },
    required: ['goals'],
    outputProps: {
      field: { type: 'string', description: 'The field actor.' }, blueprint: { type: 'string', description: 'The field Blueprint.' },
      compiled: { type: 'boolean', description: 'The field Blueprint compiled with the FlowField behaviour.' },
      saved: { type: 'boolean', description: 'The field Blueprint was saved.' },
      units: ROWS('Each unit Blueprint: unit, compiled, saved.'),
      cells: NUM('Cells in the field.'), open: NUM('Cells on the navmesh.'), reached: NUM('Open cells with a way to a goal.'),
      ledgeRounds: NUM('Solves run.'), cellCm: NUM('The cell size.'),
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'verify_flow_field\'s verdict.' },
      verify: OBJ('verify_flow_field\'s full reply on the stored field.'),
    },
    outputRequired: [],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'generate_flow_field', goals: ['Base_Rally'], units: ['/Game/Units/BP_Soldier'] },
  }),
];

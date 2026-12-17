/**
 * animation_physics fire spread records
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Fire/): compile_fire_spread, audit_fire_spread.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../../model.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../../shared/play-test-props.js';
import { buildRecord } from '../../helpers.js';

const T = 'animation_physics';
const F = 'fire_spread';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const XYZ = (description: string): JsonObject => ({ type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false, description });
const RANGE = (description: string, minimum: number, maximum: number): JsonObject => ({
  type: ['number', 'array'], items: { type: 'number', minimum, maximum }, minItems: 2, maxItems: 2, minimum, maximum,
  description: `${description} A number, or [low, high]: the proof covers every value in the range, and each Play draws one from it.`,
});

const FIRE_IN: Record<string, JsonObject> = {
  center: XYZ('The region\'s centre, cm (default the origin). z is the height the ground is looked for around: each cell\'s ground is the first surface a trace straight down from 1 km above z to 1 km below meets; a region whose traces meet nothing is refused INVALID_ARGUMENT naming that window.'),
  sizeCm: XYZ('The region\'s extent along X and Y, cm (default 4000 by 4000), above 0. The cells it makes at cellCm (each side at least 2) are counted before any is made: more than 6400 is refused INVALID_ARGUMENT naming the count.'),
  cellCm: { type: 'number', minimum: 25, maximum: 2000, description: 'A cell\'s side, cm (default 100); at most 6400 cells.' },
  maxSlope: { type: 'number', minimum: 0.05, maximum: 10, description: 'A step climbing or dropping more than this over its run is not crossed, as a wall or a cliff (default 1: 45 degrees).' },
  fuelModel: { type: 'integer', minimum: 0, maximum: 13, description: 'Anderson (1982) fuel model for ground on an actor not named in fuels (default 1, short grass; 0 not burnable). 1-3 grass, 4-7 shrub, 8-10 timber litter, 11-13 logging slash.' },
  fuels: { type: 'array', maxItems: 256, items: { type: 'object', properties: { actorName: { type: 'string' }, fuelModel: { type: 'integer', minimum: 0, maximum: 13 } }, required: ['actorName'], additionalProperties: false }, description: 'Per actor the ground lies on: its fuel model (0 for roads, rock, water and buildings).' },
  ignitions: { type: 'array', maxItems: 64, items: XYZ('A point, cm.'), description: 'Where the fire starts: the cell under each point (default the region\'s centre).' },
  watch: { type: 'array', maxItems: 8, items: XYZ('A point, cm.'), description: 'Cells to report and to check in Play (default four, four fifths of the way to each side from the first ignition).' },
  oneHourPct: RANGE('Dead 1 h fuel moisture, percent (default 6).', 1, 60),
  tenHourPct: RANGE('Dead 10 h fuel moisture, percent (default 7).', 1, 60),
  hundredHourPct: RANGE('Dead 100 h fuel moisture, percent (default 8).', 1, 60),
  liveHerbPct: RANGE('Live herbaceous moisture, percent (default 60).', 30, 300),
  liveWoodyPct: RANGE('Live woody moisture, percent (default 90).', 30, 300),
  windMs: RANGE('The 20 ft (6.1 m) wind, m/s (default 0); reduced to midflame by each fuel bed\'s unsheltered adjustment factor.', 0, 40),
  windTowardDeg: RANGE('The direction the wind blows toward, degrees of level yaw (0 along +X, 90 along +Y; default 0); a range at most a full turn.', -720, 720),
  maxBoxes: { type: 'integer', minimum: 1, maximum: 256, description: 'The proof cuts the weather box into at most this many sub-boxes (default 32).' },
  tolerance: { type: 'number', minimum: 0.0001, maximum: 1, description: 'Cutting stops once every sub-box bounds the watched arrivals within this relative width (default 0.02).' },
  samples: { type: 'integer', minimum: 1, maximum: 512, description: 'Weathers run as points (the box\'s centre, its corners, seeded random points; default 64), before the box is cut: the range they give is reported beside the proof, and each must lie inside it.' },
  budgetMs: { type: 'integer', minimum: 1000, maximum: 300000, description: 'Wall-clock milliseconds for the proof (default 30000), which runs off the editor\'s game thread. The whole box\'s proof and its centre\'s sample always run; further samples and cuts stop when it is spent (proof.stoppedBy budgetMs): the bounds stay proven, only wider.' },
};

const FIRE_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['proven', 'unbounded', 'fault'], description: 'proven: every watched cell burns, under any weather in the box, between its bounds; unbounded: some weather in the box may never bring the fire to a watched cell (its moisture reaches extinction, or a firebreak holds); fault: a sampled weather fell outside the proof (an error of this action).' },
  grid: OBJ('nx, ny, cellCm, cells, burnable, fuels (per model in use: fuelModel, name, cells, baseRateMMin and reactionIntensityKWM2 at the box\'s centre weather, no wind or slope).'),
  defaultFuelOn: { type: 'array', items: { type: 'string' }, description: 'Actors the ground lay on that fuels did not name: they took fuelModel.' },
  actorsOutsidePaths: { type: 'integer', description: 'Actors outside the paths this caller may see that the ground traces met: passed through as if absent, counted and never named (absent when none).' },
  weather: OBJ('The weather box, each axis [low, high] in the units it was given.'),
  ignitions: ROWS('The ignition cells\' centres, {x, y, z}.'),
  watch: ROWS('Per watched cell: x, y, z, fuelModel, bounded, loMinutes and hiMinutes (the proven arrival bounds, rounded outward; -1 where none), seenLoMinutes and seenHiMinutes (the sampled weathers\' range), tightness (the sampled range over the proven one).'),
  proof: OBJ('boxes, samples, samplesOutside (cells a sampled weather burns outside the proof: 0 unless the action is at fault), worstRelativeWidth (-1 while a cell is still unbounded in a sub-box; a cell its sub-box\'s wettest weather never reaches is settled, not cut for), reachedCells (proven to burn), mayBeReachedCells, stoppedBy (tolerance, maxBoxes, budgetMs, or point: a box with nothing to cut), budgetMs, ms (wall time from the call\'s start, the ground traces included, until the proof was done).'),
};

const SUMMARY_MODEL = 'The region\'s ground is cut into square cells by straight-down visibility traces around center.z, each cell given the fuel model of the actor it lies on and the slope of the burnable ground around it. Each cell\'s spread rate along 16 directions is Rothermel\'s surface fire model (1972, with Albini\'s 1976 changes, as Andrews 2018 and BehavePlus run it: moisture and mineral damping, the live moisture of extinction, the wind factor with its wind limit and the slope factor added as vectors on the cell\'s slope plane, and the elliptical front of Anderson\'s 1983 length to width with the ignition at its rear focus). The fire\'s arrival at every cell is the least travel time over a 16-neighbour stencil, each step\'s time half its length over each end cell\'s rate (minimum travel time, Finney 2002). The weather is a box of ranges: the model is evaluated in outward-rounded interval arithmetic over sub-boxes of it (cut where the enclosure is widest), and the least travel time with each rate at its proven upper bound is a lower bound on every weather\'s arrival, and at its lower bound an upper bound, since least travel time only grows with a step\'s time; sampled weathers give the range actually seen beside it. The proof runs off the editor\'s game thread within budgetMs.';

export const FIRE_SPREAD_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_fire_spread`, action: 'compile_fire_spread', family: F,
    topics: ['wildfire', 'fire spread', 'grass fire', 'forest fire', 'burning ground', 'fire propagation', 'spreading flames', 'firebreak', 'bushfire'],
    summary: `Make a fire that spreads over a level's ground as a real surface fire does, with proven bounds on when it reaches each place. ${SUMMARY_MODEL} Writes a fire director Actor Blueprint of plain engine nodes and places it as actorName: when Play starts it draws each weather axis from its range, computes the same rates by the same formulas, and burns the grid as game time passes (timeScale fire minutes per game second), relaxing each due cell's steps until nothing changes, so every recorded arrival is the least travel time exactly. The grid is written as the class's defaults, so each director gets a Blueprint of its own (blueprintPath, or by default one made for it), and a Blueprint whose class already serves another actor, placed in a level or saved in one, is refused BLUEPRINT_IN_USE. A fire director already placed under actorName is reused when it runs that Blueprint, and replaced (taken away, and a new one placed in its level in the same undo step) when it runs another: in a level saved as a copy of one with a fire, for a fire made by an earlier version on /Game/Fire/BP_FireDirector, or with a changed blueprintPath; one director answers to the name. Any other actor answering to actorName or to <actorName>_Cells, or one outside the caller's paths, is refused ACTOR_NAME_TAKEN. The fire shows on an instanced plane per cell, the actor <actorName>_Cells in the director's level (this fire's cells in another level are taken away and placed again beside the director), made through the material tools: a fire clock Material Parameter Collection and a material that reads it (fuel colour, a glowing front, char behind it), saved in the look's folder (fireFolder); the editor shows the fire as it stands at previewMinutes under the box's centre weather. With keepPlayTest, a Play test is kept that each bounded watched cell burns inside its proven bounds, that those proven to burn later than a second of game time have not burnt at half a second, and that those no weather in the box reaches never burn; a timeScale the call gives that would burn the slowest bounded watched cell later than 2 game seconds before the test's hold ends (playTestHoldSeconds, default 12, at least 4) is refused TIME_SCALE_TOO_SLOW, the reply naming the least timeScale and the hold that fit. Everything it will write is checked before the proof runs and again after it (the level open in the editor must still be the one read: LEVEL_CHANGED). The Blueprint and the look's assets are saved first, then the level's edits (the director placed, reused or replaced; the cells' actor placed or rebuilt) are one undo step (undo), taken back when any of them fails. An undo cannot take the saved Blueprint back, so the director keeps the id of the build its class was compiled for (FireBuild) and the level's (FireLevelBuild, set in the undo step): when they differ (a recompile undone, or the level not saved after it) it prints so when Play begins and burns nothing until compiled again. A refusal after the director Blueprint was written puts back the recipe it held before (a placed director keeps running what it ran; a Blueprint this call made keeps the new recipe), and the reply says what was written. Refused before anything is written: EDITOR_STATE_MISMATCH (Play is running), ACTOR_NOT_FOUND (a fuels actor), INVALID_ARGUMENT, EDITOR_NOT_READY, ACTOR_NAME_TAKEN, BLUEPRINT_IN_USE, NOT_AN_ACTOR_BLUEPRINT, PATH_NOT_PERMITTED (blueprintPath, the look's folder, or the level a new director goes in outside the caller's paths), the path of a new Blueprint or look asset (ENGINE_CONTENT, INVALID_PATH, ASSET_ALREADY_EXISTS for another kind of asset there, PACKAGE_ERROR, CREATE_FAILED); after the proof EDITOR_STATE_MISMATCH (Play started while the fire was proven), PROOF_FAULT, LEVEL_CHANGED, TIME_SCALE_TOO_SLOW, or one of those above when the level changed while the proof ran. Refused writing the director Blueprint, which is put back as it was: NAME_CONFLICT, VARIABLE_TYPE_CONFLICT, FUNCTION_EXISTS, HOOK_EVENT_OWNED, BEHAVIOUR_IN_USE, DEFAULT_NOT_APPLIED, BEHAVIOUR_BREAKS_COMPILE, STEP_FAILED. Refused after it was written, the level left as it was and the recipe put back: SAVE_FAILED (the Blueprint, the fire clock or the material not saved), FIRE_LOOK_FAILED (or the material tools' own code), SPAWN_FAILED.`,
    whenToUse: ['A grass, brush, forest or slash fire should spread over the level\'s ground by wind, slope, fuel and moisture, stopped by roads, rock and firebreaks.', 'A fire\'s arrival at a place (a village, an objective) must stay within known times whatever the weather in a range.'],
    whenNotToUse: ['Only the bounds, nothing written (audit_fire_spread).', 'A fire or smoke effect with no spread (manage_effect Niagara systems).', 'Damage over time to characters (manage_combat, manage_gas).'],
    inputProps: {
      ...FIRE_IN,
      blueprintPath: { type: 'string', description: 'The fire director Actor Blueprint, made when absent; a fire director placed under actorName that runs another is replaced. Default: the one the placed director runs when it serves that director alone, else the first of /Game/Fire/<level>/BP_<actorName>, BP_<actorName>_2, ... that serves no other actor, so fires in two levels (or two fires in one) never share a class.' },
      actorName: { type: 'string', description: 'The placed director\'s label (default FireDirector); its cells are <label>_Cells. A fire director already under it is reused or replaced; any other actor under it, or under <label>_Cells, is refused ACTOR_NAME_TAKEN.' },
      fireFolder: { type: 'string', description: 'Content folder for the fire\'s clock collection and material, MPC_Fire_<actorName>_Cells and M_Fire_<actorName>_Cells. Default: one look per director, as its Blueprint is: where a director compiled again in place already keeps its clock (when that clock serves it alone), else beside the director Blueprint and named after it (/Game/Fire/<level>/BP_FireDirector_2 gives /Game/Fire/<level>/MPC_Fire_FireDirector_2_Cells and M_Fire_FireDirector_2_Cells).' },
      timeScale: { type: 'number', minimum: 0.000001, description: 'Fire minutes per game second (default: the slowest bounded watched cell burns two seconds before playTestHoldSeconds ends). With keepPlayTest, one that burns it later than that is refused TIME_SCALE_TOO_SLOW before anything is written.' },
      previewMinutes: { type: 'number', minimum: 0, description: 'The fire time the editor shows, minutes (default half the slowest bounded watch).' },
      ...PLAY_TEST_IN,
    },
    required: [],
    outputProps: {
      ...FIRE_OUT,
      blueprintPath: { type: 'string', description: 'The director Blueprint written.' },
      director: { type: 'string', description: 'The placed director\'s label (reused, or placed in place of one that ran another Blueprint).' },
      cellsActor: { type: 'string', description: 'The actor holding the cells\' instanced mesh, in the director\'s level.' },
      material: { type: 'string', description: 'The cells\' material.' },
      clockCollection: { type: 'string', description: 'The fire clock\'s Material Parameter Collection (scalar FireClock, game seconds since the fire started).' },
      timeScale: { type: 'number', description: 'Fire minutes per game second.' },
      previewMinutes: { type: 'number', description: 'The fire time the editor shows.' },
      previewBurntCells: { type: 'integer', description: 'Cells burnt by previewMinutes under the centre weather.' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope} for the level\'s edits (the director placed, or the one it replaced put back, and its cells), one step; the saved assets stay.' },
      ...PLAY_TEST_OUT,
    },
    outputRequired: ['verdict'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_fire_spread', sizeCm: { x: 6000, y: 6000 }, fuelModel: 1, oneHourPct: [4, 8], windMs: [2, 5], windTowardDeg: [-15, 15], keepPlayTest: true },
    exampleOutput: { success: true, message: 'Fire compiled: 3721 cells in FireDirector, proof proven over 32 weather boxes. Press Play to burn it.', verdict: 'proven' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_fire_spread`, action: 'audit_fire_spread', family: F,
    topics: ['fire spread time', 'how fast fire spreads', 'fire arrival time', 'rate of spread', 'firebreak check', 'will the fire reach'],
    summary: `Work out, changing nothing, how a fire would spread over a level's ground and prove when it reaches each watched place. ${SUMMARY_MODEL} The fire's own cells are no ground; an actor outside the caller's paths is passed through and never named (actorsOutsidePaths says how many). Refused: ACTOR_NOT_FOUND, INVALID_ARGUMENT, PIE_ACTIVE (Play is running: the ground is read from the editor level), EDITOR_NOT_READY.`,
    whenToUse: ['Checking how soon a fire reaches a place, or whether a firebreak holds, under a range of weather, before making it.'],
    whenNotToUse: ['Making the fire in the level (compile_fire_spread).'],
    inputProps: FIRE_IN,
    required: [],
    outputProps: FIRE_OUT, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'audit_fire_spread', fuelModel: 3, windMs: [1, 4], watch: [{ x: 1500, y: 0, z: 0 }] },
    exampleOutput: { success: true, message: 'Fire spread proven over 1681 cells and 32 weather boxes (nothing written).', verdict: 'proven' },
  }),
];

/**
 * Underwater records (2 actions), answered by the EngineWireWorld domain pack
 * (plugins/EngineWire/Source/EngineWireWorld/Private/Underwater/): verify_underwater, setup_swimming.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { bool, int, num, str } from '../shared/schema-props.js';

const F = 'water';
const OBJ = (description: string) => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const ROWS = (description: string) => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const JUDGE = {
  characterPath: str('Character Blueprint whose swim speed, capsule radius and Oxygen behaviour (MaxOxygen) the check uses (default the engine\'s: 300 cm/s, 34 cm, no oxygen).'),
  breathSeconds: { type: 'number', minimum: 0, description: 'Seconds of breath (default the character\'s MaxOxygen, else 30).' },
  swimSpeed: { type: 'number', minimum: 0, description: 'Swim speed in cm/s (default the character\'s MaxSwimSpeed, else 300).' },
  cellCm: { type: 'number', minimum: 25, maximum: 1000, description: 'Size in cm of the cells the water is sampled in (default 100).' },
  surfaceToleranceCm: { type: 'number', minimum: 0, maximum: 1000, description: 'How far in cm a water volume\'s top may sit from its body\'s surface (default 25).' },
  maxCells: { type: 'integer', minimum: 1000, maximum: 20000000, description: 'Most cells sampled before TOO_MANY_CELLS (default 2,000,000).' },
};

export const UNDERWATER_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.verify_underwater', action: 'verify_underwater', family: F,
    topics: ['can the player swim', 'drowning', 'underwater cave', 'out of breath', 'swim volume', 'oxygen check', 'underwater check', 'character walks on the bottom instead of swimming'],
    summary: 'Find where a character cannot swim or drowns, changing nothing. A Character swims only inside a physics volume marked Water Volume; Water plugin bodies draw water but add none. Each water body is checked for a water volume under it (swim_volume), whose top is its surface within surfaceToleranceCm (surface: above it the character swims in air, below it wades out), and for an underwater post process material (look). The space around the level\'s water volumes is sampled into cells of cellCm, each solid (a sphere of the swimmer\'s capsule radius hits blocking geometry), water (inside a water volume) or air, and the shortest swim from every water cell to air is found over the 26 neighbours with their true lengths, never cutting the corner of rock. Water with no way up to air always drowns (sealed); water farther from air than half the breath (breathSeconds x swimSpeed, there and back) is a trap (breath). The reply gives the farthest water and the path from it to air. Read only. Refused with NOT_A_CHARACTER, TOO_MANY_CELLS (raise cellCm or maxCells).',
    whenToUse: ['After building water, an underwater cave or a flooded level: prove the player can swim it and reach air in time.', 'A character walks along the bottom instead of swimming, or drowns where it should not.'],
    whenNotToUse: ['Water bodies or floaters are wrong above the surface (verify_water).', 'Water should be made swimmable (setup_swimming).'],
    inputProps: { ...JUDGE },
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems', 'no_water'], description: 'ok: every water cell reaches air in time; problems: see problems; no_water: no water volumes and no water bodies.' },
      problems: ROWS('Each finding: check (swim_volume, surface, look, can_swim, sealed, breath), text, actor, at {x, y, z}.'),
      volumes: int('Water volumes in the level.'),
      waterCells: int('Water cells sampled.'),
      sealedCells: int('Water cells with no way to air.'),
      trapCells: int('Water cells too far from air for the breath.'),
      traps: ROWS('The first 64 trap cells, {x, y, z}.'),
      farthestCm: num('The longest swim to air in cm.'),
      secondsThereAndBack: num('Seconds to swim to the farthest water and back.'),
      farthest: OBJ('The farthest water cell, {x, y, z}.'),
      pathToAir: ROWS('The swim from the farthest water to air, cell by cell.'),
      breathSeconds: num('The breath used.'), swimSpeed: num('The swim speed used.'), oxygen: bool('The character has the Oxygen behaviour.'),
      cellCm: num('The cell size.'), cells: int('Cells sampled.'), ms: num('Milliseconds the call took.'),
    },
    effect: 'read', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'verify_underwater', characterPath: '/Game/Characters/BP_Hero' },
    exampleOutput: { success: true, message: '1 problem(s) under water: 0 sealed and 212 out-of-breath cell(s) of 5400.', verdict: 'problems', trapCells: 212 },
  }),
  buildRecord({
    id: 'build_environment.setup_swimming', action: 'setup_swimming', family: F,
    topics: ['make water swimmable', 'swimming', 'add swim volume', 'oxygen', 'breath meter', 'drowning damage', 'underwater post process'],
    summary: 'Make the level\'s water bodies swimmable and prove it with verify_underwater. Each body (waterBodies, default all) gets water physics volumes whose top is its surface and whose bottom reaches the deepest bed under it: one box for a lake or ocean, a chain of boxes along a river\'s course, each short enough that the surface falls no more than twice surfaceToleranceCm along it and long enough past its ends to close the outside of a bend. A rerun replaces the volumes an earlier run made for the body. underwaterLook (default true) fills its missing underwater post process material from the body type\'s defaults. With characterPath, the Character can swim (Can Swim on, swimSpeed when sent) and gets the Oxygen behaviour, plain Blueprint nodes that run in a packaged game: every 0.1 s, while its head is under water (it swims, and a trace from above its water volume down to its eyes enters the volume) Oxygen falls, at 0 it takes drownDamagePerSecond and OnDrowning fires, and out of the water it refills at refillPerSecond; OnOxygenChanged reports each value. The Blueprint compiles and saves, all or nothing. The reply carries verify: verify_underwater\'s verdict on the result. Refused with ACTOR_NOT_FOUND, NOT_A_CHARACTER, NO_WATER, PIE_ACTIVE, WATER_PLUGIN_NOT_ENABLED.',
    whenToUse: ['Water exists and a character should swim in it, hold its breath and drown when it runs out.'],
    whenNotToUse: ['Only a check is wanted (verify_underwater).', 'A single physics volume of your own size (create_physics_volume with bWaterVolume).'],
    inputProps: {
      waterBodies: { type: 'array', items: { type: 'string' }, description: 'Water bodies to fill (labels or names); default every one.' },
      underwaterLook: bool('Fill a missing underwater post process material (default true).'),
      breathSeconds: { type: 'number', minimum: 1, description: 'Seconds of breath the Oxygen behaviour holds (default 30).' },
      refillPerSecond: { type: 'number', minimum: 0, description: 'Seconds of breath regained per second out of the water (default 5).' },
      drownDamagePerSecond: { type: 'number', minimum: 0, description: 'Damage per second once out of breath (default 10).' },
      characterPath: JUDGE.characterPath, swimSpeed: JUDGE.swimSpeed, cellCm: JUDGE.cellCm, surfaceToleranceCm: JUDGE.surfaceToleranceCm, maxCells: JUDGE.maxCells,
    },
    outputProps: {
      volumes: { type: 'array', items: { type: 'string' }, description: 'The water volumes made.' },
      bodies: int('Water bodies filled.'),
      compiled: bool('The character compiled with the Oxygen behaviour.'),
      saved: bool('The character Blueprint was saved.'),
      swimSpeed: num('The character\'s swim speed now.'),
      breathSeconds: num('The breath the behaviour holds.'),
      verdict: { type: 'string', enum: ['ok', 'problems', 'no_water'], description: 'verify_underwater\'s verdict.' },
      verify: OBJ('verify_underwater\'s full reply on the result.'),
    },
    plugins: ['Water'], effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'setup_swimming', characterPath: '/Game/Characters/BP_Hero', breathSeconds: 20 },
  }),
];

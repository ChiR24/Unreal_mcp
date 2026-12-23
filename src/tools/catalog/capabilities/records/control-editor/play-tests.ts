/**
 * Generated play test records: run_play_tests, list_play_tests, delete_play_test (plugin Domains/Play/McpPlayTests). A
 * test is made by an execute that changes the level with options.expect (options.generateTest).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const F = 'play_tests';
const D = 'editor';

const TEST_ROW = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'A kept test: id, level, expect (what the call expected, each held in the editor when it was made), invariants (its requirements still true after it), dropped (assertions left out, with why), warmupSeconds, holdSeconds, sampleSeconds, fps and origin (the call it came from).',
} as const;

export const PLAY_TEST_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_editor', action: 'run_play_tests', domain: D, family: F,
    editorStates: ['edit'],
    summary: 'Run play tests in the running game: the ones generated from calls\' expectations, or new ones given in assertions (did the logic just written run? `logged "Door ready" >= 1` after a Blueprint prints it on BeginPlay; keep true also keeps them as a test of the level). Each runs in a Play session of its own on the open level: Play starts, the game is stepped at fixed steps of fps (default 20; raised to the physics clock\'s own rate, 1 / the project\'s MaxPhysicsDeltaTime (30 by default) or its substeps\' when that is finer, so physics runs at game speed; each result\'s fps is the step it ran at) so the samples land on the same game times everywhere, every assertion (expect and invariants, in execute\'s expect language) is judged in the running game every sampleSeconds from warmupSeconds to holdSeconds (defaults 0.25, 0.5, 3), and Play ends. A test passes only when every assertion held at every sample and no Blueprint runtime error was logged: what was set in the editor must also be what the game shows once its Blueprints, physics and game code have run. fail names the first assertion that did not hold, the game time it failed at, what was found and the call that fixes it; inconclusive when one could not be judged; error when Play did not start, ended early, or game time stopped advancing (the game paused itself), and for a kept test of the open level whose file no longer loads (a class it spawns or an action it presses is gone); not_run for a test of another level (the open level is never changed). ids picks tests (default every test of the open level). Each test is also Unreal Automation test EngineWire.Generated.<id>. Refused: INVALID_ARGUMENT (an assertion in assertions does not parse, or reads the call\'s own reply, as noWarnings does), PIE_ACTIVE (Play is running: a test starts its own), PLAYTEST_RUNNING, TEST_NOT_FOUND.',
    topics: ['run play tests', 'regression tests in play', 'functional test', 'does it still hold in game', 'generated tests', 'test the level in play', 'check blueprint runs in game', 'does my blueprint work', 'verify logic at runtime', 'test begin play', 'prove the event fires'],
    whenToUse: ['After writing Blueprint logic, to see it run in the game, not only compile: give assertions on what it prints or sets (write_graph_from_code answers this call ready to send, as checkInPlay).', 'After changes, to prove that what earlier calls expected still holds in the running game.', 'Before a release, as a regression pass over a level.'],
    whenNotToUse: ['Whether the player can walk somewhere (use playtest).'],
    inputProps: {
      ids: { type: 'array', items: { type: 'string' }, maxItems: 32, description: 'Tests to run, by id (PT_...); default every test of the open level.' },
      assertions: { type: 'array', items: { type: 'string' }, maxItems: 32, description: 'Assertions to judge in the running game now, in execute\'s expect language, instead of kept tests: logged "text" >= 1 (the game printed it), an actor\'s property, a widget the game shows (WBP_Hud.Health.Percent > 0.5, WBP_Menu.Play visible), a distance; over time with the clock t (Guard.Timer in t - 0.6 .. t + 0.1) and the windows at T:, during A..B:, eventually A..B:. Not with ids.' },
      keep: { type: 'boolean', description: 'With assertions: also keep the assertions as a play test of the open level (keptId), with this call\'s spawn, input, holdSeconds and fps, so later runs judge what this one did. A level never saved (/Temp/...) keeps none (kept false, notKeptWhy); the assertions are still judged.' },
      spawn: { type: 'array', maxItems: 16, items: { type: 'object', additionalProperties: false, properties: { class: { type: 'string', description: 'A Blueprint asset path (/Game/BP_Door) or an actor class path; a Widget Blueprint (/Game/UI/WBP_Hud) is put on the player\'s screen instead, its widgets judged as the game draws them: WBP_Hud.Title.Font.Size == 24, WBP_Hud.Title visible.' }, location: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 }, rotation: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: '[pitch, yaw, roll]' } }, required: ['class'] }, description: 'With assertions: actors spawned into the Play world only, as Play begins (their BeginPlay runs then), so a Blueprint is judged running without placing it in the level: the editor level and the disk are not changed. Kept with keep. A class that does not load as an actor or User Widget class is refused before Play starts.' },
      input: { type: 'array', maxItems: 64, items: { type: 'object', additionalProperties: false, properties: { key: { type: 'string', description: 'A key the player presses (W, SpaceBar, LeftMouseButton, Gamepad_LeftX), through the player controller as a real key: Blueprint key events, legacy mappings and Enhanced Input mapping contexts all see it.' }, action: { type: 'string', description: 'Instead of key: an Enhanced Input action asset (/Game/Input/IA_Jump), injected every frame it is held.' }, at: { type: 'number', minimum: 0, maximum: 60, description: 'Game seconds from Play\'s start it goes down.' }, holdSeconds: { type: 'number', minimum: 0, maximum: 60, description: 'Game seconds it stays down (default 0.1; at least one frame).' }, value: { type: 'number', description: 'An action\'s axis value (default 1).' }, y: { type: 'number', description: 'The Y of a 2D-axis action.' } }, required: ['at'] }, description: 'With assertions: what the player presses while the test runs, on a schedule of game time, so the logic is judged doing what it does with input (a combo, a reload, a jump), not only idle. Kept with keep. Judge the effect over time with t and the windows: at 1.2: Hero.Ammo == 29, during 1.1..1.5: Hero.Move == 0, eventually 1..2: Door hidden.' },
      holdSeconds: { type: 'number', minimum: 0, maximum: 60, description: 'Game seconds each assertion must keep holding, for every test run (default each test\'s own, 3; a run holds on to its last window and release).' },
      fps: { type: 'number', minimum: 10, maximum: 120, description: 'Fixed game steps per second (default each test\'s own, 20); a run steps at least as often as the physics clock (each result\'s fps).' },
    },
    required: [],
    outputProps: {
      kept: { type: 'boolean', description: 'With keep: whether the assertions were kept as a test.' },
      keptId: { type: 'string', description: 'With assertions and keep: the id the assertions are kept under.' },
      notKeptWhy: { type: 'string', description: 'With keep, when kept is false: why (the open level was never saved).' },
      verdict: { type: 'string', enum: ['pass', 'fail', 'inconclusive', 'error'], description: 'pass when every test passed; fail when one failed; error when Play failed; else inconclusive.' },
      summary: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'How many tests passed, failed, were inconclusive, errored or were not run.' },
      results: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each test: id, verdict, message, assertions [{assertion, verdict (ok, failed, unknown), actual, samples, failedAt, nextCall}], dropped (the kept test\'s assertions left out of the run, with why), scriptErrors, gameSeconds, frames, fps (the step it ran at; 0 when not run).' },
    },
    outputRequired: ['results'],
    effect: 'write', behavior: { longRunning: true },
    costLatency: 'long-running',
    costResources: 'medium',
    exampleInput: { action: 'run_play_tests' },
    exampleOutput: { success: true, message: '1 of 2 play test(s) passed.', verdict: 'fail', summary: { pass: 1, fail: 1, inconclusive: 0, error: 0, not_run: 0 }, results: [{ id: 'PT_3fa2c1d09b7e', verdict: 'fail', message: 'Fail: \'Lamp on Table\' did not hold in the running game at 0.75 s: Lamp is 42 cm below Table\'s top', assertions: [{ assertion: 'Lamp on Table', verdict: 'failed', actual: 'Lamp is 42 cm below Table\'s top', samples: 2, failedAt: 0.75 }], dropped: [], scriptErrors: [], gameSeconds: 3, frames: 60 }] },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'list_play_tests', domain: D, family: F,
    editorStates: ['edit', 'simulate', 'pie'],
    summary: 'List the play tests kept in the project (Tests/EngineWire/PlayTests), each generated by an execute that changed the level with options.expect: its id, level, the assertions it judges in the running game (expect and invariants), those left out with why, its timing and the call it came from; unloadable lists kept tests whose file no longer loads, with why (run_play_tests reports them as error, delete_play_test removes them). level keeps only one level\'s tests.',
    topics: ['list play tests', 'generated tests', 'which tests are kept'],
    whenToUse: ['To see which play tests exist before running or deleting them.'],
    whenNotToUse: ['To run them (use run_play_tests).'],
    inputProps: {
      level: { type: 'string', description: 'Only this level\'s tests (its package, /Game/Maps/Arena).' },
    },
    required: [],
    outputProps: {
      tests: { type: 'array', items: TEST_ROW, description: 'The kept tests.' },
      unloadable: { type: 'array', items: { type: 'object', additionalProperties: false, properties: { id: { type: 'string' }, level: { type: 'string', description: 'Empty when the file broke before naming one.' }, error: { type: 'string' } }, required: ['id', 'level', 'error'] }, description: 'Kept tests whose file no longer loads (a class they spawn or an action they press is gone, the JSON broke).' },
      folder: { type: 'string', description: 'Where they are kept.' },
      openLevel: { type: 'string', description: 'The level open in the editor.' },
    },
    outputRequired: ['tests'],
    effect: 'read',
    exampleInput: { action: 'list_play_tests' },
    exampleOutput: { success: true, message: '1 play test(s) kept.', tests: [{ id: 'PT_3fa2c1d09b7e', level: '/Game/Maps/Arena', expect: ['Lamp on Table'], invariants: [], dropped: [] }], unloadable: [], folder: 'C:/Projects/MyGame/Tests/EngineWire/PlayTests', openLevel: '/Game/Maps/Arena' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'delete_play_test', domain: D, family: F,
    editorStates: ['edit', 'simulate', 'pie'],
    summary: 'Delete a kept play test by id (its Tests/EngineWire/PlayTests/<id>.json). Refused: TEST_NOT_FOUND.',
    topics: ['delete play test', 'remove generated test'],
    whenToUse: ['A generated test checks something that is meant to change.'],
    whenNotToUse: ['To stop a test being made: send the call with options.generateTest false.'],
    inputProps: {
      id: { type: 'string', description: 'The test\'s id (PT_...).' },
    },
    required: ['id'],
    outputProps: {
      id: { type: 'string', description: 'The test deleted.' },
    },
    outputRequired: ['id'],
    effect: 'write',
    exampleInput: { action: 'delete_play_test', id: 'PT_3fa2c1d09b7e' },
    exampleOutput: { success: true, message: 'Deleted play test PT_3fa2c1d09b7e.', id: 'PT_3fa2c1d09b7e' },
  }),
];

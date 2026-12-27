/**
 * Explore record: explore_level, the level explored by a pawn of the running game with sticky random moves from an archive
 * of cells (Go-Explore's first phase without learning; plugin Domains/Play). Its own family, as playtest's is. And
 * play_through, the level played with held and tapped keys by somebody who does not know it (Domains/Play/Through).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';
import { reflectedRows as ROWS } from '../shared/schema-props.js';

const F = 'explore';
const D = 'editor';

export const EXPLORE_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_editor', action: 'explore_level', domain: D, family: F,
    editorStates: ['pie'],
    topics: ['explore the level', 'find where the player can fall out', 'find holes the player falls through', 'automatic play test', 'find unreachable areas', 'level coverage', 'find places the player gets stuck'],
    summary: 'Explore the running level with a pawn the way a tester would, to find what a model cannot see by reading it: places the pawn falls out of the level (below its kill height) or leaves the playable area, traps it cannot get out of, parts of the nav mesh no path from the start reaches (islands: a sealed room), and Blueprint errors raised on the way. In a Play session started through this server (others are refused with PLAY_NOT_STARTED_BY_MCP). Go-Explore\'s first phase, without learning: an archive of cells (the grid cell, the height band and the truth of the track assertions), each kept with the moves that first reached it; every round walks the pawn back to a cell (along the nav mesh, else teleported) and explores from there with sticky random moves (the last one repeated 19 times in 20, jumps included), through the pawn\'s own movement: no OS input. op start begins a session for the player\'s pawn or actorName\'s and explores for seconds; continue explores more (cell picks where the next round starts, else cells chosen less often are preferred); read answers with what was found; stop ends the session. Start and continue use a wall-clock limit of 1 to 22 seconds (default 10) and suppress background CPU throttling. Read and stop do not run another round.',
    whenToUse: [
      'Checking a level for holes, ledges the player falls off, rooms nobody can reach, or spots the player gets stuck, before a person plays it.',
      'Measuring how much of the level a pawn can reach from its start (coverage).',
    ],
    whenNotToUse: [
      'Whether one place can be reached from another: get_ai_info info path answers without playing, playtest walks there and judges the leg.',
    ],
    inputProps: {
      op: { type: 'string', enum: ['start', 'continue', 'read', 'stop'], description: 'start a session (and explore), continue exploring, read what was found, or stop the session.' },
      actorName: { type: 'string', description: 'start: the pawn to drive (one with a controller, such as a placed Character an AI controller possesses at Play); default the player\'s.' },
      cellCm: { type: 'number', description: 'start: the cell size on the floor plan, in cm (50-2000, default 200).' },
      heightCm: { type: 'number', description: 'start: the height band, in cm (25-1000, default 100): a ledge above another floor is another cell.' },
      track: { type: 'array', items: { type: 'string' }, description: 'start: assertions in execute\'s expect language whose truth joins the cell (Door_1 hidden, BP_Key exists), at most 16: the same place with a door open is a new cell to explore from. A teleport cannot restore them.' },
      seed: { type: 'number', description: 'start: the seed of the random moves (default 1): the same seed repeats the same moves.' },
      seconds: { type: 'number', description: 'start and continue: real seconds to explore before answering (1-22, default 10).' },
      cell: { type: 'number', description: 'continue: the archive index of the cell the next round starts from (read with detail lists them).' },
      detail: { type: 'boolean', description: 'read and stop: list the archive, each cell as {cell, where, parent, chosen, leads, flags}, at most 200.' },
    },
    required: ['op'],
    outputProps: {
      cells: { type: 'number', description: 'Cells in the archive: places the pawn stood (none filed in mid-air).' },
      rounds: { type: 'number', description: 'Rounds begun so far, an escape cutting one short included.' },
      coverage: { type: 'number', description: 'Of the nav-mesh cells sampled at start, the share the pawn stood in (0-1).' },
      findings: ROWS('What was found, each {kind (escape_killz, escape_bounds, trap, script_error), text, where [x, y, z], cell (the first cell of its round: explore from it to see it again), t (game seconds)}; one per kind and floor-plan cell, at most 64.'),
      islands: { type: 'array', items: { type: 'array', items: { type: 'number' } }, description: 'Nav-mesh points sampled at start that no path from the start reaches and no visited cell holds, at most 32: a sealed room, a roof the level never connects.' },
      archive: ROWS('With detail: the cells, each {cell, where, parent, chosen, leads, flags}.'),
      stopped: { type: 'string', description: 'Why an exploring call answered: seconds, paused, pawn_lost or world_ended.' },
    },
    effect: 'write', behavior: { longRunning: true },
    costLatency: 'long-running', // a call explores up to 22 real seconds
    costResources: 'high',
    exampleInput: { action: 'explore_level', op: 'start', actorName: 'Tester', seconds: 15 },
    exampleOutput: { success: true, message: 'Explored.', cells: 42, rounds: 7, coverage: 0.61, findings: [{ kind: 'escape_killz', text: 'the pawn fell below the level\'s kill height', where: [1200, -40, -520], cell: 9, t: 6.2 }], islands: [[3400, 200, 10]], stopped: 'seconds' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'play_through', domain: D, family: F,
    editorStates: ['pie'],
    topics: ['find where players get stuck', 'where a player gives up', 'first time player test', 'naive player bot', 'bot plays the level', 'hold a key and tap jump', 'hold a key and tap space', 'automatic playthrough', 'can the level be beaten', 'smoke test a level'],
    summary: 'Play the running game with nothing but held and tapped keys, as somebody does who does not know it, and get told where that stops getting anywhere. Each stop says how it looked (standing, going_round, put_back: the game sent the player back again and again, paused, no_pawn), where, for how long, whether the player went on after all, what they stood against (a wall that draws nothing is named as one), the texts on the screen, and which picture shows it: one picture per stop, the HUD in it, together on one numbered sheet in the answer. Follows the player through deaths, respawns and level changes, for up to half an hour of play. A test that was written knowing the way never shows such a place.',
    whenToUse: [
      'Whether a person who has never seen the level gets through it, and at which door, gap, quiz or menu they would give up.',
      'After a change to a level or its rules: does somebody who only runs and jumps still get to the end.',
    ],
    whenNotToUse: [
      'Holes, unreachable rooms and places nobody walks on purpose: explore_level tries random moves.',
      'One jump or one move measured exactly: control_actor sample_motion.',
    ],
    inputProps: {
      hold: { type: 'array', items: { type: 'string' }, maxItems: 8, description: 'Keys held down the whole time, by name (W, D, Right): the way a player would run.' },
      tap: { type: 'array', maxItems: 8, items: { type: 'object', additionalProperties: false, properties: { key: { type: 'string' }, everySeconds: { type: 'number', minimum: 0.1, maximum: 60 }, holdSeconds: { type: 'number', minimum: 0.02, maximum: 54 } }, required: ['key'] }, description: 'Keys pressed again and again, each {key, everySeconds (default 1.2), holdSeconds (default 0.3)}: SpaceBar to jump, E to use. hold and tap take 8 keys together, at least one.' },
      seconds: { type: 'number', minimum: 1, maximum: 1800, description: 'Seconds of play (default 120). One call ends after 280 real seconds at the latest; the game goes on from there, and so does the next call.' },
      stuckSeconds: { type: 'number', minimum: 1, maximum: 120, description: 'A stop is this long without any new ground (default 10).' },
      giveUpSeconds: { type: 'number', minimum: 1, maximum: 600, description: 'The run ends once one stop has lasted this long with nothing new to read on the screen or on a sign nearby (default 40): a scene or a gate that goes on by itself is waited out.' },
      groundCm: { type: 'number', minimum: 20, maximum: 5000, description: 'What counts as new ground: a cube of this size the player was not in yet, in cm (default 200).' },
      fps: { type: 'number', minimum: 5, maximum: 240, description: 'Play at a fixed step of 1/fps a frame: the same every time, and faster than real time in an editor that draws more frames than that. Left out, the game runs in real time.' },
      pictures: { type: 'boolean', description: 'Take the pictures (default true).' },
    },
    requiredOneOf: ['hold', 'tap'],
    outputProps: {
      ended: { type: 'string', description: 'Why the run is over: seconds (played to the end), stuck (giveUpSeconds at one stop with nothing new to read), real_time (280 real seconds), too_many_stops (24), level_changed (for a caller held to folders) or play_ended.' },
      gotOn: { type: 'boolean', description: 'True when the player was still getting on as the time was over.' },
      playedSeconds: { type: 'number', description: 'Seconds of play; while the game is paused, real ones.' },
      stops: ROWS('Each place that held the player up: kind (standing, going_round, put_back, paused, no_pawn), level, where [x, y, z], atSeconds, seconds, wentOn, and where there is any: putBack (how often the game sent the player back), against, onScreen (widgets with their texts), saidMeanwhile (texts that came up during it: something goes on while the player stands), picture (its number on the sheet) or noPicture.'),
      putBack: { type: 'number', description: 'How often the game sent the player back over the whole run: deaths, pits, a level begun again.' },
      levels: ROWS('The levels played, each {level, atSeconds}.'),
      path: { type: 'array', items: { type: 'array', items: { type: 'number' } }, description: 'Where the player was: [seconds, x, y, z], at most about 60.' },
      end: { type: 'array', items: { type: 'number' }, description: 'Where the player was at the end, [x, y, z].' },
      endPicture: { type: 'number', description: 'The number of the picture taken at the end, when that was no stop.' },
      pictures: ROWS('The pictures on the sheet, each {number, path, width, height}; the files stay in Saved/Screenshots/WindowsEditor.'),
      textsCameUp: { type: 'number', description: 'Texts that came up during the run: widgets\' texts, and text renders in the level in the player\'s sight.' },
      textsTooShort: ROWS('Those of them gone again before a player could have read them, the one that lacked most first, at most 20 (a warning counts them all): {text, by (its widget or actor), atSeconds, seconds (it stood), needs, times (it came up)}. needs is 0.9 s to notice a text and one for every 17 letters. Seconds are the player\'s own, whatever slow motion or a pause does. One that stood long enough once, or came up often enough to be read bit by bit, is left out.'),
      scriptErrors: { type: 'array', items: { type: 'string' }, description: 'Blueprint errors raised during the run, at most 8.' },
      mimeType: { type: 'string', description: 'The sheet\'s, image/png or image/jpeg.' },
      width: { type: 'number', description: 'The sheet\'s, in pixels.' },
      height: { type: 'number', description: 'The sheet\'s, in pixels.' },
      imageBase64: { type: 'string', description: 'The sheet, handed back as an image.' },
    },
    effect: 'write', behavior: { longRunning: true },
    costLatency: 'long-running', // plays up to 280 real seconds; past half a minute the call answers with a task
    costResources: 'high',
    exampleInput: { action: 'play_through', hold: ['D'], tap: [{ key: 'SpaceBar', everySeconds: 1.2 }], seconds: 180 },
    exampleOutput: { success: true, message: '96 s of play: 2 place(s) held the player up for 10 s or longer, the last one to the end.', ended: 'stuck', gotOn: false, playedSeconds: 96.4, stops: [{ kind: 'standing', level: 'L_Harbor', where: [12935, 0, 88], atSeconds: 31.2, seconds: 14.6, wentOn: true, against: 'CTop (Box, which draws nothing) on its +X side', onScreen: ['WBP_Hud: WAIT FOR IT'], picture: 1 }, { kind: 'put_back', level: 'L_Harbor', where: [16410, 0, 210], atSeconds: 55.9, seconds: 40.5, wentOn: false, putBack: 6, picture: 2 }], putBack: 6, levels: [{ level: 'L_Harbor', atSeconds: 0 }], path: [[0, 0, 0, 88], [3, 1820, 0, 88]], end: [14020, 0, 88] },
  }),
];

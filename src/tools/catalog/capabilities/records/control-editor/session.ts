/**
 * PIE session lifecycle records: play, stop, stop_pie, pause, resume, eject,
 * possess; get_last_play, what the user did in theirs (plugin Domains/Play/Trail).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { reflectedRows as ROWS } from '../shared/schema-props.js';
import { P } from './properties.js';

const F = 'session';
const D = 'editor';
const USER_ASKED = { type: 'boolean', description: 'true when the user asked for this: ends a Play they started themself too. Without it theirs goes on and the call is refused (PIE_ACTIVE).' } as const;

export const SESSION_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_editor', action: 'play', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    topics: ['play in editor', 'pie', 'start pie', 'start game', 'run game', 'press play', 'simulate', 'multiplayer separate processes', 'play with another game mode'],
    aliases: ['control_editor.start_pie'],
    summary: 'Start Play-In-Editor (PIE) session; answers once the play world has begun play. It plays in the level viewport, or with windowSize in a window of its own at that size (the editor\'s own play settings are left as they were), so the game and its UI are drawn, and pictured by a game_viewport screenshot, at the resolution it ships at. netMode plays it networked in this process, with real connections between the worlds: listen_server (the editor\'s world serves and plays, clients - 1 more players join it) or client (clients players join a dedicated server run behind them); the answer waits until every client has joined. separateProcesses puts the other players in processes of their own, which load the level and content from disk: a level never saved or any unsaved map or content package is refused first (UNSAVED_CHANGES with unsavedPackages; save them with manage_level save or control_editor save_all). The editor\'s own Play settings are left as they are.',
    whenToUse: ['A PIE session must be started to test gameplay.', 'The game or its HUD must be seen at a given resolution or aspect: pass windowSize.', 'A trailer or another video must be smooth, its sound in step: pass filmFrameRate, then start_video_capture with audio.', 'Multiplayer must be tested: replication, prediction and corrections need a server and clients.', 'The level must be tried with another game mode, for this Play alone: pass gameMode.'],
    whenNotToUse: ['PIE is already running.', 'Refusals: no PIE world begins (or not every client joins) within the wait (PIE_START_TIMEOUT); the PIE session began but ended before the reply (PIE_NOT_RUNNING); a Play that somebody else started runs, the user\'s own or another caller\'s (PIE_ACTIVE; options.afterPlay true starts one once it has ended); filmFrameRate while a Play without it, or at another rate, runs (PIE_ACTIVE).'],
    inputProps: {
      windowSize: { type: 'string', description: 'Play in a new window whose picture is of this size, "WxH" with 64 to 7680 a side ("1920x1080"), instead of the level viewport (standalone only); a warning gives the size it got where the desktop has no room for it. INVALID_ARGUMENT for any other form.' },
      quality: { type: 'integer', minimum: 0, maximum: 4, description: 'Scalability level of this Play, 0 low to 4 cinematic, for a video or pictures of it; the editor\'s is put back when it ends. Left out: as the editor is set.' },
      gameMode: { type: 'string', description: 'Play with this game mode instead of the level\'s: a Blueprint or class derived from GameModeBase, by its path ("/Game/Blueprints/GM_Arena"). The level is not changed, and need not be opened again with ?game=; the answer\'s gameMode names the one that runs. GAME_MODE_NOT_FOUND starts no Play.' },
      filmFrameRate: { type: 'number', minimum: 10, maximum: 60, description: 'Play for a video of this many pictures a second (30, say): every drawn frame moves the game on by just one picture, and the sound of that time is computed, heard by nobody. start_video_capture then takes each picture and its sound in step, however slowly the editor draws and through level changes too. The engine\'s own on-screen messages stay out of the picture. Standalone only; it ends with the Play.' },
      netMode: { type: 'string', enum: ['standalone', 'listen_server', 'client'], description: 'standalone (default), listen_server or client.' },
      clients: { type: 'number', minimum: 1, maximum: 4, description: 'Players of a networked Play, 1 to 4 (default 2 for listen_server, else 1); a standalone Play has one.' },
      separateProcesses: { type: 'boolean', description: 'With listen_server: every player but the editor\'s runs as a game process of its own and joins over the network (it starts the engine first, so the answer waits up to 180 s). A headless editor (-nullrhi) starts them headless too.' },
    },
    effect: 'write',
    costLatency: 'interactive', costResources: 'medium',
    exampleInput: { action: 'play' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'stop', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    topics: ['stop pie', 'stop game', 'end play', 'exit pie'],
    summary: 'Stop the running PIE session.',
    whenToUse: ['The PIE session must be terminated.'],
    whenNotToUse: ['PIE should only be paused.', 'The user started the Play that runs and did not ask for its end (PIE_ACTIVE).'],
    inputProps: { userAsked: USER_ASKED },
    effect: 'write', behavior: { idempotency: 'idempotent' },
    costLatency: 'interactive',
    exampleInput: { action: 'stop' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'stop_pie', dispatchAction: 'stop',
    editorStates: ANY_EDITOR_STATE,
    domain: D, family: F,
    summary: 'Stop the running PIE session (alias for stop).',
    whenToUse: ['The PIE session must be terminated using the stop_pie alias.'],
    whenNotToUse: ['PIE should only be paused.'],
    inputProps: { userAsked: USER_ASKED },
    effect: 'write', behavior: { idempotency: 'idempotent' },
    costLatency: 'interactive',
    exampleInput: { action: 'stop_pie' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'pause', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    summary: 'Pause the running Play In Editor session, as the toolbar pause does; the reply says alreadyPaused when it was. No session is NO_ACTIVE_SESSION.',
    whenToUse: ['PIE must be paused without stopping.'],
    whenNotToUse: ['PIE is not running or already paused.'],
    inputProps: {},
    effect: 'write', behavior: { idempotency: 'idempotent' },
   
    exampleInput: { action: 'pause' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'resume', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    summary: 'Resume a paused Play In Editor session; wasPaused false says it was not paused and nothing changed. A pause the game holds itself (a pause menu) is lifted too in a Play a call started, and in one the user started is GAME_PAUSED unless unpauseGame is true; a widget that still holds keyboard focus is named in warnings. No session is NO_ACTIVE_SESSION.',
    whenToUse: ['A paused PIE session must resume.', 'The running game paused itself (a title screen or a pause menu) and must run again for a test.'],
    whenNotToUse: ['PIE is not paused.'],
    inputProps: {
      unpauseGame: { type: 'boolean', description: 'Also lift a pause the game holds itself (SetGamePaused from its pause menu or a title screen), as its own unpause does: the default in a Play a call started. Without it, a game that paused itself fails the call with GAME_PAUSED and pausedBy: the editor pause is off, but nothing ticks.' },
    },
    effect: 'write', behavior: { idempotency: 'idempotent' },
   
    exampleInput: { action: 'resume' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'eject', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    summary: 'Eject the player from its pawn in PIE, as the editor\'s Eject button does: the session switches to Simulate in Editor and the view becomes a free camera that set_camera moves and screenshot photographs. Answers once the view has switched.',
    whenToUse: ['The player must detach from the possessed pawn.', 'The view of a running game must be placed for a screenshot: eject, then set_camera.'],
    whenNotToUse: ['PIE is not running (NO_ACTIVE_SESSION).', 'The game must keep playing from the pawn: an ejected player no longer drives it.'],
    inputProps: {},
    effect: 'write',
    outputProps: {
      ejected: { type: 'boolean', description: 'True once the player has left its pawn and the view is a free camera; false (with EJECT_FAILED) when the session did not switch within 5 seconds, which happens when Play In Editor runs in a window of its own instead of a level viewport.' },
      alreadyEjected: { type: 'boolean', description: 'True when the player was already ejected, so nothing changed.' },
      view: { type: 'string', description: 'pie_ejected: the view that set_camera moves and screenshot photographs.' },
      cameraLocation: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Where the free camera starts, {x, y, z}: where the pawn\'s camera was.' },
      cameraRotation: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'How the free camera starts out turned, {pitch, yaw, roll}.' },
    },
    costLatency: 'interactive',
    exampleInput: { action: 'eject' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'possess', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    summary: 'Possess a pawn in PIE: the player controller takes the pawn named by actorName. Without actorName it brings an ejected player back to its own pawn, as the editor\'s Possess button does (the way back from eject). Answers once the player is back in the game.',
    whenToUse: ['The player must take control of a specific pawn.', 'An ejected player must return to the game (no actorName).'],
    whenNotToUse: ['PIE is not running (PIE_NOT_RUNNING).', 'The actor is not a pawn (INVALID_TARGET).'],
    inputProps: { actorName: { type: 'string', description: 'Pawn to possess, in the running game. Omit it to bring an ejected player back to its own pawn.' } },
    effect: 'write',
    outputProps: {
      possessed: { type: 'string', description: 'The pawn the player controller holds after the call, by object name.' },
      returnedFromEject: { type: 'boolean', description: 'True when the player was ejected and is now back in the game.' },
      view: { type: 'string', description: 'pie_game: the game draws through the possessed pawn\'s camera again.' },
    },
    costLatency: 'interactive',
    exampleInput: { action: 'possess', actorName: 'BP_PlayerCharacter' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'get_last_play', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    topics: ['where the user died', 'what the user did in the game', 'last play of the user', 'where was the user when play ended', 'what the user saw last', 'user playtest report'],
    summary: 'What happened in the last Play the user played themselves: each level with the time in it, every place the game put them back from (a death, a pit, a level begun again) with how often, where they had left the ground and what stands near, where they stood still and against what, and at the end where they were and what the camera saw. The place is found from how the player moves, so the game needs to log nothing. Only places are remembered, for the last 8 Plays and until the editor closes: never a key or a button. While their Play still runs it tells what there is so far. A Play a call started is not told, unless the user took it over.',
    whenToUse: [
      'The user has just played and speaks of it: "I died three times there", "look where I stopped", "the second jump is too hard".',
      'Before changing a level the user has tried: where it threw them back most, and where they got no further.',
    ],
    whenNotToUse: [
      'To try a level without the user: control_editor play_through plays it as somebody who does not know it.',
    ],
    inputProps: { play: { type: 'integer', minimum: 1, maximum: 8, description: 'Which of the user\'s Plays, counted back: 1 (default) is the running or last one. INVALID_ARGUMENT beyond those remembered (plays).' } },
    outputProps: {
      plays: { type: 'integer', description: 'How many Plays of the user are remembered, 0 to 8. With 0 nothing else is told.' },
      running: { type: 'boolean', description: 'Whether this Play still runs.' },
      startedUtc: { type: 'string', description: 'When it began (UTC, as the log counts).' },
      seconds: { type: 'number', description: 'How long it lasted. All times are real seconds since it began.' },
      endedSecondsAgo: { type: 'integer', description: 'How long ago it ended.' },
      startedByCall: { type: 'boolean', description: 'True when a call had started it and the user took it over.' },
      levels: ROWS('The levels in the order they were played, each {level (its path), atSeconds, seconds, putBack}. A level begun again after a death is still the same row.'),
      putBacks: ROWS('The places the game put the player back from, the one with the most times first: {times, level, from [x, y, z] (where they ended up, below the level after a fall), leftGround [x, y, z] (where they had last stood, told when that is elsewhere), to [x, y, z], atSeconds, near}. near names up to three Blueprint actors, triggers, invisible walls and hurting volumes around it (after a fall, around the edge), the nearest first, when the level is the one open in the editor. A teleport back to a place they had been counts as well.'),
      stops: ROWS('Where they reached nothing new for 15 seconds or longer: {kind (standing, going_round, put_back, paused, no_pawn), level, where [x, y, z], atSeconds, seconds, wentOn, putBack, against (what they stood against, and whether it draws nothing)}.'),
      path: { type: 'array', items: { type: 'array', items: { type: 'number' } }, description: 'Where they were: [seconds, x, y, z], at most 40 over the whole Play.' },
      end: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Where it ended, or is now: {level, where [x, y, z], near, camera {location, rotation, fov}}. The camera is what the player saw last.' },
      others: ROWS('The other Plays remembered, each {play, level, seconds, putBack, endedSecondsAgo}: pass its play for the rest.'),
      nextCall: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'A picture of what they saw last: it moves the viewport camera there. Told when that level is open and no Play runs.' },
    },
    outputRequired: ['plays'],
    effect: 'read',
    exampleInput: { action: 'get_last_play' },
    exampleOutput: { success: true, message: 'The user played for 214 s, until 35 s ago, last in /Game/Maps/L_Harbor. The game put them back 4 time(s), 3 of them from about the same place, and 1 place(s) held them up for 15 s or longer.', plays: 1, running: false, startedUtc: '2026-12-27T08:11:21.000Z', seconds: 214.3, endedSecondsAgo: 35, levels: [{ level: '/Game/Maps/L_Harbor', atSeconds: 0, seconds: 214.3, putBack: 4 }], putBacks: [{ times: 3, level: '/Game/Maps/L_Harbor', from: [3090, 0, -2610], leftGround: [2950, 0, 90], to: [950, 0, 90], atSeconds: [31.2, 55, 71.9], near: ['BP_Crane2'] }], stops: [{ kind: 'standing', level: '/Game/Maps/L_Harbor', where: [12935, 0, 88], atSeconds: 120.4, seconds: 35.5, wentOn: true, against: 'CTop (Box, which draws nothing) on its +X side' }], path: [[0, 0, 0, 88], [6, 2950, 0, 88]], end: { level: '/Game/Maps/L_Harbor', where: [14020, 0, 88], camera: { location: { x: 14020, y: -900, z: 300 }, rotation: { pitch: -10, yaw: 90, roll: 0 }, fov: 90 } } },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'restart_editor', domain: D, family: F,
    // The name callers invent for it most (scripts/mine-invented-names.mjs).
    aliases: ['system_control.restart_editor'],
    topics: ['restart editor', 'reload editor', 'apply plugin change', 'relaunch editor', 'quit editor', 'close editor', 'close the editor', 'exit editor', 'unsaved packages', 'list unsaved changes', 'list unsaved assets', 'list dirty packages', 'what is unsaved'],
    summary: 'Restart the editor process, relaunching the same project, or close it (relaunch false). validateOnly lists the unsaved packages without doing either.',
    // enable_plugin and several project settings answer "restart the editor
    // for it to take effect", and nothing could: an automated pipeline hit a
    // wall there that only a human could clear.
    whenToUse: ['A plugin was enabled or disabled and the change needs a restart to take effect.',
      'A pipeline needs to know whether a restart is safe right now; pass validateOnly.',
      'A project setting that only applies at startup must be picked up.',
      'The editor is no longer needed and should close (relaunch false).',
      'Which packages have unsaved changes must be known (validateOnly).'],
    whenNotToUse: ['Only a level needs reloading; use open_level.',
      'A PIE session should end; use stop.',
      'A Movie Render Queue render is running: refused with RENDER_IN_PROGRESS until it ends or manage_sequence cancel_render stops it.'],
    inputProps: {
      validateOnly: P.validateOnly, discardUnsaved: P.discardUnsaved, delaySeconds: P.delaySeconds,
      relaunch: { type: 'boolean', description: 'false closes the editor instead of relaunching it (default true). Unsaved packages are refused the same way.' },
    },
    // Unsaved packages are refused rather than silently discarded, because
    // "the editor restarted" reads the same either way. The receipt is sent
    // before the restart fires, so a caller can tell acceptance from a crash.
    outputProps: {
      restarting: { type: 'boolean', description: 'True once the restart has been scheduled; false under validateOnly or when closing.' },
      closing: { type: 'boolean', description: 'True once closing the editor (relaunch false) has been scheduled.' },
      validateOnly: { type: 'boolean', description: 'True when this call only reported what a restart would do.' },
      wouldRestart: { type: 'boolean', description: 'Under validateOnly, whether a real restart would proceed.' },
      renderRunning: { type: 'boolean', description: 'Under validateOnly, whether a Movie Render Queue render is running (a restart is refused until it ends).' },
      unsavedPackages: { type: 'array', items: { type: 'string', description: 'Package path.' }, description: 'Packages with unsaved changes a restart would discard.' },
      unsavedCount: { type: 'integer', description: 'How many packages have unsaved changes.' },
      delaySeconds: { type: 'number', description: 'Seconds the editor waits before relaunching.' },
      scheduled: { type: 'boolean', description: 'Exit was scheduled, not completed. A new edit or render can still cancel it.' },
      pendingDiscardCount: { type: 'integer', description: 'Unsaved packages approved for discard on close. No later edits are included.' },
      projectPath: { type: 'string', description: 'Project the editor relaunches with.' },
    },
    outputRequired: ['restarting'],
    effect: 'destructive', behavior: { idempotency: 'non-idempotent', longRunning: true },
    costLatency: 'long-running', costResources: 'high',
    exampleInput: { action: 'restart_editor', validateOnly: true },
    exampleOutput: { success: true, message: 'Restart would proceed.', restarting: false, validateOnly: true, wouldRestart: true, unsavedCount: 0, delaySeconds: 1 },
  }),
];

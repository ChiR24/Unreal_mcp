/**
 * PIE session lifecycle records: play, stop, stop_pie, pause, resume, eject,
 * possess.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { P } from './properties.js';

const F = 'session';
const D = 'editor';
const USER_ASKED = { type: 'boolean', description: 'true when the user asked for this: ends a Play they started themself too. Without it theirs goes on and the call is refused (PIE_ACTIVE).' } as const;

export const SESSION_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_editor', action: 'play', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    topics: ['play in editor', 'pie', 'start pie', 'start game', 'run game', 'press play', 'simulate', 'multiplayer separate processes'],
    aliases: ['control_editor.start_pie'],
    summary: 'Start Play-In-Editor (PIE) session; answers once the play world has begun play. It plays in the level viewport, or with windowSize in a window of its own at that size (the editor\'s own play settings are left as they were), so the game and its UI are drawn, and pictured by a game_viewport screenshot, at the resolution it ships at. netMode plays it networked in this process, with real connections between the worlds: listen_server (the editor\'s world serves and plays, clients - 1 more players join it) or client (clients players join a dedicated server run behind them); the answer waits until every client has joined. separateProcesses puts the other players in processes of their own, which load the level and content from disk: a level never saved or any unsaved map or content package is refused first (UNSAVED_CHANGES with unsavedPackages; save them with manage_level save or control_editor save_all). The editor\'s own Play settings are left as they are.',
    whenToUse: ['A PIE session must be started to test gameplay.', 'The game or its HUD must be seen at a given resolution or aspect: pass windowSize.', 'A trailer or another video must be smooth, its sound in step: pass filmFrameRate, then start_video_capture with audio.', 'Multiplayer must be tested: replication, prediction and corrections need a server and clients.'],
    whenNotToUse: ['PIE is already running.', 'Refusals: no PIE world begins (or not every client joins) within the wait (PIE_START_TIMEOUT); the PIE session began but ended before the reply (PIE_NOT_RUNNING); a Play that somebody else started runs, the user\'s own or another caller\'s (PIE_ACTIVE; options.afterPlay true starts one once it has ended); filmFrameRate while a Play without it, or at another rate, runs (PIE_ACTIVE).'],
    inputProps: {
      windowSize: { type: 'string', description: 'Play in a new window whose picture is of this size, "WxH" with 64 to 7680 a side ("1920x1080"), instead of the level viewport (standalone only); a warning gives the size it got where the desktop has no room for it. INVALID_ARGUMENT for any other form.' },
      quality: { type: 'integer', minimum: 0, maximum: 4, description: 'Scalability level of this Play, 0 low to 4 cinematic, for a video or pictures of it; the editor\'s is put back when it ends. Left out: as the editor is set.' },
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

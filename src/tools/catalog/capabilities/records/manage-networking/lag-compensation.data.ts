/**
 * Lag compensation, server rollback and client correction records (4 actions), answered by the EngineWireOnline domain pack
 * (plugins/EngineWire/Source/EngineWireOnline/Private/LagComp/): verify_lag_compensation, configure_lag_compensation,
 * test_rollback, test_corrections.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const T = 'manage_networking' as const;
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const STRINGS = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const bool = (description: string): JsonObject => ({ type: 'boolean', description });
const num = (description: string): JsonObject => ({ type: 'number', description });
const MODES = ['default', 'predictive_interpolation', 'resimulation', 'none'];

const SCOPE: Record<string, JsonObject> = {
  paths: STRINGS('Content folders whose Blueprints are checked besides the editor level (default ["/Game"]; [] for the level only).'),
  classPaths: STRINGS('More classes to check, native or Blueprint (/Game/BP_Ball or /Game/BP_Ball.BP_Ball_C).'),
  targetLatencyMs: num('The round trip, in ms, the game must survive: the physics history is judged against it.'),
};

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: rollback and server authority hold (notes may remain).' },
  problems: ROWS('Each problem: check (resimulation_without_prediction, prediction_without_async, history_too_short, client_authoritative_movement, history_not_running, input_hole, input_hole_persists, rewind_past_history, input_check_incomplete), count, text, at (the project settings, or the actors whose network physics settings change their delivery).'),
  notes: ROWS('Worth knowing: prediction_off, pawn_not_resimulated, mixed_physics_modes, history_capture_everywhere, time_discrepancy_off, prediction_unavailable; check, count, text, at.'),
  physicsPrediction: bool('Project Settings > Physics > Physics Prediction is on.'),
  historyCapture: bool('bEnablePhysicsHistoryCapture: history kept on server and clients.'),
  asyncPhysics: bool('Physics ticks async in fixed steps (bTickPhysicsAsync).'),
  fixedStepMs: num('The async physics step, in ms.'),
  maxLatencyMs: num('MaxSupportedLatencyPrediction: the round trip the history is sized for, in ms.'),
  historyFrames: num('Frames of physics history the settings ask for (the engine\'s GetPhysicsHistoryCount).'),
  historyMs: num('The time they span, in ms.'),
  physicsActors: ROWS('Each replicated actor whose root body simulates physics: actor, mode (default, predictive_interpolation, resimulation, none), pawn.'),
  characters: num('Characters checked for movement authority.'),
  rewindRunning: bool('With a game running: its physics keeps a rewind history.'),
  rewindFrames: num('With a game running: the frames that history can rewind (the engine may hold more than asked).'),
  inputDelivery: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With targetLatencyMs, on engines with networked physics (np2): the owning client\'s input delivery model checked under that round trip, jitterMs and lossBurst. The engine scales both inputs per packet and the client\'s buffer after holes, so the check runs at the floor they return to on a quiet network: exhaustive (false when the search could not cover every delivery: unproven says why, and input_check_incomplete is a problem, since an unreached hole is then not proven absent), unproven, states, delayTicksMin, delayTicksMax, bufferTicks (np2.TickOffsetBufferTime, or np2.Resim.DynamicInputBufferScaling.MinBufferTime while the buffer scales), inputsPerPacket (np2.Resim.RedundantInputs + 1, or np2.Resim.DynamicInputReplicationScaling.MinInputs while inputs scale), inputsAtStart, dynamicInputs, dynamicBuffer, lossBurst, inOrder, inputHole, rewindPastHistory, and holeSchedule / pastHistorySchedule: the shortest delivery (tick offset sync, each packet lost or its delay, where the server guessed an input, the correction\'s delay) that leads there. With a hole where scaling can climb, ceiling: the same check with both at their caps (inputsPerPacket, bufferTicks, secondsToMaxInputs, inputHole, holeSchedule); a hole there persists. actors: the same for each actor whose network physics settings component overrides its delivery (actor, overrides).' },
};

const DELIVERY: Record<string, JsonObject> = {
  jitterMs: num('With targetLatencyMs: how far, in ms, a packet\'s one-way delay can stray from half the round trip (default 0).'),
  lossBurst: num('With targetLatencyMs: the most packets in a row the network may lose (default 0).'),
  inOrder: bool('With targetLatencyMs: packets arrive in the order sent (default false: any order, as UDP allows).'),
};

export const LAG_COMPENSATION_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: T, action: 'verify_lag_compensation', domain: 'networking', family: 'audit',
    topics: ['lag compensation check', 'server rollback', 'physics prediction resimulation', 'rewind history latency', 'client authoritative movement', 'network physics rollback', 'speed hack detection', 'input redundancy packet loss', 'input buffer jitter', 'rollback model check'],
    summary: 'Check the project\'s lag compensation and server rollback, changing nothing. Physics Prediction (Project Settings > Physics) keeps client and server on one physics tick and, for actors replicated with Resimulation, a history of physics states to rewind to and resimulate from when the server corrects them; the history spans MaxSupportedLatencyPrediction in fixed async steps. Reads those settings, every replicated physics actor of the editor level and of the Blueprints under paths and classPaths with its physics replication mode, the characters\' movement authority flags and the GameNetworkManager defaults, and with a game running the history its physics keeps. Problems: Resimulation with prediction off, prediction without async physics, a history shorter than targetLatencyMs, a server that trusts client positions or ignores move errors, a running game keeping less history than asked (settings changed after Play started: restart it). With targetLatencyMs, the client\'s input delivery to the server is model checked: every way that round trip, jitterMs and lossBurst can delay or drop its packets is searched exhaustively for the shortest schedule where the server has no input for a tick it simulates (input_hole: it guesses, and the player is corrected and resimulates) or where the correction comes from further back than the client\'s history (rewind_past_history), with the engine\'s redundant inputs, input buffer and history.',
    whenToUse: ['Before shipping multiplayer physics or movement: does rollback cover the latency, and does the server stay the authority.', 'Replicated physics objects rubber-band or ignore corrections.'],
    whenNotToUse: ['Blueprint replication mistakes (audit_replication); character smoothing only (configure_movement_prediction, configure_server_correction); changing the setup (configure_lag_compensation).'],
    inputProps: { ...SCOPE, ...DELIVERY },
    required: [],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', costLatency: 'interactive',
    exampleInput: { action: 'verify_lag_compensation', paths: ['/Game/Physics'], targetLatencyMs: 250, jitterMs: 40, lossBurst: 2 },
    exampleOutput: { success: true, message: 'Lag compensation checked (prediction off, 34 frames of history, 2 replicated physics actors): problems.', verdict: 'problems', problems: [{ check: 'resimulation_without_prediction', count: 1, text: 'Replicated with Resimulation while Physics Prediction is off ...', at: ['BP_Ball_C'] }], physicsPrediction: false, historyFrames: 34 },
  }),
  buildCoreRecord({
    parentTool: T, action: 'configure_lag_compensation', domain: 'networking', family: 'config',
    topics: ['enable physics prediction', 'turn on rollback', 'set physics replication mode resimulation', 'physics history latency', 'server authoritative movement', 'async physics fixed step'],
    summary: 'Set up lag compensation and rollback: Physics Prediction on or off (prediction, default as it is now) with async physics (asyncPhysics, default on with prediction) at fixedStepMs (1 to 100), the history sized for maxLatencyMs (up to 2000) (default the larger of the current and targetLatencyMs), historyCapture when sent; replicationMode on the named actors (level labels) and classPaths Blueprints, or with none named on every replicated physics actor in scope so interacting objects share one; serverAuthority clears client-authoritative movement on the characters in scope and in GameNetworkManager and turns on time discrepancy detection. Settings take on the next Play (allowed during Play, where verify then says the running history differs); Blueprints changed are saved; persist writes the physics settings to DefaultEngine.ini (and GameNetworkManager to DefaultGame.ini). Every refusal comes before anything is written; a save or config write that still fails puts every value back and saves the Blueprints already saved again. The actor and Blueprint changes are one undo step; project settings are not undoable (changed lists their old values). A path-restricted caller may change only actors and Blueprints under its paths and no project settings (PATH_NOT_PERMITTED). Answers with verify_lag_compensation\'s checks, changed [{setting, from, to}], saved (also changedAssets), affectedActors and persisted. PREDICTION_UNAVAILABLE, MODE_UNAVAILABLE, INVALID_ARGUMENT, ACTOR_NOT_FOUND, PATH_NOT_PERMITTED, SAVE_FAILED, PERSIST_FAILED.',
    whenToUse: ['verify_lag_compensation found a problem, or a project starts on networked physics or competitive movement.'],
    whenNotToUse: ['Only checking (verify_lag_compensation); a character\'s smoothing (configure_movement_prediction).'],
    inputProps: {
      prediction: bool('Physics Prediction on or off (default: left as it is).'),
      historyCapture: bool('Keep physics history on server and clients too (only for a custom resimulation).'),
      asyncPhysics: bool('Tick physics async in fixed steps (default on when prediction is on).'),
      fixedStepMs: num('The async physics step, in ms, 1 to 100 (default the current).'),
      maxLatencyMs: num('The round trip the history covers, in ms, up to 2000.'),
      replicationMode: { type: 'string', enum: MODES, description: 'Physics replication mode for the named actors and Blueprints, or every replicated physics actor in scope.' },
      actors: STRINGS('Level actors (by label) to set replicationMode on (Blueprints go in classPaths).'),
      serverAuthority: bool('Make the server the authority over movement (default false).'),
      persist: bool('Also write the settings to the project\'s config (default false).'),
      ...SCOPE,
    },
    required: [],
    outputProps: { ...CHECKS, changed: ROWS('Each setting changed: setting, from, to.'), saved: STRINGS('Blueprints saved.'), changedAssets: STRINGS('The same Blueprints.'), affectedActors: STRINGS('Level actors changed (by label).'), persisted: STRINGS('Settings objects written to config.') },
    outputRequired: ['verdict', 'changed'],
    effect: 'write', costLatency: 'interactive', editorStates: ['edit', 'pie'],
    exampleInput: { action: 'configure_lag_compensation', replicationMode: 'resimulation', targetLatencyMs: 250, serverAuthority: true, persist: true },
    exampleOutput: { success: true, message: 'Lag compensation configured (4 changes; settings take on the next Play): ok.', verdict: 'ok', changed: [{ setting: 'PhysicsPrediction.bEnablePhysicsPrediction', from: 'false', to: 'true' }], persisted: ['PhysicsSettings', 'GameNetworkManager'] },
  }),
  buildCoreRecord({
    parentTool: T, action: 'test_corrections', domain: 'networking', family: 'audit',
    topics: ['client corrections test', 'network lag test', 'lag compensation rewind', 'hit registration under lag', 'client prediction under lag', 'server correction', 'packet loss test', 'net emulation', 'movement corrections', 'separate process client corrections'],
    summary: 'Prove client-side corrections in a networked Play (control_editor play netMode listen_server or client) under simulated lag: the server\'s and every client\'s net driver get latencyMs round trip, jitterMs and lossPercent per direction for the run; each client\'s pawn is driven forward as a player would (drive), so the client predicts while its moves reach the server late; at quietSeconds disturb lands a velocity change on one actor\'s server copy only (a character is launched, a simulating body pushed), which the client did not predict. Corrections are the engine\'s own (p.NetShowCorrections), counted in the client world that received them; each tracked actor (default every client\'s pawn) is matched to its copy in each client by network GUID and compared every frame, and once more after settleSeconds without input. Problems: steady_corrections (a client\'s own pawn corrected more than maxQuietCorrectionsPerSecond in its steady window with nothing disturbing it, judged at the time of the move each corrects: from warmupSeconds, or for a driven pawn a round trip and the server\'s adjustment interval after it reaches full speed, to quietSeconds: prediction disagrees with the server; a correction that follows a frame longer than the server\'s MaxMoveDeltaTime, by about the distance that frame loses, is counted apart as correctionsHitched), disturbance_uncorrected (the server changed a client\'s pawn and the client was never corrected), slow_correction (the first correction came later than the round trip, jitter and the server\'s adjustment interval allow; it can come no sooner than the one-way latency), diverged (a client copy still more than toleranceCm off after settling), view_not_rewindable (an actor a client only shows, such as another player, matches no rewind of the server\'s history within toleranceCm, so a lag-compensated hit check still misses what the shooter saw). For each shown actor it measures lag compensation\'s rewind (Bernier 2001): the delay at which the server\'s recorded path best matches the client\'s view (viewDelayMs), with the error at no rewind and at that rewind. NOT_NETWORKED without a networked Play; TEST_RUNNING while another test_corrections runs; PIE_NOT_RUNNING when Play stops before the run ends (nothing is judged); INVALID_ARGUMENT for a negative toleranceCm or maxQuietCorrectionsPerSecond; the emulation and p.NetShowCorrections are restored after. A client in a process of its own (control_editor play netMode listen_server separateProcesses) is seen from the server only: the server delays what it sends and receives, the corrections are those it sends that player\'s pawn, the pawn is not driven (its own player drives it), and not_settled says the server was still correcting it in the last settleSeconds after the disturbance.',
    whenToUse: ['Multiplayer movement must hold up under lag and loss: does the client predict right, and does a server-side knockback reach it.'],
    whenNotToUse: ['Physics rollback determinism (test_rollback); the settings alone (verify_lag_compensation).'],
    inputProps: {
      actorNames: STRINGS('Server actors to track (default every client\'s pawn).'),
      latencyMs: num('Round trip added, ms (default 150): half on what each side sends.'),
      jitterMs: num('Round-trip jitter, ms (default 0).'),
      lossPercent: num('Packets lost each way, percent (default 0).'),
      seconds: num('Length of the run (default 4).'),
      warmupSeconds: num('First seconds after the lag is switched on, left out of the steady state (default 0.5).'),
      quietSeconds: num('Seconds before the disturbance (default 1.5); before it, from warmupSeconds (a driven pawn: once at full speed and a round trip on), the steady state judged.'),
      settleSeconds: num('Last seconds without input, before the final comparison (default 1).'),
      drive: bool('Drive each client\'s pawn forward until the settle (default true; never for a client in another process).'),
      disturb: { type: 'object', properties: { actor: { type: 'string', description: 'A tracked character or simulating body (default the first tracked).' }, deltaVelocity: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: 'Velocity change [x, y, z], cm/s.' } }, required: ['deltaVelocity'], additionalProperties: false, description: 'A change on the server copy only, at quietSeconds (INVALID_ARGUMENT when actor is not tracked or cannot be pushed).' },
      toleranceCm: num('Largest client vs server distance after settling (default 5).'),
      maxQuietCorrectionsPerSecond: num('Corrections a second still steady (default 0.5).'),
    },
    required: [],
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: the clients predicted right, a server change reached them in time and they converged.' },
      problems: ROWS('Each problem: check (steady_corrections, disturbance_uncorrected, slow_correction, diverged, not_settled, view_not_rewindable), count, text, at.'),
      notes: ROWS('Worth knowing: unmatched (no copy in a client), not_disturbed, not_steady (a driven pawn never reached full speed before quietSeconds), frame_hitch (corrections a frame longer than the server\'s MaxMoveDeltaTime accounts for, kept out of the steady count).'),
      clients: num('Clients, in this process or another.'), remoteClients: num('Clients in processes of their own.'), latencyMs: num('Round trip added.'), jitterMs: num('Jitter added.'), lossPercent: num('Loss each way.'),
      driven: bool('Whether pawns were driven.'), disturbApplied: bool('Whether the disturbance landed.'), disturbed: { type: 'string', description: 'The actor disturbed.' },
      corrections: num('Corrections the clients received.'), serverErrors: num('Corrections the server sent.'),
      tracks: ROWS('Each actor in each client: actor, client, role (autonomous, simulated), disturbed, correctionsWarmup, correctionsQuiet, correctionsAfter, correctionsHitched, correctionsLate (moves after quietSeconds with nothing disturbed), steadyFromS, maxCorrectionCm, firstCorrectionAfterS, lastCorrectionAfterS, remote (a client in another process: no divergence is seen), maxDivergenceCm, finalDivergenceCm; for an actor the client only shows, viewDelayMs (how far a hit check must rewind), viewErrorNowCm, viewErrorRewoundCm, viewTravelCm (how far it moved).'),
      leftOut: { type: 'string', description: 'For a caller held to paths, present when a level outside them is loaded: its actors were not tracked or driven, so the verdict does not cover them.' },
    },
    outputRequired: ['verdict'],
    effect: 'write', costLatency: 'interactive', editorStates: ['pie'],
    exampleInput: { action: 'test_corrections', latencyMs: 200, disturb: { actor: 'BP_Hero_C_0', deltaVelocity: [800, 0, 300] } },
    exampleOutput: { success: true, message: 'Corrections tested (1 clients, 200 ms round trip, 1 tracked): ok.', verdict: 'ok', corrections: 2, serverErrors: 2 },
  }),
  buildCoreRecord({
    parentTool: T, action: 'test_rollback', domain: 'networking', family: 'audit',
    topics: ['rollback sync test', 'server rollback test', 'resimulation determinism', 'rewind history check', 'ggpo synctest', 'physics rollback'],
    summary: 'Prove the running game\'s physics rollback in Play, as GGPO\'s SyncTest does for rollback netcode, on the server\'s (or a standalone) world\'s own solver (no packets or lag are involved: test_corrections covers the network): every simulating replicated body (or actorNames) is recorded at the start of each physics step for frames steps; the engine\'s rewind history (FRewindData) is read back for the same steps and compared; then, on each of syncRounds consecutive steps, the solver is asked to rewind rewindFrames steps as a server correction does (through the game\'s rewind callback, or one of its own when the game has none) and every resimulated step is compared with its latest forward state; a last rewind replays the late input, its resimulated steps compared with the recorded ones. Problems: no_resim (nothing rolled back), history_mismatch (the history is not what the bodies were), resim_diverges (resimulating does not reproduce the same steps: corrections pop), history_short (the history did not reach the step asked), history_unchecked (no recorded step lay inside the history, so it was never compared), late_input_ignored (with lateInput: a velocity change that arrives late, applied to one body at the rewound step of the resimulation only, as a rollback replays a late client input, did not move it by at least half the shift predicted; that body must land where the change carried through each step\'s drag and length puts it, and the other bodies must replay exactly up to the step it moves off its original path by more than toleranceCm, after which it may touch them). Needs physics prediction with history capture and async physics (configure_lag_compensation): REWIND_HISTORY_OFF otherwise; NO_BODIES with nothing simulating; TEST_RUNNING while another test_rollback runs; INVALID_ARGUMENT for a negative toleranceCm; PIE_NOT_RUNNING when Play stops during the test; BODY_REMOVED when a tested body leaves the simulation during it (destroyed, streamed out, its physics recreated, made kinematic). Changes nothing the game keeps when the verdict is ok, except the late input\'s body, which keeps the change.',
    whenToUse: ['Networked physics uses Resimulation: will a server correction roll back to the true past and replay it the same.'],
    whenNotToUse: ['Checking the settings (verify_lag_compensation); character movement (its server check is not a physics rollback).'],
    inputProps: {
      actorNames: STRINGS('Actors to test (default every replicated actor whose root simulates physics).'),
      frames: num('Physics steps to record before the rewind (default 30, 4 to 600).'),
      rewindFrames: num('Steps to roll back (default 8, below frames and within the history).'),
      syncRounds: num('SyncTest rollbacks, one on each of this many consecutive steps (default 16, 0 to 120).'),
      toleranceCm: num('Largest difference, in cm, still the same state (default 0.5).'),
      lateInput: { type: 'object', properties: { actor: { type: 'string', description: 'One of the bodies tested.' }, deltaVelocity: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: 'Velocity change [x, y, z], cm/s.' } }, required: ['actor', 'deltaVelocity'], additionalProperties: false, description: 'A late input replayed in the resimulation: the velocity change lands on actor at the rewound step (INVALID_ARGUMENT when actor is not among the bodies).' },
      timeoutSeconds: num('Time limit (default 20).'),
    },
    required: [],
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: the history holds the true past and resimulating reproduces it.' },
      problems: ROWS('Each problem: check (no_resim, history_mismatch, history_unchecked, resim_diverges, history_short, late_input_ignored), count, text, at.'),
      notes: ROWS('Worth knowing: at_rest (no body moved, so a match proves nothing), late_input_too_small (the late input\'s predicted shift is within toleranceCm, so whether it took cannot be told), timed_out.'),
      bodies: num('Bodies tested.'), framesRecorded: num('Steps recorded.'), rewoundTo: num('The step the solver rewound to.'),
      framesResimulated: num('Steps resimulated.'), historyFramesChecked: num('Recorded steps found in the history.'),
      historyErrorCm: num('Largest history vs recorded difference, cm.'), resimFramesCompared: num('Resimulated steps compared.'),
      resimErrorCm: num('Largest resimulated vs recorded difference, cm.'), syncRounds: num('SyncTest rollbacks made.'), syncStepsCompared: num('Steps they resimulated and compared.'), syncErrorCm: num('Largest SyncTest difference, cm.'), toleranceCm: num('The tolerance used.'),
      travelCm: num('Farthest any body moved over the recorded steps, cm.'),
      leftOut: { type: 'string', description: 'For a caller held to paths, present when a level outside them is loaded: its bodies were not tested, so the verdict does not cover them.' },
      lateInput: { type: 'object', additionalProperties: false, properties: { actor: { type: 'string' }, deltaVCmS: { type: 'array', items: { type: 'number' } }, applied: { type: 'boolean' }, appliedAtFrame: { type: 'number' }, effectCm: { type: 'number', description: 'How far the change moved the body, cm.' }, predictedCm: { type: 'number', description: 'How far it should have, cm.' }, othersComparedBefore: { type: 'number', description: 'The other bodies were compared on the resimulated steps before this one (-1: on all): from there the late body is off its original path and may touch them.' } }, description: 'With lateInput: the change and what it did.' },
    },
    outputRequired: ['verdict'],
    effect: 'write', costLatency: 'interactive', editorStates: ['pie'],
    exampleInput: { action: 'test_rollback', frames: 30, rewindFrames: 8 },
    exampleOutput: { success: true, message: 'Rollback tested (2 bodies, 30 steps, 16 SyncTest rollbacks of 8 steps, then 9 steps resimulated from step 412): ok.', verdict: 'ok', bodies: 2, framesRecorded: 30, framesResimulated: 9, historyErrorCm: 0, resimErrorCm: 0 },
  }),
];

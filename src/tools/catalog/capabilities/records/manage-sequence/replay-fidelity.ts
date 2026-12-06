/**
 * Replay fidelity and photo mode records: verify_replay (record the running Play session, play it back, compare; and
 * the killcam from the killer's eyes), fix_replay_coverage (make the level's moving actors replicate with their
 * movement) and verify_photo_mode (pause the game, see what still moves, sweep the free camera's reach), answered by
 * the EngineWireCinematics domain pack (plugins/EngineWire/Source/EngineWireCinematics/Private/Replay/ and PhotoMode/).
 * A replay holds only what replicates, which is what the first two check and fix.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildRecord } from '../gameplay/helpers.js';

const T = 'manage_sequence';
const F = 'replay_fidelity';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });

export const REPLAY_FIDELITY_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_replay`, action: 'verify_replay', family: F,
    topics: ['check replay', 'replay missing actors', 'killcam check', 'replay fidelity', 'demo recording test', 'actor frozen in replay'],
    summary: 'Record the running Play session for seconds (default 3) while every movable actor (or those in actorNames) is sampled each intervalSeconds, play the recording back in the same session, sample the replay at the same times and compare. Problems: missing_in_replay (an actor that moved is not in the replay: it does not replicate), frozen_in_replay (it moved in Play but stands still in the replay: its movement is not replicated), diverged (further than toleranceCm, default 50, off the path it took in Play; a replay shows each position up to a recorded frame, demo.RecordHz, and a net update late, and that lag is allowed). With killer and victim (actor labels), the killcam check: in the replay\'s last killcamSeconds, the killer\'s eyes (a 90 degree view) must see the victim, in frame and unblocked, at least half the time (killcam_victim_unseen, killcam_actor_missing, killcam_window_short). Notes: resimulated (shown right although its movement is not recorded: the replay runs its own movement again, so a push from play will be missing), choppy (the replay stands still between net updates), nothing_moved. The session is left playing the replay. Refused with PIE_NOT_RUNNING, NOT_FOUND (an actorNames entry is no movable actor), REPLAY_BUSY (a replay already records or plays), INVALID_ARGUMENT, PLAYBACK_FAILED or REPLAY_TIMEOUT; PLAYBACK_UNSAFE_ON_ENGINE on 5.0 in a World Partition level with MassLOD loaded, where playback aborts the editor.',
    whenToUse: ['Replays or killcams should be checked: whether everything that moves is in them, where it was, and whether the killcam shows the kill.'],
    whenNotToUse: ['The level\'s moving actors should be made to replicate (fix_replay_coverage).', 'A replay should only be recorded or played (start_demo_recording, play_demo).'],
    inputProps: {
      actorNames: { type: 'array', maxItems: 512, items: { type: 'string' }, description: 'Only these actors, by label or name (default every movable actor; the killcam pair is always tracked).' },
      seconds: { type: 'number', minimum: 1, maximum: 8, description: 'How long to record (default 3).' },
      intervalSeconds: { type: 'number', minimum: 0.05, maximum: 0.5, description: 'Sampling interval (default 0.1).' },
      toleranceCm: { type: 'number', minimum: 1, description: 'How far a replayed actor may be from where it was (default 50).' },
      killer: STR('The killcam\'s killer (an actor label); with victim.'),
      victim: STR('The killcam\'s victim (an actor label); with killer.'),
      killcamSeconds: { type: 'number', minimum: 0.5, maximum: 600, description: 'The killcam window at the replay\'s end (default the recorded seconds).' },
    },
    required: [],
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
      problems: ROWS('Each problem: check (missing_in_replay, frozen_in_replay, diverged, killcam_actor_missing, killcam_victim_unseen, killcam_window_short), count, text, at (up to 10).'),
      notes: ROWS('Worth knowing: resimulated, choppy, nothing_moved; check, count, text, at.'),
      tracked: NUM('Actors compared: those that moved, and the killcam\'s two.'),
      intervalSeconds: NUM('The sampling interval.'),
      replayName: STR('The recording made (McpReplayProbe_<time>); earlier probes\' recordings are deleted, so only the latest is kept.'),
      samplesPastReplayEnd: NUM('Sample times past the end of a replay that ran shorter than the recording: not compared.'),
      recordedSeconds: NUM('Its length.'),
      rows: ROWS('One per actor: actor, class, replicates, replicatesMovement, inReplay, liveTravelCm, replayTravelCm, maxErrorCm.'),
      killcam: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With killer and victim: killer, victim, seconds, victimSeenShare.' },
    },
    outputRequired: ['verdict'],
    effect: 'write', latency: 'long-running', resources: 'medium', editorStates: ['pie'], behavior: { idempotency: 'non-idempotent', longRunning: true },
    exampleInput: { action: 'verify_replay', seconds: 3, killer: 'BP_Sniper', victim: 'BP_Runner' },
    exampleOutput: { success: true, message: 'Recorded 3.0 s and replayed it: 4 moving actors compared; problems.', verdict: 'problems', problems: [{ check: 'frozen_in_replay', count: 1, text: 'Actors that moved in Play but stand still in the replay: their movement is not recorded.', at: ['Crate (StaticMeshActor): moved 431 cm, 0 cm in the replay; it does not replicate'] }], tracked: 4, replayName: 'McpReplayProbe_1795451038', recordedSeconds: 3.02 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.fix_replay_coverage`, action: 'fix_replay_coverage', family: F,
    topics: ['fix replay missing actors', 'replicate movement', 'make actors replicate', 'replay coverage', 'killcam missing actor fix'],
    summary: 'Find the level\'s actors that will move in Play (a simulating body, a movement component, a pawn) but do not replicate with their movement, the ones verify_replay finds missing or frozen, and (unless apply is false) set them to replicate with their movement; a static mesh actor through its Static Mesh Replicate Movement switch. actorNames limits it to those actors (named ones are set even when nothing makes them move). One row per actor; not_in_replays lists what is left. Refused with NOT_FOUND or PIE_ACTIVE.',
    whenToUse: ['verify_replay found actors missing or frozen in the replay.', 'A level\'s moving actors should all appear in replays and killcams.'],
    whenNotToUse: ['The replay should be checked (verify_replay).'],
    inputProps: {
      actorNames: { type: 'array', items: { type: 'string' }, description: 'Only these actors (default every moving actor of the level).' },
      apply: { type: 'boolean', description: 'Change them (default true); false only lists them.' },
    },
    required: [],
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: every moving actor replicates with its movement.' },
      problems: ROWS('not_in_replays: the actors still left out; check, count, text, at.'),
      found: NUM('Actors found outside replays.'),
      changed: NUM('Actors changed.'),
      rows: ROWS('One per actor: actor, class, moves (why it moves), replicated and replicatedMovement before, replicates and replicatesMovement now.'),
    },
    outputRequired: ['verdict', 'changed'],
    effect: 'write', latency: 'instant', resources: 'low', editorStates: ['edit'], behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'fix_replay_coverage' },
    exampleOutput: { success: true, message: '3 moving actors outside replays; 3 changed; ok.', verdict: 'ok', found: 3, changed: 3, rows: [{ actor: 'Crate', class: 'StaticMeshActor', moves: 'simulates physics', replicated: false, replicatedMovement: false, replicates: true, replicatesMovement: true }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.verify_photo_mode`, action: 'verify_photo_mode', family: 'photo_mode',
    topics: ['photo mode check', 'pause leaks', 'free camera radius', 'photo camera clipping', 'what moves while paused'],
    summary: 'Check the running Play session for a photo mode: pause the game through its game mode (unless it is paused already), watch every movable actor and the world clock for seconds (default 1), then sweep a camera-sized sphere (probeRadiusCm, default 12) from the player\'s view point out in directions (default 64) up to maxRadiusCm (default 500), and lift the pause it made. Problems: moves_while_paused (an actor moved or turned while paused; why: it or a component ticks when paused, or physics), clock_runs_while_paused, camera_starts_inside (the view point is in geometry), cramped_envelope (the radius three quarters of the directions not aimed at the floor reach is under minRadiusCm, default 150; at names what stops them), player_hidden (the player is behind something from most of the envelope). Notes: hud_visible (widgets on screen while paused), player_not_checked, nothing_to_watch. envelope.suggestedRadiusCm is the radius to clamp a free photo camera to. Refused with PIE_NOT_RUNNING, NO_PLAYER, PAUSE_REFUSED (the game mode will not pause), PAUSE_LOST or PHOTO_TIMEOUT.',
    whenToUse: ['A photo mode or pause menu should be checked: whether the world really freezes and how far a free camera can roam around the player.', 'A free camera\'s distance limit should be chosen.'],
    whenNotToUse: ['A replay or killcam should be checked (verify_replay).', 'The gameplay camera behind the player should be checked (manage_character verify_gameplay_camera).'],
    inputProps: {
      seconds: { type: 'number', minimum: 0.25, maximum: 5, description: 'How long to watch the paused world (default 1).' },
      maxRadiusCm: { type: 'number', minimum: 50, maximum: 5000, description: 'How far the free camera may go (default 500).' },
      probeRadiusCm: { type: 'number', minimum: 1, maximum: 100, description: 'The camera\'s collision sphere (default 12).' },
      minRadiusCm: { type: 'number', minimum: 0, maximum: 5000, description: 'The radius below which the envelope is cramped (default 150).' },
      directions: { type: 'integer', minimum: 16, maximum: 256, description: 'Sweep directions, spread evenly over the sphere (default 64).' },
    },
    required: [],
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
      problems: ROWS('Each problem: check (moves_while_paused, clock_runs_while_paused, camera_starts_inside, cramped_envelope, player_hidden), count, text, at (up to 10).'),
      notes: ROWS('Worth knowing: hud_visible, player_not_checked (no pawn, or no room for the camera: playerSeenShare is then left out), nothing_to_watch; check, count, text, at.'),
      watched: NUM('Movable actors watched.'),
      pausedSeconds: NUM('Real seconds watched while paused.'),
      worldSecondsWhilePaused: NUM('Game time that passed meanwhile (0 when the clock stops).'),
      movers: ROWS('One per actor that moved while paused: actor, class, movedCm, turnedDeg, why.'),
      envelope: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'directions, maxRadiusCm, probeRadiusCm, suggestedRadiusCm, freeMinCm, freeMedianCm, playerSeenShare.' },
      pausedByProbe: { type: 'boolean', description: 'True when the probe paused the game (and lifted the pause after); false when it was paused already.' },
    },
    outputRequired: ['verdict'],
    effect: 'write', latency: 'interactive', resources: 'low', editorStates: ['pie'], behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'verify_photo_mode', maxRadiusCm: 800 },
    exampleOutput: { success: true, message: 'Paused 1.0 s and swept the free camera: problems.', verdict: 'problems', problems: [{ check: 'moves_while_paused', count: 1, text: 'Actors that move while the game is paused: a photo shows them mid-motion and they drift between shots.', at: ['Windmill (StaticMeshActor): 0 cm, 38 deg; its Rotator ticks when paused'] }], watched: 12, envelope: { suggestedRadiusCm: 340, playerSeenShare: 0.9 } },
  }),
];

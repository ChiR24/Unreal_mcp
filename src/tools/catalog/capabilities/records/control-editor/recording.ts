/**
 * Demo recording records: start_recording, stop_recording; video capture: start_video_capture, stop_video_capture,
 * video_capture_status.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { P } from './properties.js';

const F = 'recording';
const D = 'editor';

export const RECORDING_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_editor', action: 'start_recording', domain: D, family: F,
    summary: 'Start a replay (demo) recording of the running Play In Editor game with DemoRec, named filename (or name; default Recording_<date and time>) and written by the replay streamer, by default under Saved/Demos. frameRate (1 to 120) sets demo.RecordHz, which stays set for later recordings; durationSeconds stops it after that much game time. NO_ACTIVE_SESSION without a running game, RECORDING_NOT_STARTED when no recorder starts.',
    whenToUse: ['The running game must be recorded as a replay.'],
    whenNotToUse: ['A recording is already in progress.', 'The replay must be played back, sought or used as a killcam: the sequence demo actions (start_demo_recording, play_demo) handle the whole replay.'],
    inputProps: { filename: P.filename, name: P.name, frameRate: P.frameRate, durationSeconds: P.durationSeconds },
    effect: 'write',
    // It records the running game, so it runs while Play runs; outside Play it answers NO_ACTIVE_SESSION / NOT_RECORDING.
    editorStates: ANY_EDITOR_STATE,
    costLatency: 'interactive',
    exampleInput: { action: 'start_recording', filename: 'TestRecording' },
    exampleOutput: { success: true, message: 'Started recording to TestRecording', filename: 'TestRecording' },
    outputProps: { filename: P.filename },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'stop_recording', domain: D, family: F,
    summary: 'Stop the replay recording running in the Play In Editor game (DemoStop), which writes it out. NOT_RECORDING when no game runs or nothing records, which is also what a recording durationSeconds already ended leaves.',
    whenToUse: ['An in-progress replay recording must be stopped.'],
    whenNotToUse: ['No recording is in progress.'],
    inputProps: {},
    effect: 'write',
    // It records the running game, so it runs while Play runs; outside Play it answers NO_ACTIVE_SESSION / NOT_RECORDING.
    editorStates: ANY_EDITOR_STATE,
    costLatency: 'interactive',
    exampleInput: { action: 'stop_recording' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'start_video_capture', domain: D, family: F,
    summary: 'Start recording a real-time video of the running Play In Editor game as the player sees it, widgets included: frames are read from the play window as it is presented (no extra draws), up to frameRate per second (1 to 60, default 30), each stamped with its wall-clock time, and written as JPEG (quality 1 to 100, default 90) to <path or Saved/VideoCaptures>/<filename>/ (system_control read_output_file hands a frame under Saved/VideoCaptures back). clock wall (default) times frames by the wall clock; clock game times them by the play world clock, so a game run on a fixed step (set_fixed_delta_time) on a machine too slow for real time plays back at game speed. audio true also records the game sound from the first frame (AUDIO_UNAVAILABLE when the play world has no audio device) into <filename>.wav and the mp4; in a Play started with filmFrameRate (control_editor play), or an editor with -DeterministicAudio, the capture steps the sound by its own clock, so sound and frames stay in sync on clock game even when the editor runs slower than real time. durationSeconds (0 = until stopped, at most 14400, on that clock) stops it by itself; ending play stops it too. NO_ACTIVE_SESSION without a running game, CAPTURE_FAILED when the play view is not on screen, ALREADY_RECORDING while one runs or encodes, NAME_TAKEN when the frames folder <path>/<filename> is a folder no capture made (it is never emptied).',
    whenToUse: ['A video of the game being played is needed: gameplay footage, a walkthrough of menus and HUD, a bug repro.', 'A trailer: start the Play with filmFrameRate 30 and a windowSize first, and every picture and its sound are there.'],
    whenNotToUse: ['One picture is enough: screenshot with mode game_viewport and includeUI.', 'A replay to scrub or play back in the engine: start_recording.'],
    inputProps: { filename: P.filename, name: P.name, path: P.path, frameRate: P.videoFrameRate, durationSeconds: P.videoDurationSeconds, quality: P.videoQuality, clock: P.videoClock, audio: P.videoAudio, ffmpegPath: P.ffmpegPath },
    effect: 'write',
    editorStates: ANY_EDITOR_STATE,
    costLatency: 'interactive',
    exampleInput: { action: 'start_video_capture', filename: 'Gameplay', frameRate: 30 },
    exampleOutput: { success: true, message: 'Recording the play view at up to 30 fps to /Project/Saved/VideoCaptures/Gameplay', state: 'recording', videoPath: '/Project/Saved/VideoCaptures/Gameplay.mp4' },
    outputProps: { state: P.videoState, clock: P.videoClock, targetFps: P.videoTargetFps, frameDirectory: P.path, videoPath: P.path },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'stop_video_capture', domain: D, family: F,
    summary: 'Stop the running video capture: the frames still in flight are read, an ffconcat list keeps each frame on screen until the next one was drawn (so the video plays at the real pace even when the game drew fewer frames than asked), and when ffmpeg is found (ffmpegPath, or on PATH) an H.264 mp4 encode starts in the background next to the frame folder. Reports frames, seconds, average fps and size; NOT_RECORDING when none runs.',
    whenToUse: ['A video capture started with start_video_capture must end.'],
    whenNotToUse: ['No video capture is running: video_capture_status reports the last one.'],
    inputProps: {},
    effect: 'write',
    editorStates: ANY_EDITOR_STATE,
    costLatency: 'interactive',
    exampleInput: { action: 'stop_video_capture' },
    outputProps: { state: P.videoState, clock: P.videoClock, framesCaptured: P.videoFrames, framesFailed: P.videoFramesFailed, seconds: P.videoSeconds, averageFps: P.videoAverageFps, targetFps: P.videoTargetFps, width: P.videoWidth, height: P.videoHeight, frameDirectory: P.path, videoPath: P.path, encoded: P.videoEncoded, stopReason: P.videoStopReason, encodeError: P.videoEncodeError, nextCall: P.videoNextCall, audioClock: P.videoAudioClock, audioPath: P.videoAudioPath, audioSeconds: P.videoAudioSeconds, audioPeakDb: P.videoAudioPeakDb, audioError: P.videoAudioError, textsCameUp: P.videoTextsCameUp, textsTooShort: P.videoTextsTooShort },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'video_capture_status', domain: D, family: F,
    summary: 'State of the current or last video capture (recording, encoding or stopped) with frames captured and failed, seconds, average and target fps, size, and once encoded the mp4 path (or why it was not encoded). NOT_RECORDING when no capture ran in this editor session.',
    whenToUse: ['Check a running capture, or wait for the mp4 after stop_video_capture.'],
    whenNotToUse: ['No video capture was started.'],
    inputProps: {},
    effect: 'read',
    editorStates: ANY_EDITOR_STATE,
    exampleInput: { action: 'video_capture_status' },
    outputProps: { state: P.videoState, clock: P.videoClock, framesCaptured: P.videoFrames, framesFailed: P.videoFramesFailed, seconds: P.videoSeconds, averageFps: P.videoAverageFps, targetFps: P.videoTargetFps, width: P.videoWidth, height: P.videoHeight, frameDirectory: P.path, videoPath: P.path, encoded: P.videoEncoded, stopReason: P.videoStopReason, encodeError: P.videoEncodeError, nextCall: P.videoNextCall, audioClock: P.videoAudioClock, audioPath: P.videoAudioPath, audioSeconds: P.videoAudioSeconds, audioPeakDb: P.videoAudioPeakDb, audioError: P.videoAudioError, textsCameUp: P.videoTextsCameUp, textsTooShort: P.videoTextsTooShort },
  }),
];

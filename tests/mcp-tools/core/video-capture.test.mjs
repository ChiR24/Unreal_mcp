#!/usr/bin/env node
// control_editor start_video_capture, stop_video_capture and video_capture_status: a video of the running game read
// from the play window as Slate presents it. Outside Play a capture is refused; in Play its frameRate, quality, clock
// and ffmpegPath are checked before anything is written, one capture runs at a time, and stopping it reports why it
// stopped and on which clock. A menu shown by a screen-space widget component holds a text field: widget_click types
// into it (typedText), and a game_viewport screenshot with includeUI reads the play viewport with that widget layer.
// An editor whose play viewport is never presented (-nullrhi, a minimised window) refuses the capture and the
// includeUI screenshot CAPTURE_FAILED, and a play world without an audio device refuses audio AUDIO_UNAVAILABLE:
// those cases are counted skipped there (absentOn), with the cases that read what they would have made.
// (tests/mcp-tools/core/video-capture.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/VideoCapture_${ts}`;
const WBP = `${FOLDER}/WBP_VCForm`;
const BP = `${FOLDER}/BP_VCForm`;
const FORM_ACTOR = `MCP_VCForm_${ts}`;
const VIDEO = `MCP_Video_${ts}`;
const AUDIO_VIDEO = `MCP_VideoAudio_${ts}`;
const R = 'structuredContent.result';
const START = 'ACTION: start_video_capture on the game clock at 10 fps, quality 60';
const START_AUDIO = 'ACTION: start_video_capture with the game sound';

const testCases = [
  // === OUTSIDE PLAY ===
  { scenario: 'ERROR: stop_video_capture with no capture running', toolName: 'control_editor', arguments: { action: 'stop_video_capture' }, expected: 'error|NOT_RECORDING' },
  { scenario: 'ERROR: start_video_capture with no game running', toolName: 'control_editor', arguments: { action: 'start_video_capture', filename: `${VIDEO}_NoPie` }, expected: 'error|NO_ACTIVE_SESSION' },

  // === SETUP === a form widget with a name field, on screen in Play through a widget component on a placed actor.
  { scenario: 'Setup: a form widget', toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', name: 'WBP_VCForm', path: FOLDER, parentClass: 'UserWidget' }, expected: 'success' },
  { scenario: 'Setup: its root canvas', toolName: 'manage_blueprint', arguments: { action: 'add_canvas_panel', widgetPath: WBP, slotName: 'RootCanvas' }, expected: 'success', foldTwin: false },
  { scenario: 'Setup: its name field', toolName: 'manage_blueprint', arguments: { action: 'add_text_input', widgetPath: WBP, slotName: 'NameField', parentSlot: 'RootCanvas', hintText: 'Name', inputType: 'single' }, expected: 'success', foldTwin: false },
  { scenario: 'Setup: an actor that shows the form', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_VCForm', savePath: FOLDER, parentClass: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: on screen through a widget component', toolName: 'manage_blueprint', arguments: { action: 'add_scs_component', blueprintPath: BP, componentClass: 'WidgetComponent', componentName: 'Form', properties: { Space: 'Screen', WidgetClass: `${WBP}.WBP_VCForm_C` } }, expected: 'success' },
  { scenario: 'Setup: the form actor placed', toolName: 'control_actor', arguments: { action: 'spawn_blueprint', blueprintPath: BP, actorName: FORM_ACTOR, location: { x: 0, y: 400, z: 100 } }, expected: 'success', foldTwin: false },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },

  // === TEXT FIELD === a text field takes what a player types, then commits it as Enter does.
  { scenario: 'ERROR: widget_click on a text field without typedText', toolName: 'control_editor', arguments: { action: 'simulate_input', type: 'widget_click', widget: 'NameField' }, expected: { condition: 'error', errorPattern: 'WIDGET_INPUT_FAILED' }, foldTwin: false },
  { scenario: 'ACTION: widget_click types typedText into the text field and commits it', toolName: 'control_editor', arguments: { action: 'simulate_input', type: 'widget_click', widget: 'NameField', typedText: 'Ada Lovelace' }, expected: 'success', foldTwin: false, assertions: [
    { path: `${R}.widgetType`, equals: 'EditableTextBox', label: 'the field the form holds' },
    { path: 'structuredContent.message', includes: 'typed "Ada Lovelace" and committed', label: 'the text typed and committed' },
  ] },

  // === SCREENSHOT WITH THE WIDGET LAYER ===
  { scenario: 'ACTION: control_editor screenshot includeUI reads the play viewport with its widgets', toolName: 'control_editor', arguments: { action: 'screenshot', mode: 'game_viewport', includeUI: true, resolution: '320x180', filename: `MCP_VCUi_${ts}` }, expected: 'success', assertions: [
    { path: `${R}.captureSource`, equals: 'play_viewport_with_widgets', label: 'the widget layer composited, not the scene render target' },
  ] },
  { scenario: 'ACTION: system_control screenshot includeUI reads the play viewport with its widgets', toolName: 'system_control', arguments: { action: 'screenshot', mode: 'game_viewport', includeUI: true, resolution: '320x180', filename: `MCP_VCUiSys_${ts}`, returnBase64: false }, expected: 'success', assertions: [
    { path: `${R}.captureSource`, equals: 'play_viewport_with_widgets', label: 'the widget layer composited' },
  ] },
  { scenario: 'VERIFY: without includeUI the capture is the scene alone', toolName: 'control_editor', arguments: { action: 'screenshot', mode: 'game_viewport', resolution: '320x180', filename: `MCP_VCScene_${ts}` }, expected: 'success', assertions: [
    { path: `${R}.captureSource`, equals: 'scene_render_target', label: 'no widget layer' },
  ] },

  // === VIDEO CAPTURE === each refusal comes before a frame folder is made.
  { scenario: 'ERROR: start_video_capture refuses quality 0', toolName: 'control_editor', arguments: { action: 'start_video_capture', filename: `${VIDEO}_Q`, quality: 0 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: start_video_capture refuses a clock that is neither wall nor game', toolName: 'control_editor', arguments: { action: 'start_video_capture', filename: `${VIDEO}_C`, clock: 'sundial' }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'ERROR: start_video_capture refuses an ffmpegPath that is no file', toolName: 'control_editor', arguments: { action: 'start_video_capture', filename: `${VIDEO}_F`, ffmpegPath: `/nonexistent/ffmpeg_${ts}` }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: start_video_capture refuses an ffmpegPath that is no ffmpeg', toolName: 'control_editor', arguments: { action: 'start_video_capture', filename: `${VIDEO}_S`, ffmpegPath: '/bin/sh' }, expected: 'error|SECURITY_VIOLATION' },
  { scenario: START, toolName: 'control_editor', arguments: { action: 'start_video_capture', filename: VIDEO, frameRate: 10, quality: 60, clock: 'game', durationSeconds: 120 }, expected: 'success', assertions: [
    { path: `${R}.state`, equals: 'recording', label: 'recording' },
    { path: `${R}.clock`, equals: 'game', label: 'on the play world clock' },
    { path: `${R}.targetFps`, equals: 10, label: 'at the frame rate asked' },
    { path: `${R}.frameDirectory`, includes: VIDEO, label: 'frames go to a folder named after it' },
    { path: `${R}.videoPath`, includes: `${VIDEO}.mp4`, label: 'the mp4 beside it' },
  ] },
  { scenario: 'ERROR: a second capture while one runs', toolName: 'control_editor', arguments: { action: 'start_video_capture', filename: `${VIDEO}_Second` }, expected: 'error|ALREADY_RECORDING', dependsOn: START },
  { scenario: 'READ: video_capture_status of the running capture', toolName: 'control_editor', arguments: { action: 'video_capture_status' }, expected: 'success', dependsOn: START, assertions: [
    { path: `${R}.state`, equals: 'recording', label: 'still recording' },
    { path: `${R}.name`, equals: VIDEO, label: 'the capture started' },
    { path: `${R}.clock`, equals: 'game', label: 'on the game clock' },
    { path: `${R}.targetFps`, equals: 10, label: 'at 10 fps' },
  ] },
  { scenario: 'ACTION: stop_video_capture stops it and says why', toolName: 'control_editor', arguments: { action: 'stop_video_capture' }, expected: 'success', dependsOn: START, timeoutMs: 60000, assertions: [
    { path: `${R}.stopReason`, equals: 'stopped', label: 'stopped on request, not by its duration' },
    { path: `${R}.name`, equals: VIDEO, label: 'the capture started' },
    { path: `${R}.clock`, equals: 'game', label: 'on the game clock' },
    { path: `${R}.framesRequested`, gte: 0, label: 'the frames it asked for are counted' },
  ] },
  // Stopping starts the encode when ffmpeg is found; the status reads stopped once it is done.
  { scenario: 'READ: video_capture_status once the capture is done', toolName: 'control_editor', arguments: { action: 'video_capture_status' }, expected: 'success', dependsOn: START, timeoutMs: 180000,
    repeatWhile: { path: `${R}.state`, equals: 'encoding', pollMs: 3000 }, assertions: [
      { path: `${R}.state`, equals: 'stopped', label: 'stopped' },
      { path: `${R}.stopReason`, equals: 'stopped', label: 'and why' },
      { path: `${R}.encoded`, exists: true, label: 'whether the mp4 was written is said' },
    ] },
  { scenario: 'ERROR: stop_video_capture once it is stopped', toolName: 'control_editor', arguments: { action: 'stop_video_capture' }, expected: 'error|NOT_RECORDING', dependsOn: START },
  { scenario: START_AUDIO, toolName: 'control_editor', arguments: { action: 'start_video_capture', filename: AUDIO_VIDEO, frameRate: 5, audio: true }, expected: 'success', dependsOn: START, assertions: [
    { path: `${R}.state`, equals: 'recording', label: 'recording' },
    { path: `${R}.clock`, equals: 'wall', label: 'the wall clock by default' },
    { path: `${R}.audioClock`, exists: true, label: 'the sound is recorded on a clock it names' },
  ] },
  { scenario: 'ACTION: stop_video_capture with the sound', toolName: 'control_editor', arguments: { action: 'stop_video_capture' }, expected: 'success', dependsOn: START_AUDIO, timeoutMs: 60000, assertions: [
    { path: `${R}.name`, equals: AUDIO_VIDEO, label: 'the capture with sound' },
    { path: `${R}.audioClock`, exists: true, label: 'its sound reported' },
  ] },
  { scenario: 'READ: video_capture_status waits out the encode of the sound capture', toolName: 'control_editor', arguments: { action: 'video_capture_status' }, expected: 'success', dependsOn: START_AUDIO, timeoutMs: 180000,
    repeatWhile: { path: `${R}.state`, equals: 'encoding', pollMs: 3000 }, assertions: [
      { path: `${R}.state`, equals: 'stopped', label: 'stopped' },
    ] },

  // === CLEANUP ===
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'ERROR: stop_video_capture after Play ended', toolName: 'control_editor', arguments: { action: 'stop_video_capture' }, expected: 'error|NOT_RECORDING' },
  { scenario: 'Cleanup: delete the form actor', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [FORM_ACTOR] }, expected: 'success|not found' },
];

runToolTests('video-capture', testCases, { folder: FOLDER, absentOn: ['CAPTURE_FAILED', 'AUDIO_UNAVAILABLE'] });

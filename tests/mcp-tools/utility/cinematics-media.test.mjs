#!/usr/bin/env node
/**
 * T5 lane L3 — manage_sequence Media action coverage.
 *
 * Genuine static/integration cases for the eight Media actions:
 *   create_media_player, create_media_source, create_media_texture,
 *   create_media_sound_component, create_media_playlist,
 *   play_media, pause_media, seek_media
 * and their audited optional parameters. Asset dependencies are created with
 * unique, timestamped names and torn down in reverse-dependency order.
 *
 * Expectations follow the grammar: narrow alternatives only (no broad masks).
 * The suite renders its own sample media first (the project starts empty): a
 * short shot as numbered JPG frames and the same shot encoded to a VP9/Opus .webm
 * by the Movie Render Queue's command-line encoder (an ffmpeg on the editor's
 * machine). Electra plays it through its VPx and Opus decoders, which EngineWire
 * turns on with Electra on every platform (on Linux it has no H.264 decoder). Rendering needs a renderer, so the suite runs in the rendering
 * editor (RENDER_SUITES); an editor without one refuses the renders with
 * NO_RENDERER, and every case that plays the rendered media is skipped there.
 */

import { runToolTests } from '../../test-runner.mjs';

const TEST_FOLDER = '/Game/MCPTest/Media';
const TEST_FOLDER_ALIAS = TEST_FOLDER.slice(1); // 'Game/MCPTest/Media'
const ts = Date.now();

// Media asset identities (created under TEST_FOLDER).
const PLAYER_NAME = `MP_Test_${ts}`;
const PLAYER_PATH = `${TEST_FOLDER}/${PLAYER_NAME}`;
const SRC_FILE_NAME = `MS_File_${ts}`;
const SRC_FILE_PATH = `${TEST_FOLDER}/${SRC_FILE_NAME}`;
const SRC_PLAT_NAME = `MS_Platform_${ts}`;
const SRC_PLAT_PATH = `${TEST_FOLDER}/${SRC_PLAT_NAME}`;
const TEX_NAME = `MT_Test_${ts}`;
const TEX_PATH = `${TEST_FOLDER}/${TEX_NAME}`;
const PLAYLIST_NAME = `MPL_Test_${ts}`;
const PLAYLIST_PATH = `${TEST_FOLDER}/${PLAYLIST_NAME}`;
const ACTOR_MEDIA = `MediaActor_${ts}`;

// Representative on-disk media clip for file-backed sources/playback: a 2.5 s VP9 clip the setup renders into the
// project (create_render_job outputFormat video, outputDirectory Saved/Movies, fileNameFormat SampleMedia).
const MEDIA_FILE = 'Saved/Movies/SampleMedia.webm';
// The same shot as numbered JPG frames (create_render_job outputFormat jpg, outputDirectory Saved/Movies/SampleFrames),
// played by the ImgMedia plugin.
const FRAMES_DIR = 'Saved/Movies/SampleFrames';
// The shot both renders take: an empty saved map and a 60-frame, 24 fps sequence.
const CLIP_MAP_NAME = `MCPMediaClipMap_${ts}`;
const CLIP_MAP_PATH = `/Game/Maps/${CLIP_MAP_NAME}`;
const CLIP_SEQ_NAME = `SEQ_MediaClip_${ts}`;
const CLIP_SEQ_PATH = `${TEST_FOLDER}/${CLIP_SEQ_NAME}`;
const FRAMES_JOB = `MRQ_MediaFrames_${ts}`;
const VIDEO_JOB = `MRQ_MediaVideo_${ts}`;
const RENDER_FRAMES = 'Setup: render the sample frames';
const RENDER_VIDEO = 'Setup: render the sample clip';
const CLIP_SHOT = { sequencePath: CLIP_SEQ_PATH, mapPath: CLIP_MAP_PATH, resolution: '320x180', frameRate: 24, startFrame: 0, endFrame: 60 };
// The command-line encoder's ffmpeg (the rendering editor's machine has one at /usr/bin/ffmpeg).
// The settings class by path (not a bracketed raw ini section), so the running editor's settings object takes the value.
const ENCODER_SECTION = '/Script/MovieRenderPipelineCore.MoviePipelineCommandLineEncoderSettings';
const encoder = (key, value, step = 'Setup') => ({ scenario: `${step}: video encoder ${key}=${value || '(none)'}`, toolName: 'system_control', arguments: { action: 'set_project_setting', section: ENCODER_SECTION, key, value }, expected: 'success' });
const SRC_IMG_NAME = `MS_Frames_${ts}`;
const SRC_IMG_PATH = `${TEST_FOLDER}/${SRC_IMG_NAME}`;

const testCases = [
  // === SETUP ===
  {
    scenario: 'Setup: create media test folder',
    toolName: 'manage_asset',
    arguments: { action: 'create_folder', path: TEST_FOLDER },
    expected: 'success|already exists'
  },
  {
    scenario: 'Setup: spawn media host actor',
    toolName: 'control_actor',
    arguments: {
      action: 'spawn',
      classPath: '/Engine/BasicShapes/Cube',
      actorName: ACTOR_MEDIA,
      location: { x: 0, y: 0, z: 100 }
    },
    expected: 'success|already exists'
  },
  {
    scenario: 'Setup: the map the sample media is rendered from',
    toolName: 'manage_level_structure',
    arguments: { action: 'create_level', levelName: CLIP_MAP_NAME, levelPath: 'Game/Maps', bCreateWorldPartition: false, loadAfterCreate: false, save: true },
    expected: 'success'
  },
  {
    scenario: 'Setup: the 2.5 s shot of the sample media',
    toolName: 'manage_sequence',
    arguments: { action: 'create', name: CLIP_SEQ_NAME, path: TEST_FOLDER_ALIAS, frameRate: 24, startFrame: 0, durationFrames: 60 },
    expected: 'success'
  },
  {
    scenario: 'Setup: a render job writing the shot as numbered JPG frames',
    toolName: 'manage_sequence',
    arguments: { action: 'create_render_job', ...CLIP_SHOT, renderJobName: FRAMES_JOB, outputFormat: 'jpg', outputDirectory: `{project_dir}/${FRAMES_DIR}`, fileNameFormat: 'Frame.{frame_number}', settings: { zeroPadFrameNumbers: 4 } },
    expected: 'success'
  },
  {
    scenario: RENDER_FRAMES,
    // One render is enough: a twin through create_render_job would render the shot again.
    foldTwin: false,
    toolName: 'manage_sequence',
    arguments: { action: 'start_render', renderJobName: FRAMES_JOB, onlyJob: true },
    expected: 'success',
    timeoutMs: 900000
  },
  encoder('ExecutablePath', '/usr/bin/ffmpeg'),
  encoder('VideoCodec', 'libvpx-vp9'),
  encoder('AudioCodec', 'libopus'),
  encoder('OutputFileExtension', 'webm'),
  {
    scenario: 'Setup: a render job encoding the shot to SampleMedia.webm',
    toolName: 'manage_sequence',
    arguments: { action: 'create_render_job', ...CLIP_SHOT, renderJobName: VIDEO_JOB, outputFormat: 'video', outputDirectory: '{project_dir}/Saved/Movies', fileNameFormat: 'SampleMedia' },
    expected: 'success'
  },
  {
    scenario: RENDER_VIDEO,
    // One render is enough: a twin through create_render_job would render the shot again.
    foldTwin: false,
    toolName: 'manage_sequence',
    arguments: { action: 'start_render', renderJobName: VIDEO_JOB, onlyJob: true },
    expected: 'success',
    timeoutMs: 900000
  },

  // === CREATE_MEDIA_PLAYER (optional: autoPlay, loop, looping, playOnOpen) ===
  {
    scenario: 'MEDIA: create_media_player',
    toolName: 'manage_sequence',
    arguments: {
      action: 'create_media_player',
      name: PLAYER_NAME,
      path: TEST_FOLDER_ALIAS,
      autoPlay: false,
      playOnOpen: false,
      loop: true,
      looping: false
    },
    expected: 'success|already exists'
  },

  // === CREATE_MEDIA_SOURCE — file (optional: sourceType, mediaPath, precacheFile) ===
  {
    scenario: 'MEDIA: create_media_source file',
    dependsOn: RENDER_VIDEO,
    toolName: 'manage_sequence',
    arguments: {
      action: 'create_media_source',
      name: SRC_FILE_NAME,
      path: TEST_FOLDER_ALIAS,
      sourceType: 'file',
      mediaPath: MEDIA_FILE,
      precacheFile: false
    },
    expected: 'success|already exists'
  },
  // === CREATE_MEDIA_SOURCE — stream (validation: network URLs disabled) ===
  // === CREATE_MEDIA_SOURCE — platform (optional: sourcePath, defaultSourcePath, platformSources) ===
  {
    scenario: 'MEDIA: create_media_source platform',
    dependsOn: RENDER_VIDEO,
    toolName: 'manage_sequence',
    arguments: {
      action: 'create_media_source',
      name: SRC_PLAT_NAME,
      path: TEST_FOLDER_ALIAS,
      sourceType: 'platform',
      defaultSourcePath: SRC_FILE_PATH,
      sourcePath: SRC_FILE_PATH,
      platformSources: { Windows: SRC_FILE_PATH }
    },
    expected: 'success|already exists'
  },

  // === CREATE_MEDIA_TEXTURE (optional: mediaPlayerPath, playerPath, autoClear) ===
  {
    scenario: 'MEDIA: create_media_texture',
    toolName: 'manage_sequence',
    arguments: {
      action: 'create_media_texture',
      name: TEX_NAME,
      path: TEST_FOLDER_ALIAS,
      mediaPlayerPath: PLAYER_PATH,
      playerPath: PLAYER_PATH,
      autoClear: true,
    },
    expected: 'success|already exists'
  },

  // === CREATE_MEDIA_SOUND_COMPONENT (optional: actorName, targetActor, mediaPlayerPath, componentName, activate) ===
  {
    scenario: 'MEDIA: create_media_sound_component',
    toolName: 'manage_sequence',
    arguments: {
      action: 'create_media_sound_component',
      actorName: ACTOR_MEDIA,
      targetActor: ACTOR_MEDIA,
      mediaPlayerPath: PLAYER_PATH,
      componentName: 'MediaSound',
      activate: true,
    },
    expected: 'success|already exists'
  },

  // === CREATE_MEDIA_PLAYLIST — sources (optional: sourcePaths) ===
  {
    scenario: 'MEDIA: create_media_playlist sources',
    dependsOn: RENDER_VIDEO,
    toolName: 'manage_sequence',
    arguments: {
      action: 'create_media_playlist',
      name: PLAYLIST_NAME,
      path: TEST_FOLDER_ALIAS,
      sourcePaths: [SRC_FILE_PATH]
    },
    expected: 'success|already exists'
  },
  // === CREATE_MEDIA_PLAYLIST — url (validation: network URLs disabled) ===
  // === CREATE_MEDIA_PLAYLIST — filePaths (validation: missing file) ===
  {
    scenario: 'MEDIA: create_media_playlist missing file',
    toolName: 'manage_sequence',
    arguments: {
      action: 'create_media_playlist',
      name: `MPL_File_${ts}`,
      path: TEST_FOLDER_ALIAS,
      filePaths: ['Content/Movies/DoesNotExist.mp4']
    },
    expected: 'error|MEDIA_FILE_NOT_FOUND'
  },

  // === PLAY_MEDIA — open source (optional: mediaPlayerPath, mediaSourcePath) ===
  {
    scenario: 'MEDIA: play_media source',
    dependsOn: RENDER_VIDEO,
    toolName: 'manage_sequence',
    arguments: {
      action: 'play_media',
      mediaPlayerPath: PLAYER_PATH,
      mediaSourcePath: SRC_FILE_PATH
    },
    expected: 'success'
  },
  // === PLAY_MEDIA — open playlist index (optional: playlistPath, playlistIndex) ===
  {
    scenario: 'MEDIA: play_media playlist index',
    dependsOn: RENDER_VIDEO,
    toolName: 'manage_sequence',
    arguments: {
      action: 'play_media',
      mediaPlayerPath: PLAYER_PATH,
      playlistPath: PLAYLIST_PATH,
      playlistIndex: 0,
    },
    expected: 'success',
    assertions: [
      { path: 'structuredContent.result.playlistIndex', equals: 0 }
    ]
  },
  // === PLAY_MEDIA — file path (validation: missing file) ===
  {
    scenario: 'MEDIA: play_media missing file',
    toolName: 'manage_sequence',
    arguments: {
      action: 'play_media',
      mediaPlayerPath: PLAYER_PATH,
      filePath: 'Content/Movies/DoesNotExist.mp4'
    },
    expected: 'error|MEDIA_FILE_NOT_FOUND'
  },
  // === PLAY_MEDIA — url (validation: network URLs disabled) ===
  // === PLAY_MEDIA — player only ===
  {
    scenario: 'MEDIA: play_media player only',
    dependsOn: RENDER_VIDEO,
    toolName: 'manage_sequence',
    arguments: {
      action: 'play_media',
      mediaPlayerPath: PLAYER_PATH
    },
    expected: 'success'
  },

  // === PAUSE_MEDIA (optional: mediaPlayerPath) ===
  {
    scenario: 'MEDIA: pause_media',
    dependsOn: RENDER_VIDEO,
    toolName: 'manage_sequence',
    arguments: {
      action: 'pause_media',
      mediaPlayerPath: PLAYER_PATH
    },
    expected: 'success'
  },

  // === SEEK_MEDIA (optional: mediaPlayerPath, timeSeconds, seconds, time) ===
  {
    scenario: 'MEDIA: seek_media',
    dependsOn: RENDER_VIDEO,
    toolName: 'manage_sequence',
    arguments: {
      action: 'seek_media',
      mediaPlayerPath: PLAYER_PATH,
      seekTime: 1,
      timeSeconds: 1,
      seconds: 1,
      time: 1,
    },
    expected: 'success',
    assertions: [
      { path: 'structuredContent.result.timeSeconds', equals: 1, label: 'seek lands inside the 2.5 s sample clip' }
    ]
  },

  // === IMAGE SEQUENCE SOURCE: a folder of frames, opened, paused and sought like a video ===
  {
    scenario: 'MEDIA: create_media_source image_sequence',
    dependsOn: RENDER_FRAMES,
    toolName: 'manage_sequence',
    arguments: { action: 'create_media_source', name: SRC_IMG_NAME, path: TEST_FOLDER_ALIAS, sourceType: 'image_sequence', filePath: `${FRAMES_DIR}/Frame.0001.jpeg` },
    expected: 'success',
    assertions: [{ path: 'structuredContent.result.assetType', equals: 'ImgMediaSource', label: 'an ImgMedia source plays the frames' }]
  },
  {
    scenario: 'MEDIA: create_media_source image_sequence refuses a folder with no frames',
    toolName: 'manage_sequence',
    arguments: { action: 'create_media_source', name: `${SRC_IMG_NAME}_Empty`, path: TEST_FOLDER_ALIAS, sourceType: 'image_sequence', filePath: 'Saved/Movies' },
    expected: 'error|MEDIA_FILE_NOT_FOUND'
  },
  {
    scenario: 'MEDIA: play_media image sequence',
    dependsOn: RENDER_FRAMES,
    toolName: 'manage_sequence',
    arguments: { action: 'play_media', mediaPlayerPath: PLAYER_PATH, mediaSourcePath: SRC_IMG_PATH },
    expected: 'success',
    assertions: [{ path: 'structuredContent.result.openStatus', equals: 'opened', label: 'the frames opened' }]
  },
  {
    scenario: 'MEDIA: pause_media image sequence',
    dependsOn: RENDER_FRAMES,
    toolName: 'manage_sequence',
    arguments: { action: 'pause_media', mediaPlayerPath: PLAYER_PATH },
    expected: 'success',
    assertions: [{ path: 'structuredContent.result.isPaused', equals: true, label: 'playback paused' }]
  },
  {
    scenario: 'MEDIA: seek_media image sequence',
    dependsOn: RENDER_FRAMES,
    toolName: 'manage_sequence',
    arguments: { action: 'seek_media', mediaPlayerPath: PLAYER_PATH, seekTime: 1 },
    expected: 'success',
    assertions: [{ path: 'structuredContent.result.timeSeconds', equals: 1, label: 'seek inside the frames' }]
  },

  // === CLEANUP (reverse dependency order) ===
  {
    scenario: 'Cleanup: remove the sample media render jobs',
    toolName: 'manage_sequence',
    arguments: { action: 'remove_render_job', allJobs: true },
    expected: 'success'
  },
  encoder('ExecutablePath', '', 'Cleanup'),
  {
    scenario: 'Cleanup: delete the sample media shot',
    toolName: 'manage_asset',
    arguments: { action: 'delete', path: CLIP_SEQ_PATH, force: true },
    expected: 'success|not found'
  },
  {
    scenario: 'Cleanup: delete the sample media map',
    toolName: 'manage_asset',
    arguments: { action: 'delete', path: CLIP_MAP_PATH, force: true },
    expected: 'success|not found'
  },
  {
    scenario: 'Cleanup: delete media texture',
    toolName: 'manage_asset',
    arguments: { action: 'delete', path: TEX_PATH, force: true },
    expected: 'success|not found'
  },
  {
    scenario: 'Cleanup: delete media host actor (removes sound component)',
    toolName: 'control_actor',
    arguments: { action: 'delete', actorName: ACTOR_MEDIA },
    expected: 'success|not found'
  },
  {
    scenario: 'Cleanup: delete media playlist',
    toolName: 'manage_asset',
    arguments: { action: 'delete', path: PLAYLIST_PATH, force: true },
    expected: 'success|not found'
  },
  {
    scenario: 'Cleanup: delete platform media source',
    toolName: 'manage_asset',
    arguments: { action: 'delete', path: SRC_PLAT_PATH, force: true },
    expected: 'success|not found'
  },
  {
    scenario: 'Cleanup: delete image sequence media source',
    toolName: 'manage_asset',
    arguments: { action: 'delete', path: SRC_IMG_PATH, force: true },
    expected: 'success|not found'
  },
  {
    scenario: 'Cleanup: delete file media source',
    toolName: 'manage_asset',
    arguments: { action: 'delete', path: SRC_FILE_PATH, force: true },
    expected: 'success|not found'
  },
  {
    scenario: 'Cleanup: delete media player',
    toolName: 'manage_asset',
    arguments: { action: 'delete', path: PLAYER_PATH, force: true },
    expected: 'success|not found'
  },
  {
    scenario: 'Cleanup: delete media test folder',
    toolName: 'manage_asset',
    arguments: { action: 'delete', path: TEST_FOLDER, force: true },
    expected: 'success|not found'
  }
];

// NO_RENDERER: an editor started without a renderer (-nullrhi) renders no sample media; the cases playing it are skipped.
runToolTests('cinematics-media', testCases, { absentOn: ['NO_RENDERER'] });

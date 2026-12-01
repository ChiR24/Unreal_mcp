#!/usr/bin/env node
/**
 * manage_sequence — Movie Render Queue (MRQ) integration + parameter-coverage
 * cases. T5 lane L2.
 *
 * Exercises the 9 MOVIE_RENDER_ACTIONS (create_render_job,
 * configure_output_settings, add_render_pass, configure_anti_aliasing,
 * configure_console_variables, configure_burn_ins, queue_render,
 * start_render, remove_render_job) and every audited optional parameter they consume.
 *
 * These cases are captured statically by the parameter-combination audit
 * (tests/parameter-combination-audit.mjs) and also run live against a
 * connected Unreal Editor + Movie Render Pipeline plugin via `npm test`.
 * They intentionally avoid Media / RecordReplay parameters so they do not
 * mask the L3 / L4 coverage lanes.
 */

import { runToolTests } from '../../test-runner.mjs';

const TEST_FOLDER = '/Game/MCPTest/AuthoringAssets';
const TEST_FOLDER_ALIAS = TEST_FOLDER.slice(1);
const ts = Date.now();

const SEQUENCE_NAME = `SEQ_MovieRender_${ts}`;
const SEQUENCE_PATH = `${TEST_FOLDER}/${SEQUENCE_NAME}`;
const JOB_NAME = `MRQ_Job_${ts}`;
const JOB_NAME_2 = `MRQ_JobB_${ts}`;
const MAP_PATH = '/Game/Maps/MCPMovieRenderMap';
// Render output is confined to the project's Saved folder.
const OUT_DIR = '{project_dir}/Saved/MCPTest/MovieRender';
const MAT_PATH = '/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial';
const EXECUTOR_CLASS = '/Script/MovieRenderPipelineCore.MoviePipelineInProcessExecutor';
const PIE_EXECUTOR_CLASS = '/Script/MovieRenderPipelineEditor.MoviePipelinePIEExecutor';
const BURN_IN_CLASS = '/MovieRenderPipeline/Blueprints/DefaultBurnIn.DefaultBurnIn_C';

const testCases = [
  // === SETUP (realistic dependencies) ===
  { scenario: 'MRQ Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
  { scenario: 'MRQ Setup: create the map the jobs render', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: 'MCPMovieRenderMap', levelPath: 'Game/Maps', bCreateWorldPartition: false, loadAfterCreate: false, save: true }, expected: 'success|already exists' },
  { scenario: 'MRQ Setup: create Level Sequence for render job', toolName: 'manage_sequence', arguments: { action: 'create', name: SEQUENCE_NAME, path: TEST_FOLDER_ALIAS }, expected: 'success|already exists' },

  // === create_render_job ===
  { scenario: 'MRQ: create_render_job', toolName: 'manage_sequence', arguments: { action: 'create_render_job', sequencePath: SEQUENCE_PATH, renderJobName: JOB_NAME }, expected: 'success|already exists' },
  { scenario: 'MRQ: create_render_job optional', toolName: 'manage_sequence', arguments: { action: 'create_render_job', sequencePath: SEQUENCE_PATH, jobName: JOB_NAME_2, renderJobName: JOB_NAME_2, mapPath: MAP_PATH }, expected: 'success|already exists' },
  { scenario: 'MRQ: create_render_job with output settings', toolName: 'manage_sequence', arguments: { action: 'create_render_job', sequencePath: SEQUENCE_PATH, renderJobName: `${JOB_NAME}_Out`, outputDirectory: OUT_DIR, fileNameFormat: 'Frame_{frame_number}', resolution: '1280x720', frameRate: 24, startFrame: 0, endFrame: 1, settings: { handleFrameCount: 0, zeroPadFrameNumbers: 4 } }, expected: 'success' },
  { scenario: 'MRQ: create_render_job with width and height', toolName: 'manage_sequence', arguments: { action: 'create_render_job', sequencePath: SEQUENCE_PATH, renderJobName: `${JOB_NAME}_Size`, width: 640, height: 360 }, expected: 'success' },

  // === configure_output_settings ===
  { scenario: 'MRQ: configure_output_settings', toolName: 'manage_sequence', arguments: { action: 'configure_output_settings', renderJobName: JOB_NAME, outputDirectory: OUT_DIR, fileNameFormat: 'Frame_{frame_number}' }, expected: 'success' },
  { scenario: 'MRQ: configure_output_settings optional', toolName: 'manage_sequence', arguments: { action: 'configure_output_settings', renderJobName: JOB_NAME, width: 1920, height: 1080, settings: { handleFrameCount: 4, zeroPadFrameNumbers: 5 } }, expected: 'success' },
  { scenario: 'MRQ: configure_output_settings audio on', toolName: 'manage_sequence', arguments: { action: 'configure_output_settings', renderJobName: JOB_NAME, audioOutput: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.audioOutput', equals: true, label: 'the job now writes a .wav' }] },
  { scenario: 'MRQ: configure_output_settings plays the level game mode', toolName: 'manage_sequence', arguments: { action: 'configure_output_settings', renderJobName: JOB_NAME, gameModeOverride: 'level' }, expected: 'success', assertions: [{ path: 'structuredContent.result.gameModeOverride', equals: 'level', label: 'gameplay renders with the level\'s own pawn and HUD' }] },
  { scenario: 'MRQ: configure_output_settings refuses a non-game-mode class', toolName: 'manage_sequence', arguments: { action: 'configure_output_settings', renderJobName: JOB_NAME, gameModeOverride: '/Script/Engine.StaticMeshActor' }, expected: 'error|INVALID_GAME_MODE' },
  { scenario: 'MRQ: configure_output_settings audio off', toolName: 'manage_sequence', arguments: { action: 'configure_output_settings', renderJobName: JOB_NAME, audioOutput: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.audioOutput', equals: undefined, label: 'and false takes it off again' }] },

  { scenario: 'MRQ: configure_output_settings writes jpg frames', toolName: 'manage_sequence', arguments: { action: 'configure_output_settings', renderJobName: JOB_NAME, outputFormat: 'jpg' }, expected: 'success', assertions: [{ path: 'structuredContent.result.outputFormats', length: 1, label: 'one frame output' }, { path: 'structuredContent.result.outputFormats.0', equals: 'MoviePipelineImageSequenceOutput_JPG', label: 'jpg replaced the png output' }] },
  { scenario: 'MRQ: configure_output_settings back to png frames', toolName: 'manage_sequence', arguments: { action: 'configure_output_settings', renderJobName: JOB_NAME, outputFormat: 'png' }, expected: 'success', assertions: [{ path: 'structuredContent.result.outputFormats', length: 1, label: 'one frame output again' }, { path: 'structuredContent.result.outputFormats.0', equals: 'MoviePipelineImageSequenceOutput_PNG', label: 'png is back' }] },
  // === add_render_pass ===
  { scenario: 'MRQ: add_render_pass', toolName: 'manage_sequence', arguments: { action: 'add_render_pass', renderJobName: JOB_NAME, renderPass: 'DeferredRendering' }, expected: 'success' },
  { scenario: 'MRQ: add_render_pass optional', toolName: 'manage_sequence', arguments: { action: 'add_render_pass', renderJobName: JOB_NAME, renderPasses: ['DeferredRendering', 'FinalImage'], materialPath: MAT_PATH, includeTranslucentObjects: true }, expected: 'success' },
  { scenario: 'MRQ: add_render_pass ui layer', toolName: 'manage_sequence', arguments: { action: 'add_render_pass', renderJobName: JOB_NAME, renderPass: 'ui', compositeOntoFinalImage: true }, expected: 'success' },

  // === configure_anti_aliasing ===
  { scenario: 'MRQ: configure_anti_aliasing', toolName: 'manage_sequence', arguments: { action: 'configure_anti_aliasing', renderJobName: JOB_NAME, antiAliasingMethod: 'tsr' }, expected: 'success' },
  { scenario: 'MRQ: configure_anti_aliasing optional', toolName: 'manage_sequence', arguments: { action: 'configure_anti_aliasing', renderJobName: JOB_NAME, method: 'spatialtemporal', spatialSampleCount: 8, temporalSampleCount: 16, settings: { spatialSampleCount: 8, temporalSampleCount: 16, antiAliasingMethod: 'tsr', method: 'spatialtemporal' } }, expected: 'success' },

  // === configure_render_camera ===
  { scenario: 'MRQ: configure_render_camera opens the shutter at the frame', toolName: 'manage_sequence', arguments: { action: 'configure_render_camera', renderJobName: JOB_NAME, shutterTiming: 'FrameOpen', overscanPercentage: 0.05 }, expected: 'success', assertions: [{ path: 'structuredContent.result.shutterTiming', equals: 'FrameOpen', label: 'the shutter opens at the frame' }] },
  { scenario: 'MRQ: configure_render_camera renders the camera cut only', toolName: 'manage_sequence', arguments: { action: 'configure_render_camera', renderJobName: JOB_NAME, renderAllCameras: false }, expected: 'success' },
  { scenario: 'MRQ: configure_render_camera refuses an unknown shutter', toolName: 'manage_sequence', arguments: { action: 'configure_render_camera', renderJobName: JOB_NAME, shutterTiming: 'Sideways' }, expected: 'error' },
  { scenario: 'MRQ: cancel_render with nothing rendering', toolName: 'manage_sequence', arguments: { action: 'cancel_render' }, expected: 'error|MRQ_NOT_RENDERING' },

  // === configure_console_variables ===
  { scenario: 'MRQ: configure_console_variables', toolName: 'manage_sequence', arguments: { action: 'configure_console_variables', renderJobName: JOB_NAME, consoleVariables: { r: { MotionBlurQuality: 2 } } }, expected: 'success' },
  { scenario: 'MRQ: configure_console_variables optional', toolName: 'manage_sequence', arguments: { action: 'configure_console_variables', renderJobName: JOB_NAME, consoleVariables: { r: { MotionBlurQuality: 3, DepthOfFieldQuality: 2 } } }, expected: 'success' },
  { scenario: 'MRQ: configure_console_variables refuses one off the allowlist', toolName: 'manage_sequence', arguments: { action: 'configure_console_variables', renderJobName: JOB_NAME, consoleVariables: { r: { Shadow: { Quality: 3 } } } }, expected: 'error|MRQ_CONSOLE_VARIABLE_NOT_ALLOWED' },

  // === configure_burn_ins ===
  { scenario: 'MRQ: configure_burn_ins', toolName: 'manage_sequence', arguments: { action: 'configure_burn_ins', renderJobName: JOB_NAME, burnIn: { enabled: true } }, expected: 'success' },
  { scenario: 'MRQ: configure_burn_ins optional', toolName: 'manage_sequence', arguments: { action: 'configure_burn_ins', renderJobName: JOB_NAME, burnIn: { enabled: true, compositeOntoFinalImage: true, classPath: BURN_IN_CLASS } }, expected: 'success' },

  // === queue_render ===
  { scenario: 'MRQ: queue_render', toolName: 'manage_sequence', arguments: { action: 'queue_render', renderJobName: JOB_NAME }, expected: 'success' },
  { scenario: 'MRQ: queue_render optional', toolName: 'manage_sequence', arguments: { action: 'queue_render', renderJobName: JOB_NAME, renderJobId: `mcp.renderJobId=${JOB_NAME}`, onlyJob: true, useCurrentLevel: true }, expected: 'success' },

  // === start_render ===
  { scenario: 'MRQ: start_render', toolName: 'manage_sequence', arguments: { action: 'start_render', renderJobName: `${JOB_NAME}_Out`, onlyJob: true }, expected: 'success|NO_RENDERER', timeoutMs: 900000 },
  { scenario: 'MRQ: start_render optional', toolName: 'manage_sequence', arguments: { action: 'start_render', renderJobName: `${JOB_NAME}_Out`, jobId: `mcp.renderJobId=${JOB_NAME}_Out`, executorClass: PIE_EXECUTOR_CLASS, useCurrentLevel: false, onlyJob: true, renderTimeoutMs: 600000 }, expected: 'success|NO_RENDERER', timeoutMs: 900000 },
  { scenario: 'MRQ: start_render refuses the in-process executor in the editor', toolName: 'manage_sequence', arguments: { action: 'start_render', renderJobName: `${JOB_NAME}_Out`, executorClass: EXECUTOR_CLASS, onlyJob: true }, expected: 'error|MRQ_EXECUTOR_NEEDS_GAME|NO_RENDERER' },

  // === remove_render_job ===
  { scenario: 'MRQ: remove_render_job by name', toolName: 'manage_sequence', arguments: { action: 'remove_render_job', renderJobName: `${JOB_NAME}_Size` }, expected: 'success', assertions: [{ path: 'structuredContent.result.removedCount', equals: 1, label: 'the named job leaves the queue' }] },
  { scenario: 'MRQ: remove_render_job by id', toolName: 'manage_sequence', arguments: { action: 'remove_render_job', jobId: `mcp.renderJobId=${JOB_NAME}` }, expected: 'success|not found' },
  { scenario: 'MRQ: remove_render_job every job', toolName: 'manage_sequence', arguments: { action: 'remove_render_job', allJobs: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.queueJobCount', equals: 0, label: 'the queue is empty' }] },

  // === CLEANUP ===
  { scenario: 'MRQ Cleanup: delete render sequence', toolName: 'manage_asset', arguments: { action: 'delete', path: SEQUENCE_PATH, force: true }, expected: 'success|not found' },
  { scenario: 'MRQ Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
];

// The allowlisted burn-in is MRQ's own DefaultBurnIn Blueprint, plugin content an engine install can leave out: there
// configure_burn_ins with it is refused BURN_IN_CONTENT_MISSING and the case is skipped.
runToolTests('manage-sequence-movie-render', testCases, { absentOn: ['BURN_IN_CONTENT_MISSING'] });

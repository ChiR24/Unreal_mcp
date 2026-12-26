/**
 * Console/cvar/display records: show_fps, profile, set_quality,
 * execute_command, console_command, set_cvar, set_resolution, set_fullscreen.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';

// What console_command answers in output; the engine's log lines during the command come back the same way under details.log.
const CONSOLE_OUTPUT = {
  type: 'string',
  maxLength: 4096,
  description: 'What the command printed, kept short: the first 30 lines and any Error: or Warning: line after them, at most three lines that open with the same two words, and (+N more lines) where lines were left out; with filter, only the lines that contain it. What the engine logged meanwhile comes back the same way under details.log.',
};
// Shared by both members of the fold (a folded family keeps one description per parameter) and control_editor's
// console_command, which reaches the same handler.
export const CONSOLE_FILTER = {
  type: 'string',
  description: 'Keep only the lines of output and log that contain this text (case ignored), before they are shortened; a last line says how many lines were left out. A busy level prints more than 30 lines of au.DumpActiveSounds: give the sound\'s name to find it.',
} as const;

const GROUP = { parentTool: 'system_control', domain: 'console', family: 'console' } as const;

export const CONSOLE_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    ...GROUP,
    action: 'show_fps',
    summary: 'Toggle the FPS HUD overlay via the stat fps console command.',
    whenToUse: ['The frames-per-second counter should be shown or hidden.'],
    whenNotToUse: ['Detailed per-category stats are needed (use show_stats).'],
    inputProps: { enabled: { type: 'boolean', description: 'Show (true) or hide (false) the FPS overlay.' } },
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    dispatchAction: 'console_command',
    exampleInput: { action: 'show_fps', enabled: true },
  }),
  buildCoreRecord({
    ...GROUP,
    action: 'profile',
    summary: 'Toggle a profiling stat display (CPU, GPU, memory, render/game thread) via console command.',
    whenToUse: ['A specific engine profiling stat overlay must be enabled.'],
    whenNotToUse: ['A structured profiling capture is needed (use start_profiling).'],
    inputProps: {
      profileType: { type: 'string', enum: ['CPU', 'GPU', 'Memory', 'RenderThread', 'GameThread', 'All'], description: 'Profiling domain to display.' },
      enabled: { type: 'boolean', description: 'Enable (true) or disable (false) the display.' },
    },
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    dispatchAction: 'console_command',
    exampleInput: { action: 'profile', profileType: 'GPU' },
  }),
  buildCoreRecord({
    ...GROUP,
    action: 'set_quality',
    summary: 'Set an engine scalability quality CVar (sg.*Quality) for a category and level.',
    whenToUse: ['A scalability quality group must be changed at runtime.'],
    whenNotToUse: ['Full scalability state must be set atomically (use set_scalability).'],
    inputProps: {
      category: { type: 'string', description: 'Scalability category: viewDistance (default), shadow, texture, effects, postProcess, foliage, shading, reflection, globalIllumination or antiAliasing. Another name is refused.' },
      level: { type: 'number', minimum: 0, maximum: 4, description: 'Quality level, 0 (low) to 4 (cinematic).' },
    },
    required: ['level'],
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    dispatchAction: 'console_command',
    exampleInput: { action: 'set_quality', category: 'shadow', level: 3 },
  }),
  buildCoreRecord({
    ...GROUP,
    action: 'execute_command',
    editorStates: ANY_EDITOR_STATE,
    summary: 'Execute a single validated console command string on the engine.',
    whenToUse: ['An arbitrary console command must be run and its result returned.'],
    whenNotToUse: ['A dedicated system_control action exists for the operation.'],
    inputProps: { command: { type: 'string', description: 'The console command string to execute.' }, filter: CONSOLE_FILTER },
    required: ['command'],
    effect: 'write',
    dispatchAction: 'console_command',
    exampleInput: { action: 'execute_command', command: 'stat unit' },
    exampleOutput: { success: true, message: 'Command executed', command: 'stat unit', output: 'Stat: 0.5ms' },
    outputProps: { command: { type: 'string', description: 'The command that was executed.' }, output: CONSOLE_OUTPUT },
    outputRequired: ['command'],
  }),
  buildCoreRecord({
    ...GROUP,
    action: 'console_command',
    editorStates: ANY_EDITOR_STATE,
    summary: 'Execute a validated, non-empty console command (empty input is rejected). A command that runs text of its own as another command (ServerExec, SendToConsole, SetBind) is held to the same rules for that text. A caller held to content paths runs only the display commands (stat, show, viewmode) and reads console variables (a name alone, or with ?); a value after a name sets it, which it may not (PATH_NOT_PERMITTED).',
    topics: ['active sounds', 'live coding', 'compile c++', 'recompile code', 'hot reload'],
    whenToUse: ['A console command must be run with explicit empty-input rejection.', 'The sounds playing right now must be listed (is the music still on, did a loop stop): au.DumpActiveSounds puts each one with its asset, owner and volume in log; filter with a sound\'s name to find one.', 'C++ must be recompiled while the editor runs: LiveCoding.Compile (read_log shows the result; a Live Coding patch is lost when the editor restarts, so a lasting change needs a full build with the editor closed). Not for an app signed in from outside this machine (REMOTE_NOT_PERMITTED).'],
    whenNotToUse: ['The command is empty or whitespace-only.'],
    inputProps: { command: { type: 'string', description: 'The non-empty console command to execute.' }, filter: CONSOLE_FILTER },
    required: ['command'],
    effect: 'write',
    exampleInput: { action: 'console_command', command: 'r.ScreenPercentage 100' },
    exampleOutput: { success: true, message: 'Command executed', command: 'r.ScreenPercentage 100', output: '' },
    outputProps: { command: { type: 'string', description: 'The command that was executed.' }, output: CONSOLE_OUTPUT },
    outputRequired: ['command'],
  }),
  buildCoreRecord({
    ...GROUP,
    action: 'set_cvar',
    topics: ['console variable', 'cvar', 'set console variable', 'engine setting', 'rendering setting'],
    summary: 'Set a console variable value, derived from name/cvar/key/command plus value. A read-only variable (one read at startup, such as r.AllowStaticLighting) is refused with CVAR_READ_ONLY: set its project setting and restart the editor instead. Refused with CVAR_NOT_FOUND when this engine has no console variable of that name (versions add and drop some). A caller held to content paths sets none (PATH_NOT_PERMITTED; without a value it reads one): set_quality, set_resolution and configure_performance change its display.',
    whenToUse: ['A single CVar must be set to a value.'],
    whenNotToUse: ['The target is a scalability group (use set_quality) or a full command (use execute_command).'],
    inputProps: {
      name: { type: 'string', description: 'CVar name (alternatively cvar, key, or command).' },
      cvar: { type: 'string', description: 'Alternate CVar name field.' },
      key: { type: 'string', description: 'Alternate CVar name field.' },
      command: { type: 'string', description: 'Alternate CVar name field (parsed as name + value).' },
      value: { type: 'string', description: 'Value to assign to the CVar.' },
    },
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    dispatchAction: 'console_command',
    exampleInput: { action: 'set_cvar', name: 'r.VSync', value: '1' },
  }),
  buildCoreRecord({
    ...GROUP,
    action: 'set_resolution',
    summary: 'Set the screen resolution via the r.SetRes console command.',
    whenToUse: ['The editor window resolution must be changed.'],
    whenNotToUse: ['Only the render resolution scale is needed (use set_resolution_scale).'],
    inputProps: {
      resolution: { type: 'string', description: 'Resolution as WxH (e.g. 1920x1080).' },
      width: { type: 'number', description: 'Width in pixels.' },
      height: { type: 'number', description: 'Height in pixels.' },
      windowed: { type: 'boolean', description: 'Windowed (true) or fullscreen (false).' },
    },
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    dispatchAction: 'console_command',
    exampleInput: { action: 'set_resolution', width: 1920, height: 1080, windowed: true },
  }),
  buildCoreRecord({
    ...GROUP,
    action: 'set_fullscreen',
    summary: 'Toggle fullscreen mode via r.SetRes or r.FullScreenMode console command.',
    whenToUse: ['The editor must switch between windowed and fullscreen modes.'],
    whenNotToUse: ['A specific resolution is required without mode change (use set_resolution).'],
    inputProps: {
      resolution: { type: 'string', description: 'Resolution as WxH (e.g. 1920x1080).' },
      width: { type: 'number', description: 'Width in pixels.' },
      height: { type: 'number', description: 'Height in pixels.' },
      enabled: { type: 'boolean', description: 'Fullscreen (true) or windowed (false).' },
      windowed: { type: 'boolean', description: 'The inverse of enabled: true for windowed. Refused when it contradicts enabled.' },
    },
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    dispatchAction: 'console_command',
    exampleInput: { action: 'set_fullscreen', enabled: true, width: 1920, height: 1080 },
  }),
];

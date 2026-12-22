/**
 * Command and preferences records: console_command, execute_command,
 * set_preferences.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { CONSOLE_FILTER } from '../system-control/console.js';
import { P } from './properties.js';

const F = 'command';
const D = 'editor';

export const COMMAND_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_editor', action: 'invoke_reflected_function', dispatchAction: 'control_editor',
    domain: D, family: F,
    summary: 'Call one reflected UFunction on a plugin\'s live object, marshalling arguments through the function\'s own property chain. No signature is hardcoded: whatever describe_reflected_api reports for the installed build is what this accepts, so an integration stays correct across plugin updates instead of silently passing a stale parameter list. Return and out parameters come back in `outputs`. Refuses when only the class default object exists, because invoking on the CDO mutates shared defaults and never reaches the running instance, and refuses a console (exec) function (CONSOLE_FUNCTION): run that with system_control console_command. This is arbitrary in-process invocation — it can reach any reflected function on any resolvable object — so it demands elevated consent.',
    whenToUse: [
      'A plugin exposes the needed operation only as a UFUNCTION and no native capability covers it.',
      'describe_reflected_api confirmed the function and its current parameters.',
    ],
    whenNotToUse: [
      'A native capability already covers the operation — prefer it; a reflected call carries none of the safety wrappers, undo transactions, or path validation the domain handlers apply.',
      'The signature has not been confirmed against the installed build.',
    ],
    inputProps: {
      className: { type: 'string', description: 'Reflected class name, for example "FabBrowserApi".' },
      functionName: { type: 'string', description: 'Function name exactly as reported by describe_reflected_api.' },
      arguments: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Argument values keyed by parameter name. Converted per-property, so structs and arrays are accepted in their JSON form. Omitted parameters keep their zero-initialised default and are listed in unsetParameters.' },
    },
    outputProps: {
      className: { type: 'string', description: 'Class acted on.' },
      functionName: { type: 'string', description: 'Function invoked.' },
      resolvedObject: { type: 'string', description: 'Path name of the object the call was made on.' },
      outputs: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Return value and out parameters, keyed by parameter name.' },
      unsetParameters: { type: 'array', items: { type: 'string' }, description: 'Parameters left at their default because no argument was supplied.' },
    },
    required: ['className', 'functionName'],
    effect: 'destructive',
    policyOverride: { consent: 'elevated' },
    costLatency: 'interactive',
    exampleInput: { action: 'invoke_reflected_function', className: 'FabBrowserApi', functionName: 'GetAuthToken' },
    exampleOutput: { success: true, functionName: 'GetAuthToken' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'describe_reflected_api', dispatchAction: 'control_editor',
    domain: D, family: F,
    topics: ['class functions', 'function parameters', 'plugin surface'],
    summary: 'List a class\'s reflected functions (a plugin\'s live bridge object such as FabBrowserApi, or any engine class): each with its parameters, C++ types and return or out flags, read from the installed build; filter narrows by function name.',
    whenToUse: [
      'An integration must discover what a plugin currently exposes, rather than assume a signature recorded earlier.',
      'A plugin API appears to have changed and the live surface needs checking.',
    ],
    whenNotToUse: [
      'The class is a plain C++ type with no UCLASS reflection — nothing is discoverable.',
      'A native capability already covers the operation.',
    ],
    inputProps: {
      className: { type: 'string', description: 'Reflected class, either bare ("FabBrowserApi", "DirectionalLightComponent") or as a full path ("/Script/Engine.DirectionalLightComponent"). The live instance is preferred; the class default object is the fallback when no instance exists yet.' },
      // Every other class-taking capability publishes `classPath`; refusing it
      // here cost a round trip for no reason.
      classPath: { type: 'string', description: 'Alias for className, the spelling the rest of the catalog uses.' },
      filter: { type: 'string', description: 'Case-sensitive substring matched against function names.' },
    },
    outputProps: {
      className: { type: 'string', description: 'Class that was resolved.' },
      resolvedObject: { type: 'string', description: 'Path name of the object the surface was read from.' },
      isDefaultObject: { type: 'boolean', description: 'True when only the CDO existed, which usually means the owning window has never been opened.' },
      functions: {
        type: 'array',
        description: 'Reflected functions, name-sorted.',
        items: {
          type: 'object',
          additionalProperties: false,
          properties: {
            name: { type: 'string', description: 'Function name as reflected.' },
            parameterCount: { type: 'number', description: 'Declared parameters, including the return value.' },
            isConsoleFunction: { type: 'boolean', description: 'True for a console (exec) function, which invoke_reflected_function refuses (CONSOLE_FUNCTION): run it with system_control console_command.' },
            parameters: {
              type: 'array',
              description: 'Parameters in declaration order.',
              items: {
                type: 'object',
                additionalProperties: false,
                properties: {
                  name: { type: 'string', description: 'Parameter name.' },
                  cppType: { type: 'string', description: 'Reflected C++ type, for example FString.' },
                  isReturn: { type: 'boolean', description: 'True for the return value.' },
                  isOut: { type: 'boolean', description: 'True for an out parameter that is not the return value.' },
                },
              },
            },
          },
        },
      },
      functionCount: { type: 'number', description: 'Functions returned.' },
    },
    required: [],
    requiredOneOf: ['className', 'classPath'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'describe_reflected_api', className: 'FabBrowserApi' },
    exampleOutput: { success: true, functionCount: 14 },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'list_editor_toolsets', dispatchAction: 'control_editor',
    domain: D, family: F,
    topics: ['epic toolsets', 'toolset registry', 'epic mcp tools', 'state tree', 'control rig', 'pcg', 'gameplay abilities', 'niagara toolset', 'mvvm'],
    summary: 'List the tools of Epic\'s editor toolsets (the Toolset Registry that ships with Unreal Engine 5.8: StateTree, PCG, GAS, Niagara, UMG, MVVM, physics and more, as their plugins are enabled), each with a description and an effect (read, write, destructive): the access mode its registry states (UE 5.9: execute reads as destructive), else judged from its name; query narrows them, and toolName returns one tool\'s input schema for call_editor_tool. Part of the Epic MCP integration, off until the user turns on Use Epic\'s Unreal MCP (or starts the editor with ENGINEWIRE_EPIC_MCP=1).',
    whenToUse: [
      'No native capability covers the work and Epic ships a toolset for it on Unreal Engine 5.8.',
      'The input schema of an Epic toolset tool is needed before call_editor_tool.',
    ],
    whenNotToUse: [
      'A native capability already covers the operation: prefer it, it carries this plugin\'s path checks, undo steps and receipts.',
      'The editor runs an engine before 5.8 (the registry does not exist there; the call answers EDITOR_TOOLSETS_UNAVAILABLE).',
    ],
    inputProps: {
      query: { type: 'string', description: 'Words that must all appear in a tool\'s name or description (any case), e.g. "state tree add".' },
      toolset: { type: 'string', description: 'List only the tools of this toolset, by the name the toolsets list shows.' },
      toolName: { type: 'string', description: 'Full name of one tool, Toolset.Tool: returns its schema (description, inputSchema) and effect instead of the list; a toolset\'s own name lists that toolset\'s tools, as toolset does.' },
      limit: { type: 'integer', minimum: 1, maximum: 200, description: 'Most tools listed (default 50); matchedTools and hasMore tell what was left out.' },
    },
    outputProps: {
      toolsets: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, 'x-unreal-reflection-boundary': true, description: 'Every registered toolset: name, description, toolCount.' },
      tools: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, 'x-unreal-reflection-boundary': true, description: 'Matching tools: name (Toolset.Tool), description, effect (read, write or destructive; blocked for a tool that would run scripts or console code, which is never called).' },
      matchedTools: { type: 'integer', description: 'Tools that matched, before limit.' },
      hasMore: { type: 'boolean', description: 'True when more tools matched than were listed.' },
      tool: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With toolName: that tool\'s schema as Epic publishes it (name, description, inputSchema) plus effect.' },
    },
    required: [],
    effect: 'read',
    plugins: ['ToolsetRegistry'],
    switches: ['EpicMcp'],
    costLatency: 'interactive',
    exampleInput: { action: 'list_editor_toolsets', query: 'selected actors' },
    exampleOutput: { success: true, matchedTools: 1 },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'epic_mcp_status', dispatchAction: 'control_editor',
    domain: D, family: F,
    topics: ['epic mcp server', 'unreal mcp plugin', 'model context protocol plugin', 'epic mcp port', 'both mcp servers'],
    summary: 'Report Epic\'s own MCP server (the Unreal MCP plugin, ModelContextProtocol, Experimental from Unreal Engine 5.8) beside EngineWire: whether the plugin and its Toolset Registry are installed and on, whether the server is started and listening, its port, URL path, start and tool-search settings, whether its port collides with one EngineWire listens on, whether EngineWire\'s own toolset is registered for it (under the Scoped Tokens profile set as EngineWire Toolset Profile, and why not when it is not), and whether EngineWire\'s Epic MCP integration is on (Use Epic\'s Unreal MCP, off by default, or ENGINEWIRE_EPIC_MCP in the editor\'s environment) and which of the two decided.',
    whenToUse: [
      'A client is to be pointed at Epic\'s MCP server too, or the user asks whether it runs and where.',
      'An MCP server fails to start on its port and the other server may hold it.',
      'Epic\'s server should reach EngineWire through the EngineWire toolset and that is to be checked.',
    ],
    whenNotToUse: ['The tools of Epic\'s toolsets are wanted: use list_editor_toolsets.'],
    inputProps: {},
    outputProps: {
      epicMcpPlugin: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The ModelContextProtocol plugin: plugin, installed (in this engine), enabled (in this project).' },
      toolsetRegistryPlugin: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The ToolsetRegistry plugin: plugin, installed, enabled.' },
      engineWirePort: { type: 'integer', description: 'The port EngineWire\'s own /mcp listens on; 0 when it is not listening.' },
      epicMcpServer: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With the plugin on: started (Epic\'s server was started), listening (started, and its port not held by an EngineWire listener, which would leave it unbound), port (0 when not started), configuredPort (-ModelContextProtocolPort= else its preference), urlPath, url, autoStart, toolSearch.' },
      portConflict: { type: 'boolean', description: 'True when Epic\'s server listens on, or is set to start on, a port EngineWire uses (its /mcp or a WebSocket port).' },
      integration: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'EngineWire\'s Epic MCP integration: enabled (Epic\'s toolsets in EngineWire\'s catalog and EngineWire\'s toolset in Epic\'s registry), source (setting or environment), setting (bEnableEpicMcp) and environmentVariable (ENGINEWIRE_EPIC_MCP).' },
      engineWireToolset: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'EngineWire\'s toolset in the Toolset Registry: name, registered, profile, and reason when it is not registered.' },
    },
    required: [],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'epic_mcp_status' },
    exampleOutput: { success: true, portConflict: false, epicMcpServer: { started: true, listening: true, port: 8000, urlPath: '/mcp', url: 'http://127.0.0.1:8000/mcp' } },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'call_editor_tool', dispatchAction: 'control_editor',
    domain: D, family: F,
    topics: ['run epic tool', 'epic toolset call', 'toolset registry'],
    summary: 'Run one tool of Epic\'s editor toolsets (Unreal Engine 5.8 Toolset Registry) with a JSON input matching the inputSchema list_editor_toolsets returned, and answer with its output once it finishes. A tool whose registry marks it execute (UE 5.9), or, where the registry states no access mode, whose name starts with a destructive verb (Delete, Remove, Destroy, Clear, Reset ...), is refused with DESTRUCTIVE_EDITOR_TOOL: run it with call_editor_tool_destructive. A tool that would run scripts or console code, and every ConfigSettingsToolset tool (it reaches this plugin\'s own settings; use system_control project settings), is never called (EDITOR_TOOL_BLOCKED).',
    whenToUse: ['list_editor_toolsets found an Epic tool for work no native capability covers.'],
    whenNotToUse: [
      'A native capability covers the operation: prefer it.',
      'The tool deletes or resets something: use call_editor_tool_destructive.',
    ],
    inputProps: {
      toolName: { type: 'string', description: 'Full tool name exactly as list_editor_toolsets lists it: the toolset, then the tool, e.g. EditorToolset.EditorAppToolset.GetSelectedActors.' },
      input: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The tool\'s arguments, shaped by the inputSchema list_editor_toolsets returned for toolName. Omit for a tool without arguments.' },
    },
    outputProps: {
      toolName: { type: 'string', description: 'Tool that ran.' },
      effect: { type: 'string', description: 'read or write: the access mode the registry states, else as judged from the tool\'s name.' },
      output: { 'x-unreal-reflection-boundary': true, description: 'The tool\'s own result: its JSON output parsed, or the raw text when it is not JSON.' },
    },
    required: ['toolName'],
    effect: 'write',
    plugins: ['ToolsetRegistry'],
    switches: ['EpicMcp'],
    costLatency: 'interactive',
    exampleInput: { action: 'call_editor_tool', toolName: 'EditorToolset.EditorAppToolset.GetSelectedActors' },
    exampleOutput: { success: true, toolName: 'EditorToolset.EditorAppToolset.GetSelectedActors' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'call_editor_tool_destructive', dispatchAction: 'control_editor',
    domain: D, family: F,
    topics: ['delete with epic tool', 'remove with epic toolset'],
    summary: 'Run one tool of Epic\'s editor toolsets that deletes or resets editor state (its registry marks it execute, UE 5.9, or its name starts with Delete, Remove, Destroy, Clear, Reset or a similar verb), under the destructive scope and elevated consent; any other tool runs here too. A tool that would run scripts or console code is never called.',
    whenToUse: ['call_editor_tool refused a tool with DESTRUCTIVE_EDITOR_TOOL and the deletion is intended.'],
    whenNotToUse: ['The tool only reads or adds: use call_editor_tool, which needs no consent.'],
    inputProps: {
      toolName: { type: 'string', description: 'Full tool name exactly as list_editor_toolsets lists it: the toolset, then the tool, e.g. EditorToolset.EditorAppToolset.GetSelectedActors.' },
      input: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The tool\'s arguments, shaped by the inputSchema list_editor_toolsets returned for toolName.' },
    },
    outputProps: {
      toolName: { type: 'string', description: 'Tool that ran.' },
      effect: { type: 'string', description: 'destructive, read or write: the access mode the registry states, else as judged from the tool\'s name.' },
      output: { 'x-unreal-reflection-boundary': true, description: 'The tool\'s own result: its JSON output parsed, or the raw text when it is not JSON.' },
    },
    required: ['toolName'],
    effect: 'destructive',
    policyOverride: { consent: 'elevated' },
    plugins: ['ToolsetRegistry'],
    switches: ['EpicMcp'],
    costLatency: 'interactive',
    exampleInput: { action: 'call_editor_tool_destructive', toolName: 'GameplayTagsToolset.GameplayTagsToolset.RemoveTag', input: { TagName: 'Character.State.Dead' } },
    exampleOutput: { success: true, toolName: 'GameplayTagsToolset.GameplayTagsToolset.RemoveTag' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'open_editor_tab', dispatchAction: 'control_editor',
    editorStates: ANY_EDITOR_STATE,
    domain: D, family: F,
    summary: 'Open a registered editor tab by id: a tab the level editor docks (the Output Log) goes back to its place there, any other opens through the global tab manager, as the Window menu does. Content-source plugins register their windows globally — Bridge as "BridgeTab" — so this reaches them without depending on either plugin. Fab registers no fixed id (it numbers each tab Fab1, Fab2, ...), so tabId "Fab" opens a new Fab tab through the Fab browser API (UE 5.8+). This is also the correct way to authenticate against those services: each owns its own sign-in and persists its own session, so opening its window lets it log in on its own terms rather than reimplementing a login. An editor that does not render (-nullrhi) on an engine before 5.8 refuses it with NO_RENDERER, as a tab may open in a window of its own and closing an editor window there ends the editor.',
    whenToUse: [
      'A Quixel/Fab capability reported NOT_AUTHENTICATED and the owning window must be opened so the user can sign in.',
      'An editor panel registered by a plugin needs to be brought up.',
    ],
    whenNotToUse: ['An asset editor should be opened for a specific asset (use open_asset).'],
    inputProps: {
      tabId: { type: 'string', description: 'The tab id, exact (the id the editor registered the tab under, not its title). To open: a registered nomad tab such as "BridgeTab" (Quixel Bridge); "Fab" opens a new Fab tab. To close: an open tab such as "MessageLog" or "OutputLog".' },
    },
    outputProps: {
      tabId: { type: 'string', description: 'Tab id acted on.' },
      opened: { type: 'boolean', description: 'True when the tab manager returned a live tab.' },
    },
    required: ['tabId'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'open_editor_tab', tabId: 'BridgeTab' },
    exampleOutput: { success: true, opened: true },
  }),
  // A Message Log window floated once stayed in the editor's saved layout and came back over the viewport at every
  // start; a tab could be opened by id but not closed again.
  buildCoreRecord({
    // Not close_editor_tab: its action words "close editor" took "close the editor" from restart_editor.
    parentTool: 'control_editor', action: 'close_tab', dispatchAction: 'control_editor',
    editorStates: ANY_EDITOR_STATE,
    domain: D, family: F,
    topics: ['close tab', 'close message log', 'close the output log', 'close floating window'],
    summary: 'Close an open editor tab by id (MessageLog, OutputLog, BridgeTab and the like), as its own close button does: a floating tab or one the level editor docked (a tab inside an asset editor is not reached). A floating window left holding no tab closes with it, so the editor\'s saved layout stops reopening it at the next start. TAB_NOT_OPEN when no open tab has that id; TAB_CLOSE_REFUSED when the tab keeps itself open (unsaved work or a locked tab).',
    whenToUse: ['A floating editor window (a Message Log or an Output Log) sits over the viewport or comes back at every editor start.', 'A tab opened with open_tab is no longer needed.'],
    whenNotToUse: ['Every editor open on an asset should close (use close_asset).'],
    inputProps: {
      tabId: { type: 'string', description: 'The open tab\'s id, exact: "MessageLog", "OutputLog" and the like (the id the editor registered the tab under, not its title).' },
    },
    outputProps: {
      tabId: { type: 'string', description: 'Tab id acted on.' },
      closed: { type: 'boolean', description: 'True when the tab closed.' },
    },
    required: ['tabId'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'close_tab', tabId: 'MessageLog' },
    exampleOutput: { success: true, tabId: 'MessageLog', closed: true },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'console_command', dispatchAction: 'console_command',
    editorStates: ANY_EDITOR_STATE,
    domain: D, family: F,
    topics: ['console command', 'exec command', 'run command', 'stat fps', 'cheat command', 'type a cheat code'],
    summary: 'Execute an Unreal console command via cross-parent dispatch to the console_command bridge action.',
    whenToUse: ['A console command must be run from the editor context.'],
    whenNotToUse: ['A dedicated action exists for the operation.'],
    inputProps: { command: P.command, filter: CONSOLE_FILTER },
    required: ['command'],
    effect: 'write',

    exampleInput: { action: 'console_command', command: 'r.SetRes 1920x1080' },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'restore_editor_window', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    summary: 'Restore or minimize the main editor window without giving it focus. Restoring also stops the editor throttling itself '
      + 'while in the background (a minimized editor paints no widget, and a Play In Editor the user started runs at about 3 fps there, which makes every timed test lie); '
      + 'minimize puts the window away and turns the throttle back on, so an editor kept out of the way costs the machine next to nothing. '
      + 'A window that stays on screen (no desktop window under -RenderOffScreen, or a window system that will not minimize it without focus) is refused with WINDOW_NOT_MINIMIZED.',
    whenToUse: [
      'A Play In Editor the user started crawls (about 3 fps) because the editor window is minimized or in the background; one a call started runs at full speed there (UE 5.1 and later).',
      'Menus, a HUD or widget animations must be seen or timed in Play: a minimized editor paints and ticks no widget.',
      'The editor should stay out of the way while automation runs that needs no frames on screen: minimize it, and restore it for a timed run.',
    ],
    whenNotToUse: ['A screenshot or a sample_motion run is all that needs the window on screen (each restores a minimized editor by itself and minimizes it again afterwards).'],
    inputProps: {
      minimize: { type: 'boolean', description: 'Minimize the main editor window instead of restoring it, without taking focus, and turn Use Less CPU when in Background back on (saved). unthrottle is ignored. Default false.' },
      unthrottle: { type: 'boolean', description: 'Also turn off Use Less CPU when in Background (EditorPerformanceSettings.bThrottleCPUWhenNotForeground) for this editor session; it is not saved, so the next launch throttles again. Default true; ignored with minimize.' },
    },
    outputProps: {
      wasMinimized: { type: 'boolean', description: 'Whether the main window was minimized before the call.' },
      minimized: { type: 'boolean', description: 'Whether the window is minimized after the call, read back from the native window.' },
      restored: { type: 'boolean', description: 'Whether the window is on screen after the call.' },
      throttleOff: { type: 'boolean', description: 'Whether background CPU throttling is off after the call.' },
    },
    required: [],
    effect: 'write', behavior: { idempotency: 'idempotent' },
   
    exampleInput: { action: 'restore_editor_window', unthrottle: true },
    exampleOutput: { success: true, wasMinimized: true, restored: true, throttleOff: true },
  }),
  buildCoreRecord({
    parentTool: 'control_editor', action: 'set_preferences', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    summary: 'Set editor preferences, preferences {name: value} in a category: a key naming a console variable is set as the console sets it and read back; any other is a property of the category\'s settings class (EditorPerformanceSettings, LevelEditorPlaySettings, LevelEditorViewportSettings and the like, the U prefix and Settings suffix optional), written through the property\'s own text import, saved to the settings ini and applied at once; LevelEditor RealtimeAudio mutes or unmutes editor audio. Keys that did not apply are listed under failed with why, and the call answers PREFERENCES_PARTIALLY_APPLIED or PREFERENCES_NOT_APPLIED. This plugin\'s own settings are refused. Distinct from system_control set_project_setting.',
    whenToUse: ['Editor preferences must be configured for a category.'],
    whenNotToUse: ['Project settings are needed (use system_control set_project_setting).'],
    inputProps: { category: P.category, preferences: P.preferences },
    required: ['category', 'preferences'],
    effect: 'write', behavior: { idempotency: 'idempotent' },
   
    exampleInput: { action: 'set_preferences', category: 'Editor', preferences: { bUseSmallToolBarIcons: true } },
  }),
];

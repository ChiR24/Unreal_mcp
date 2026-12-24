/**
 * Global inspection records (9 actions): project/world/editor settings, console variables,
 * viewport info, editor selection, and the engine roles the server reaches by reflection.
 *
 * get_project_settings is the primary canonical occurrence of
 * cap:shared:get_project_settings (class A, shared with system_control).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';

const D = 'inspect';

export const GLOBAL_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'inspect', action: 'get_project_settings', dispatchAction: 'get_project_settings', domain: D, family: 'global',
    topics: ['project settings', 'project config', 'engine version', 'project name', 'game settings'],
    summary: 'Return project settings key/value pairs.',
    whenToUse: ['Project settings must be inspected.'],
    whenNotToUse: ['Editor settings are needed; use get_editor_settings.'],
    inputProps: {},
    required: [],
    effect: 'read',
    exampleInput: { action: 'get_project_settings' },
    exampleOutput: {
      success: true, message: 'Project settings', projectName: 'Demo',
      engineVersion: '5.6.0-0+++UE5', buildConfig: 'Development',
      projectDir: 'C:/Projects/Demo/', projectVersion: '1.0.0.0', companyName: 'Acme',
    },
    // Every field the handler produces must be declared or output projection
    // discards it and the capability answers with {success, message} only.
    outputProps: {
      projectName: { type: 'string', description: 'Project name.' },
      engineVersion: { type: 'string', description: 'Unreal Engine version string.' },
      buildConfig: { type: 'string', description: 'Build configuration, e.g. Development.' },
      projectDir: { type: 'string', description: 'Project folder on disk, full path.' },
      description: { type: 'string', description: 'Project description.' },
      homepage: { type: 'string', description: 'Project homepage URL.' },
      supportContact: { type: 'string', description: 'Project support contact.' },
      projectVersion: { type: 'string', description: 'Project version string.' },
      companyName: { type: 'string', description: 'Company name.' },
      copyrightNotice: { type: 'string', description: 'Copyright notice.' },
      projectID: { type: 'string', description: 'Project GUID.' },
      startInVR: { type: 'boolean', description: 'Whether the project starts in VR.' },
    },
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'get_world_settings', dispatchAction: 'get_world_settings', domain: D, family: 'global',
    summary: 'Return the current world/level settings summary (worldName, gravity, killZ, time).',
    whenToUse: ['The current level\'s world settings must be inspected.'],
    whenNotToUse: ['Project-wide settings are needed; use get_project_settings.'],
    inputProps: {},
    required: [],
    effect: 'read',
    exampleInput: { action: 'get_world_settings' },
    exampleOutput: {
      success: true, message: 'World settings', worldName: 'Demo', levelName: 'Demo',
      packageName: '/Game/Maps/Demo', timeSeconds: 12.5, realTimeSeconds: 30.2,
      deltaTimeSeconds: 0.0166, hasBegunPlay: false, isPlayInEditor: false,
      killZ: -1048575, worldGravityZ: -980, timeDilation: 1, enableWorldBoundsChecks: true,
      defaultGameMode: '/Game/Blueprints/BP_GameMode.BP_GameMode_C',
    },
    // Declared or the handler's payload is projected away, leaving worldName alone
    // while the summary promises gravity, killZ and time.
    outputProps: {
      worldName: { type: 'string', description: 'Current world name.' },
      levelName: { type: 'string', description: 'Current level name.' },
      packageName: { type: 'string', description: 'Package name of the world asset.' },
      timeSeconds: { type: 'number', description: 'World time in seconds.' },
      realTimeSeconds: { type: 'number', description: 'Real (unpaused) time in seconds.' },
      deltaTimeSeconds: { type: 'number', description: 'Last frame delta in seconds.' },
      hasBegunPlay: { type: 'boolean', description: 'Whether the world has begun play.' },
      isPlayInEditor: { type: 'boolean', description: 'Whether this world is a PIE world.' },
      isPaused: { type: 'boolean', description: 'Whether game time stands still: control_editor pause, or the game paused itself (a title screen or a pause menu). Nothing moves or simulates until control_editor resume (unpauseGame for a pause the game holds).' },
      killZ: { type: 'number', description: 'Z height below which actors are killed.' },
      worldGravityZ: { type: 'number', description: 'World gravity along Z.' },
      timeDilation: { type: 'number', description: 'Global time dilation multiplier.' },
      enableWorldBoundsChecks: { type: 'boolean', description: 'Whether world bounds checks are enabled.' },
      defaultGameMode: { type: 'string', description: 'Default GameMode class path set on WorldSettings.' },
    },
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'get_viewport_info', dispatchAction: 'get_viewport_info', domain: D, family: 'global',
    summary: 'Return viewport information (view target, camera manager, world type).',
    whenToUse: ['Viewport and camera state must be inspected.'],
    whenNotToUse: ['A screenshot is needed; use control_editor.'],
    inputProps: {},
    required: [],
    effect: 'read',
    exampleInput: { action: 'get_viewport_info' },
    exampleOutput: { success: true, message: 'Viewport info', width: 1920, height: 1080 },
    // Declared so the handler's viewport size survives output projection.
    outputProps: {
      width: { type: 'number', description: 'Active viewport width in pixels.' },
      height: { type: 'number', description: 'Active viewport height in pixels.' },
      // Every get_editor_state variant sends it (the five reads share one prelude), so it is declared once for the family.
      shadersCompiling: { type: 'number', description: 'Every get_editor_state variant: shader compile jobs still outstanding. Above 0 the viewport, and a screenshot of it, shows the engine default material (black foliage, grey ground) for what they cover; a warning says so.' },
      assetsBuilding: { type: 'number', description: 'Every get_editor_state variant: meshes and textures still building; absent at 0. Until they finish the viewport, and a screenshot of it, may show a mesh missing or coarse; a warning says so.' },
    },
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'get_selected_actors', dispatchAction: 'get_selected_actors', domain: D, family: 'global',
    topics: ['selected actors', 'selection', 'what is selected', 'current selection', 'editor selection'],
    summary: 'Return the actors currently selected in the editor viewport.',
    whenToUse: ['The current editor selection must be inspected.'],
    whenNotToUse: ['All actors are needed; use list_objects.'],
    inputProps: {},
    required: [],
    effect: 'read',
    exampleInput: { action: 'get_selected_actors' },
    exampleOutput: { success: true, message: 'Selected actors', actors: [] },
    outputProps: { actors: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Selected actor info objects.' } },
  }),
  // A model asked to fix "this node" or "what I have open" could not tell what that was.
  buildCoreRecord({
    parentTool: 'inspect', action: 'get_editor_focus', dispatchAction: 'get_editor_focus', domain: D, family: 'global',
    topics: ['what is open', 'what the user is looking at', 'open asset editors', 'current blueprint', 'selected nodes', 'focused graph', 'this node', 'recent errors', 'editor focus'],
    summary: 'Read what the user is working on: the open asset editors (most recently used first), each open Blueprint editor\'s graph in front and its selected nodes (title and nodeId), the selected actors, the distinct warnings and errors of the last minute, and the Blueprint runtime errors of the last play session.',
    whenToUse: ['A request names something the user has in front of them ("this node", "the Blueprint I have open", "fix that error") and it must be resolved to an asset, a graph or a node.', 'Work should start from the editor state the user left (the selected nodes, the open editors).'],
    whenNotToUse: ['Only the selected actors are needed (use editorState selected_actors).', 'The whole log is wanted (use the log read).'],
    inputProps: {},
    required: [],
    effect: 'read',
    exampleInput: { action: 'get_editor_focus' },
    exampleOutput: {
      success: true, message: '2 asset editor(s) open; BP_Door has 1 node selected in EventGraph.',
      openEditors: [{ asset: '/Game/Blueprints/BP_Door', editor: 'BlueprintEditor' }, { asset: '/Game/Materials/M_Wood', editor: 'MaterialEditor' }],
      blueprints: [{ blueprint: '/Game/Blueprints/BP_Door', graph: 'EventGraph', selectedNodes: [{ title: 'Set Actor Location', nodeId: '1C2B7F7A4B4E1F0D9E1A2B3C4D5E6F70', class: 'K2Node_CallFunction' }] }],
      selectedActors: ['Door_01'], recentWarnings: [], scriptErrors: [],
    },
    outputProps: {
      openEditors: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each asset open in an editor, most recently used first: asset (its path) and editor (BlueprintEditor, MaterialEditor, ...).' },
      blueprints: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each open Blueprint editor, most recently used first: blueprint (path), graph (the graph whose editor last had keyboard focus; absent until one has) and selectedNodes [{title, nodeId, class}]; nodeId is what the graph tools take.' },
      selectedActors: { type: 'array', items: { type: 'string' }, description: 'Labels of the actors selected in the level (at most 50).' },
      recentWarnings: { type: 'array', items: { type: 'string' }, description: 'The distinct warnings and errors logged in the last minute ("3x Category: message"), at most 10, a Blueprint runtime error first with the node that raised it.' },
      scriptErrors: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'The Blueprint runtime errors of the last play session, as runtime_report lists them (message, node, nodeId, graph, blueprintPath, count, and cause for an Accessed None).' },
      scriptErrorsUnkept: { type: 'integer', description: 'Distinct Blueprint runtime errors this session past the 64 described in scriptErrors.' },
    },
  }),
  // An agent listed the level again every turn to learn what had moved, and never heard what the user did between calls.
  buildCoreRecord({
    parentTool: 'inspect', action: 'changes_since', dispatchAction: 'changes_since', domain: D, family: 'global',
    topics: ['what changed', 'what changed in the level', 'what did the user change', 'edits made in the editor', 'changed since the last call', 'what did another agent change'],
    summary: 'List what changed in the editor since a cursor: level actors added, deleted, moved or modified (with the properties edited and their values) and assets or levels created, removed, renamed, modified, saved or opened, each marked by who changed it: mcp (a call through this server, with the clients whose calls they were and whether the asking client is one), user (an edit made in the editor, and its undo and redo) or editor (anything else, such as saving, importing or opening a level by hand). The engine\'s own work on actors and objects (loading a level, compiling) is not kept. The reply hands back the cursor to send next time; without one it lists the most recent changes kept. Changes merge per object; 4096 objects are kept, and a cursor from before an editor restart or older than what is kept answers CHANGE_CURSOR_EXPIRED.',
    whenToUse: [
      'Work resumes after a pause, or another agent or the user may have changed the level: read what changed instead of listing everything again.',
      'A reply warned that the user changed something in the editor since the last call.',
    ],
    whenNotToUse: [
      'The level\'s current contents are wanted, not what changed (use control_actor list).',
      'Which editor transactions this server made since a restore point (use control_editor restore_point with op status).',
    ],
    inputProps: {
      since: { type: 'string', description: 'The cursor a previous changes_since reply returned. Omit it to get the most recent changes kept, and a cursor to start from.' },
      limit: { type: 'number', description: 'Most changes to list, oldest first (1-200, default 50). When more are left, truncated is true and the cursor returned continues from the last one listed.' },
    },
    required: [],
    effect: 'read',
    exampleInput: { action: 'changes_since', since: '3f9a1c2e.120' },
    exampleOutput: {
      success: true, message: '2 changes since 3f9a1c2e.120: the user modified Lamp_1; this server added Crate_3.',
      cursor: '3f9a1c2e.131', count: 2,
      changes: [{ object: 'Lamp_1', kind: 'actor', events: ['modified'], by: ['user'], properties: ['Intensity'], values: [{ property: 'Intensity', from: '5000.000000', to: '8000.000000' }] }, { object: 'Crate_3', kind: 'actor', events: ['added'], by: ['mcp'], actions: ['control_actor spawn'] }],
    },
    outputProps: {
      cursor: { type: 'string', description: 'Send this as since next time to read only what changes after this reply.' },
      count: { type: 'number', description: 'Changes listed.' },
      truncated: { type: 'boolean', description: 'More changes are left after these: call again with the cursor returned.' },
      changes: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'One row per changed object, oldest change first: object (an actor\'s label, or an asset\'s package path), path, kind (actor, asset or level), events (added, modified, deleted, saved, renamed, removed, opened), by (mcp, user, editor), properties (the properties edited, at most 8), values (each edited property with from, its value before the first change kept, when the edit announced it beforehand as the Details panel does, and to, its value after the latest; a property changed back is left out; values are kept for the first 8 properties of an object, and valuesOmitted names the rest), transform (for a live actor that stands elsewhere than when its first change was kept: location, rotation and scale that differ, each {from, to} as [x, y, z] or [pitch, yaw, roll]), actions (the calls through this server that changed it), clients (the identities of the clients whose calls changed it after the since cursor, or ever when no cursor is given: legacy or legacy-store for the project\'s own token, loopback, scoped:<profile>, or a remote app\'s sign-in), byYou (whether the client asking is one of them) and oldPath for a renamed asset.' },
    },
  }),
  // console_command reads a variable typed alone, but it is a write: a client holding only the read scope could not see
  // how the engine is set.
  buildCoreRecord({
    parentTool: 'inspect', action: 'get_console_variables', dispatchAction: 'get_console_variables', domain: D, family: 'global',
    editorStates: ANY_EDITOR_STATE,
    topics: ['read console variable', 'cvar value', 'get cvar', 'check console variable', 'engine setting value'],
    summary: 'Read console variables by name (r.ScreenPercentage, sg.ShadowQuality, r.Lumen.DiffuseIndirect.Allow): each one\'s value, type (bool, int, float, string), the layer that set it last (Constructor, Scalability, ProjectSetting, SystemSettingsIni, DeviceProfile, ConsoleVariablesIni, Commandline, Code, Console and the like) and the first line of its help, without running a command. Names it does not know come back in notFound; a name that is not one (letters, digits, dots and underscores) is refused with INVALID_ARGUMENT. A variable whose name has a credential word in it (key, token, secret, password, auth or credential, as in net.EncryptionKey) keeps its value back (withheld).',
    whenToUse: [
      'How the engine is set must be checked: a quality, scalability or rendering setting, before or after changing it.',
      'Only the read scope is held, which console_command (a write) needs more than.',
    ],
    whenNotToUse: [
      'A variable must be changed (use system_control configure_display setting cvar, or console_command).',
      'The value is a project or editor setting rather than a console variable (use get_editor_state).',
    ],
    inputProps: {
      names: {
        type: 'array',
        items: { type: 'string', maxLength: 128 },
        minItems: 1,
        maxItems: 50,
        description: 'Console variable names to read, exactly as the console takes them (r.ScreenPercentage), 1 to 50.',
      },
    },
    required: ['names'],
    effect: 'read',
    exampleInput: { action: 'get_console_variables', names: ['r.ScreenPercentage', 'sg.ShadowQuality'] },
    exampleOutput: {
      success: true, message: 'Read 2 console variable(s).',
      variables: [
        { name: 'r.ScreenPercentage', value: '100', type: 'float', setBy: 'Constructor', help: 'To render in lower resolution and upscale for better performance (combined up with the blenable post process setting).' },
        { name: 'sg.ShadowQuality', value: '0', type: 'int', setBy: 'Scalability', help: 'Scalability quality state (internally used by scalability system, ini load/save or using SCALABILITY console command)' },
      ],
      notFound: [],
    },
    outputProps: {
      variables: {
        type: 'array',
        items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
        description: 'One row per variable found, in the order asked: name, value (as the console prints it; absent when withheld), withheld (true when its name reads like a credential), type, setBy and help.',
      },
      notFound: { type: 'array', items: { type: 'string' }, description: 'Names asked for that match no console variable (a console command is not one).' },
    },
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'describe_engine_roles', dispatchAction: 'describe_engine_roles', domain: D, family: 'global',
    topics: ['engine roles', 'engine adapter', 'reflected names', 'engine version differences', 'why unavailable'],
    summary: 'List the engine roles this server reaches by reflection (one class, struct, property or function each) and what plays each on this engine, or why nothing does.',
    whenToUse: [
      'A capability reads unavailable for a missing engine role and you need which role and why.',
      'You want to see what this engine calls a class or property that other engines name differently.',
    ],
    whenNotToUse: ['You want the members of one class; use inspect_class.'],
    inputProps: { domain: { type: 'string', description: 'Only this domain\'s roles (MVVM, PoseSearch); every role when omitted.' } },
    required: [],
    effect: 'read',
    exampleInput: { action: 'describe_engine_roles', domain: 'PoseSearch' },
    exampleOutput: {
      success: true, message: '4 of 4 engine roles resolve on this engine', count: 4, resolved: 4,
      roles: [
        { role: 'PoseSearch.Database', found: '/Script/PoseSearch.PoseSearchDatabase' },
        { role: 'PoseSearch.DatabaseEntries', found: 'DatabaseAnimationAssets' },
        { role: 'PoseSearch.DatabaseSchema', found: 'Schema' },
        { role: 'PoseSearch.Schema', found: '/Script/PoseSearch.PoseSearchSchema' },
      ].map(({ role, found }) => ({ role, domain: 'PoseSearch', plugin: 'PoseSearch', resolved: true, stage: 'exact', found, evidence: found })),
    },
    outputProps: {
      count: { type: 'number', description: 'Roles listed.' },
      resolved: { type: 'number', description: 'How many of them something plays on this engine.' },
      roles: {
        type: 'array',
        description: 'One row per role, by id.',
        items: {
          type: 'object', additionalProperties: false, properties: {
            role: { type: 'string' },
            domain: { type: 'string' },
            plugin: { type: 'string', description: 'The plugin the role belongs to; it resolves only while that plugin is on.' },
            resolved: { type: 'boolean' },
            stage: { type: 'string', description: 'How it was found: exact (its name), redirect (the engine renamed it), shape (the one member whose type fits) or words (the closest name, by a margin).' },
            found: { type: 'string', description: 'What plays it here: the class or struct path, or the member name.' },
            evidence: { type: 'string', description: 'What was found, or what was searched and why nothing fit (AMBIGUOUS names the candidates).' },
          },
        },
      },
    },
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'audit_rendering', dispatchAction: 'audit_rendering', domain: D, family: 'global',
    topics: ['rendering audit', 'lumen setup', 'nanite candidates', 'pso precaching', 'shader hitches', 'shader instructions', 'shader permutations', 'distance fields', 'why does it hitch'],
    summary: 'Judge the project\'s rendering setup where it costs frames or hitches, as one list of findings each with its check, kind, subject, detail and whether it is a defect. lumen: Lumen on without what it traces (mesh distance fields for software tracing, ray tracing support for hardware), meshes in the level built without a distance field, static lighting kept beside Lumen. nanite: dense static meshes (naniteCandidateTriangles or more, default 50000) Nanite does not draw, and Nanite meshes drawing translucent or programmable (masked, world position offset) materials. pso: PSO precaching off, or no bundled pipeline cache, so first draws hitch, and a bundled cache left disabled, or dropped by Vulkan, OpenGL or Metal while precaching runs. shader_complexity: materials under path over maxInstructions (default 512). permutations: parent materials under path whose instances\' static switches and usage flags multiply the shaders compiled past maxPermutations (default 64). Both measure materialLimit materials (default 300) by path from materialOffset; when more remain, a materials_truncated note says how many and where the next page starts. looks (only when asked, since it draws every kept look): visual regressions, each look kept for the open level (inspect capture_look) drawn again as diff_look draws it (its camera as it stands, else the pose it was kept at) and judged with FLIP; a look whose mean error is over lookThreshold (default 0.05) is a look_changed defect saying how far and around which actor; facts.looks lists every kept look of the level with its verdict (same, changed, unknown under -nullrhi). facts holds the settings read. Read only.',
    whenToUse: ['Before profiling or shipping: is Lumen, Nanite or PSO caching set up so it does not cost frames or hitch on first draws, and which materials are too heavy.'],
    whenNotToUse: ['A captured trace must be read for what took the time (use system_control analyze_trace).', 'The view\'s own shading cost (use analyze_view).'],
    inputProps: {
      checks: { type: 'array', items: { type: 'string', enum: ['lumen', 'nanite', 'pso', 'shader_complexity', 'permutations', 'looks'] }, description: 'Which checks (default all but looks, which runs when asked). Any other name refuses with INVALID_ARGUMENT.' },
      lookThreshold: { type: 'number', minimum: 0, maximum: 1, description: 'The mean FLIP error over which a kept look counts as changed (default 0.05, as looksLike).' },
      lookRegionShare: { type: 'number', minimum: 0.0001, maximum: 1, description: 'The share of the frame one area of perceptible difference (FLIP error above 0.5) may cover before a kept look counts as changed, whatever its mean (default 0.005: a small object entering the view fails).' },
      lookNames: { type: 'array', maxItems: 64, items: { type: 'string', maxLength: 64 }, description: 'The kept looks the looks check judges (default every look kept for the open level, each a settled capture); a name with no look kept is unknown.' },
      path: { type: 'string', description: 'Content folder whose materials shader_complexity and permutations read (default /Game).' },
      materialLimit: { type: 'integer', minimum: 1, maximum: 2000, description: 'shader_complexity and permutations: the most materials under path loaded and measured in this call, by path (default 300).' },
      materialOffset: { type: 'integer', minimum: 0, description: 'shader_complexity and permutations: how many materials under path, by path, to skip first: the next page after a materials_truncated note (default 0).' },
      naniteCandidateTriangles: { type: 'number', description: 'Triangles from which a static mesh without Nanite is named (default 50000).' },
      maxInstructions: { type: 'number', description: 'Instruction budget of a material\'s base pass (default 512).' },
      maxPermutations: { type: 'number', description: 'Shader permutations a parent material may cost through its instances (default 64).' },
    },
    required: [],
    effect: 'read',
    exampleInput: { action: 'audit_rendering', checks: ['lumen', 'pso'] },
    exampleOutput: {
      success: true, message: '1 rendering issue(s) and 0 note(s) over 2 check(s).', verdict: 'issues', defects: 1,
      findings: [{ check: 'pso', kind: 'pso_hitches', subject: 'project', detail: 'PSO precaching is off (r.PSOPrecaching) and the project bundles no pipeline cache under Build/: every first draw of a material compiles its pipeline and hitches', defect: true }],
    },
    outputProps: {
      verdict: { type: 'string', description: 'issues when a finding is a defect, else sound.' },
      findings: { type: 'array', description: 'Findings: {check, kind, subject, detail, defect}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      defects: { type: 'number', description: 'Findings that are defects (the rest are notes).' },
      facts: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The settings read: lumenGlobalIllumination, lumenReflections, meshDistanceFields, hardwareRayTracing, psoPrecaching, shaderPipelineCache, bundledPipelineCaches; for shader_complexity and permutations materialsTotal (under path), materialsOffset, materialsConsidered and materialsTruncated (more remain after them: the verdict covers only those measured).' },
      checks: { type: 'array', items: { type: 'string' }, description: 'The checks run.' },
    },
    outputRequired: [],
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'audit_style', dispatchAction: 'audit_style', domain: D, family: 'global',
    topics: ['style outliers', 'scale outlier', 'inconsistent scale', 'mis-scaled prop', 'level consistency', 'too saturated prop', 'colour that does not fit'],
    summary: 'Find placed props that stand out in the open level, judged against the level itself: a copy of a static mesh scaled unlike the other copies of that mesh (a crate at 3x among forty at 1x), and a prop whose own material colour (the colour parameter its material instance sets) is far more or less saturated, or far lighter or darker, than the other props with one (OKLab). Each outlier names its statistic (scale, saturation or lightness), its value, the typical value and how far apart in robust standard deviations.',
    whenToUse: [
      'A dressed level should be checked for props scaled unlike their siblings before review.',
      'You placed many copies of a mesh and want the ones that drifted named.',
    ],
    whenNotToUse: ['Actors overlap, float or sink; use control_actor audit_placement.'],
    inputProps: {
      threshold: { type: 'number', minimum: 2, maximum: 10, description: 'How far from the median a copy must sit to be named, in robust standard deviations (median absolute deviation); 3.5 when omitted.' },
      minCopies: { type: 'integer', minimum: 3, maximum: 100, description: 'Meshes with fewer placed copies than this are not judged; 5 when omitted.' },
    },
    required: [],
    effect: 'read',
    exampleInput: { action: 'audit_style', threshold: 3.5, minCopies: 5 },
    exampleOutput: {
      success: true, message: 'Props unlike the rest of the level: 1 (largest score first).', outlierCount: 1, actorsRead: 46, coloursRead: 12,
      outliers: [{ actor: 'Crate_12', mesh: '/Game/Props/SM_Crate.SM_Crate', statistic: 'scale', value: 3, typical: 1, score: 20 }],
    },
    outputProps: {
      outliers: {
        type: 'array',
        description: 'Up to 50 copies, largest score first.',
        items: {
          type: 'object', additionalProperties: false, properties: {
            actor: { type: 'string', description: 'The actor label.' },
            mesh: { type: 'string', description: 'The static mesh it places.' },
            statistic: { type: 'string', description: 'scale (against the other copies of its mesh), saturation or lightness (OKLab chroma and L, against the props with a colour of their own).' },
            value: { type: 'number', description: 'Its value: the largest scale axis, or the colour statistic.' },
            typical: { type: 'number', description: 'The median it is measured against.' },
            score: { type: 'number', description: 'Distance from the median in robust standard deviations.' },
          },
        },
      },
      outlierCount: { type: 'number', description: 'Copies named, before the 50-row cap.' },
      actorsRead: { type: 'number', description: 'Static mesh actors read in the open level.' },
      coloursRead: { type: 'number', description: 'Those whose material instance sets a colour of its own.' },
    },
  }),
];

export const EDITOR_SETTINGS_RECORD: CapabilityRecordSource = buildCoreRecord({
  parentTool: 'inspect', action: 'get_editor_settings', dispatchAction: 'get_editor_settings', domain: D, family: 'global',
  summary: 'Return editor settings key/value pairs.',
  whenToUse: ['Editor settings must be inspected.'],
  whenNotToUse: ['Project settings are needed; use get_project_settings.'],
  inputProps: {},
  required: [],
  effect: 'read',
  exampleInput: { action: 'get_editor_settings' },
  exampleOutput: {
    success: true, message: 'Editor settings', mouseSensitivity: 1.0, mouseScrollCameraSpeed: 1.0,
    useDistanceScaledCamera: false, isSimulating: false, isPIEActive: false,
    gameAgnosticSavedFPS: 60, isEditor: true, gRunningCommandlet: 0,
  },
  outputProps: {
    mouseSensitivity: { type: 'number', description: 'Viewport mouse sensitivity.' },
    mouseScrollCameraSpeed: { type: 'number', description: 'Mouse scroll camera speed.' },
    useDistanceScaledCamera: { type: 'boolean', description: 'Whether distance-scaled camera speed is used.' },
    isSimulating: { type: 'boolean', description: 'Whether the editor is simulating.' },
    isPIEActive: { type: 'boolean', description: 'Whether a PIE session is active.' },
    gameAgnosticSavedFPS: { type: 'number', description: 'Saved game-agnostic max FPS.' },
    isEditor: { type: 'boolean', description: 'Whether running in the editor.' },
    gRunningCommandlet: { type: 'number', description: '1 when running as a commandlet, else 0.' },
  },
});

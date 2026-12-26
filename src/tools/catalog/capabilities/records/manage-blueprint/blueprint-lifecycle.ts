/**
 * create_blueprint is the canonical Widget Blueprint creation action; the
 * native route create_widget (reachable via system_control) maps to it as an
 * alias (route disposition: map).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { P } from './properties.js';

const FAMILY = 'lifecycle';

// Every `properties` name lands in one list: a name the class lacks or a value the property refused
// used to vanish while create answered success.
const CREATE_OUTPUT = {
  blueprintPath: P.blueprintPath,
  appliedProperties: { type: 'array', items: { type: 'string' }, description: 'The properties names set on the class defaults; a subobject property reads Holder.Property.' },
  failedProperties: { type: 'array', items: { type: 'string' }, description: 'Each properties name that was not set, as "Name: reason"; the Blueprint is created anyway.' },
  saved: { type: 'boolean', description: 'Whether the new Blueprint reached disk.' },
  alreadyExists: { type: 'boolean', description: 'True when a Blueprint of that parent class was already at the path; it is answered unchanged.' },
  parentClass: { type: 'string', description: 'Path of the Blueprint\'s parent class.' },
};

export const BLUEPRINT_LIFECYCLE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    action: 'create',
    family: FAMILY,
    topics: ['new blueprint', 'blueprint class', 'actor blueprint', 'make blueprint', 'blueprint asset', 'subclass', 'derive from', 'parent class', 'blueprint from parent class', 'create blueprint parent class', 'child blueprint', 'camera shake class', 'camera shake blueprint', 'screen shake', 'make a blueprint interface', 'create an interface'],
    aliases: ['blueprint.make_blueprint', 'blueprint.new_blueprint'],
    summary: 'Create a Blueprint asset named name in savePath (default /Game), or at blueprintPath, and save it (saved). parentClass is a native class as /Script/Module.Class or a short name (Actor, Pawn, Character, PlayerController), or a Blueprint class path ending in _C; blueprintType Actor, Pawn, Character or FunctionLibrary stands in for a missing parentClass, and Interface without one makes a Blueprint Interface. A parent that resolves to nothing is CLASS_NOT_FOUND, naming classes of that name. properties sets class defaults, Component.Property and struct members by dotted path, reported as appliedProperties and failedProperties (the create stands either way). A Blueprint already at the path is answered with alreadyExists and left unchanged; one with another parent class is ASSET_ALREADY_EXISTS.',
    whenToUse: ['A new Blueprint of a known parent class is needed.', 'A pickup or hazard is needed; its parts come from edit_scs, its logic from add_behaviour.'],
    whenNotToUse: ['An existing Blueprint should be opened or modified instead.'],
    // blueprint-core-actions.ts:87 forwards `properties` into blueprint_create and
    // native ApplyBlueprintProperties writes each entry onto the generated CDO, so
    // the field is consumed here even though no manage_blueprint record declared it.
    inputProps: {
      name: P.name, savePath: P.savePath, parentClass: P.parentClass, properties: P.properties, blueprintType: P.blueprintType,
      blueprintPath: { type: 'string', description: 'The new Blueprint\'s asset path (/Game/Blueprints/BP_Door), in place of name and savePath; not with them.' },
    },
    // name is required unless blueprintPath stands in for name and savePath; the handler refuses neither given.
    requiredOneOf: ['parentClass', 'blueprintType'],
    outputProps: CREATE_OUTPUT,
    outputRequired: ['blueprintPath'],
    effect: 'write',
    latency: 'interactive',
    exampleInput: { action: 'create', name: 'BP_TestActor', savePath: '/Game/Blueprints', parentClass: '/Script/Engine.Actor' },
    exampleOutput: { success: true, blueprintPath: '/Game/Blueprints/BP_TestActor' },
  }),
  buildRecord({
    action: 'create_blueprint',
    family: FAMILY,
    summary: 'Same as create: a Blueprint named name in savePath from parentClass, or from blueprintType when parentClass is left out.',
    whenToUse: ['A Blueprint must be created with a specific type hint.'],
    whenNotToUse: ['The simpler create action suffices when only a parent class is needed.'],
    inputProps: { name: P.name, savePath: P.savePath, parentClass: P.parentClass, blueprintType: P.blueprintType, properties: P.properties },
    required: ['name', 'savePath'],
    requiredOneOf: ['parentClass', 'blueprintType'],
    outputProps: CREATE_OUTPUT,
    outputRequired: ['blueprintPath'],
    effect: 'write',
    latency: 'interactive',
    exampleInput: { action: 'create_blueprint', name: 'BP_Typed', savePath: '/Game/Blueprints', parentClass: '/Script/Engine.Pawn', blueprintType: 'Character' },
    exampleOutput: { success: true, blueprintPath: '/Game/Blueprints/BP_Typed' },
  }),
  buildRecord({
    action: 'get_blueprint',
    family: FAMILY,
    topics: ['blueprint info', 'blueprint metadata', 'list variables', 'list functions', 'inspect blueprint', 'blueprint details', 'blueprint variables', 'blueprint functions', 'blueprint components'],
    aliases: ['blueprint.list_variables', 'blueprint.list_blueprint_variables'],
    summary: 'Retrieve metadata for one Blueprint asset.',
    whenToUse: ['Blueprint parent class, components, or variables must be inspected.'],
    whenNotToUse: ['The full graph or node details are needed (use blueprint.inspect_graph).'],
    inputProps: { blueprintPath: P.blueprintPath },
    required: ['blueprintPath'],
    outputProps: {
      parentClass: P.parentClass,
      name: { type: 'string', description: 'Blueprint asset name.' },
      assetPath: { type: 'string', description: 'Resolved object path of the Blueprint.' },
      blueprintType: { type: 'string', description: 'normal, widget, interface, macroLibrary, functionLibrary, levelScript or const.' },
      compileStatus: { type: 'string', description: 'Last compile status.' },
      hasCompileErrors: { type: 'boolean', description: 'Whether the last compile reported errors.' },
      variables: { type: 'array', description: 'Blueprint variables (NewVariables).', items: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Variable entry: name, type, category, replicated, public, defaultValue; one of a parent Blueprint has inherited and declaringBlueprint.' } },
      functions: { type: 'array', description: 'User function graphs with parameters.', items: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Function entry: name, parameters, nodeCount.' } },
      events: { type: 'array', description: 'Event graph entry points.', items: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Event entry: name (the event function, ReceiveHit), eventType, and entry, the name read_graph_as_code and write_graph_from_code give it (Collision|EventHit).' } },
      functionGraphs: { type: 'array', description: 'Names of function graphs.', items: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Graph entry.' } },
      eventGraphs: { type: 'array', description: 'Names of event graphs.', items: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Graph entry.' } },
      defaults: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Class default values keyed by variable name: a bool as true/false, anything else as its property text.' },
      details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Additional snapshot fields not named by the contract.' },
    },
    outputRequired: ['parentClass'],
    effect: 'read',
    exampleInput: { action: 'get_blueprint', blueprintPath: '/Game/Blueprints/BP_TestActor' },
    exampleOutput: { success: true, parentClass: '/Script/Engine.Actor', name: 'BP_TestActor', variables: [], functions: [] },
  }),
  buildRecord({
    action: 'get',
    family: FAMILY,
    summary: 'Read a property value from a Blueprint asset or its CDO, or a component default as Component.Property.',
    whenToUse: ['A single property must be read from the Blueprint CDO.', 'One default of a Blueprint component must be read, for example Shield.bVisible.'],
    whenNotToUse: ['The entire Blueprint metadata is needed (use get_blueprint).'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      propertyName: { type: 'string', description: 'A variable or CDO property (Health, MaxWalkSpeed), or Component.Property for a component the Blueprint adds (Shield.bVisible, Mesh.RelativeLocation). One it finds nowhere is refused with PROPERTY_NOT_FOUND, listing the variables. Omitted, the reply is the whole Blueprint summary, as get_blueprint gives.' },
    },
    required: ['blueprintPath'],
    outputProps: { propertyValue: { description: 'The value, typed as inspect get_property reads it and set_default takes it back: a number, true or false, text, a list, [x, y, z] for a vector or rotator, another struct as its property text, the path of a referenced asset (null while none is set).' } },
    effect: 'read',
    exampleInput: { action: 'get', blueprintPath: '/Game/Blueprints/BP_TestActor', propertyName: 'Health' },
    exampleOutput: { success: true, propertyValue: 100 },
  }),
  buildRecord({
    action: 'ensure_exists',
    family: FAMILY,
    topics: ['get or create blueprint', 'idempotent create', 'create if missing'],
    summary: 'Make sure a Blueprint of parentClass is at savePath/name: one already there is answered with alreadyExists and left unchanged (another parent class is ASSET_ALREADY_EXISTS); otherwise it is created as create does, unless createIfMissing is false, which only reports whether it exists.',
    whenToUse: ['Idempotent setup requires a Blueprint to exist without failing on duplicates.'],
    whenNotToUse: ['A fresh Blueprint is always required even if one exists.'],
    inputProps: {
      name: P.name, savePath: P.savePath, parentClass: P.parentClass,
      createIfMissing: { type: 'boolean', description: 'Create the Blueprint when savePath/name does not exist (default true); false only reports whether it exists.' },
    },
    required: ['name', 'savePath', 'parentClass'],
    outputProps: { blueprintPath: P.blueprintPath },
    outputRequired: ['blueprintPath'],
    effect: 'write',
    behavior: { idempotency: 'idempotent', safeToRetry: true },
    latency: 'interactive',
    exampleInput: { action: 'ensure_exists', name: 'BP_Standard', savePath: '/Game/Blueprints', parentClass: '/Script/Engine.Actor' },
    exampleOutput: { success: true, blueprintPath: '/Game/Blueprints/BP_Standard' },
  }),
  buildRecord({
    action: 'compile',
    family: FAMILY,
    topics: ['build blueprint', 'recompile', 'compile errors', 'compile blueprint', 'compile widget blueprint', 'compile widget', 'compile all blueprints', 'blueprint warnings in a folder', 'compile level blueprint'],
    summary: 'Compile a Blueprint asset, optionally saving after compile, or every Blueprint under a folder at once, answered with the ones the compiler or the graph checks flag.',
    whenToUse: [
      'Blueprint changes must be compiled to take effect.',
      'A project or a folder must be audited for compile errors and graph-check warnings (after an engine upgrade, before a release): folder compiles every Blueprint under it in one call.',
    ],
    whenNotToUse: ['The Blueprint has no pending changes.'],
    inputProps: {
      blueprintPath: { ...P.blueprintPath, description: 'Canonical /Game Blueprint asset path, or the path of a level open in the editor (/Game/Maps/L_Main) to compile its level Blueprint; saveAfterCompile then saves that level.' },
      folder: { type: 'string', description: 'In place of blueprintPath: compile every Blueprint under this /Game folder (sub-folders too, widget and animation Blueprints included, at most 500) and answer with counts and the ones that failed or carry warnings, each with its diagnostics. An audit leaves each package as saved or unsaved as it was; saveAfterCompile does not apply.' },
      saveAfterCompile: P.saveAfterCompile,
    },
    requiredOneOf: ['blueprintPath', 'folder'],
    outputProps: {
      compiled: { type: 'boolean', description: 'blueprintPath: whether the Blueprint compiled without errors.' },
      compilerStatus: { type: 'string', description: 'blueprintPath: the Blueprint status after the compile (UpToDate, UpToDateWithWarnings, Error).' },
      diagnostics: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'blueprintPath: every compiler message and graph-check finding, each {severity, message}.' },
      diagnosticsOmitted: { type: 'integer', description: 'Compiler messages and graph-check findings past the first ones listed under diagnostics.' },
      folder: { type: 'string', description: 'folder: the folder audited, as resolved.' },
      compiledCount: { type: 'number', description: 'folder: how many Blueprints were compiled.' },
      failedCount: { type: 'number', description: 'folder: how many failed to compile.' },
      flaggedCount: { type: 'number', description: 'folder: how many failed or carry warnings, the length of blueprints.' },
      blueprints: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'folder: each Blueprint that failed or carries warnings: blueprintPath, compiled, compilerStatus, errorCount, warningCount and diagnostics. One that compiled clean is only counted.' },
      truncated: { type: 'boolean', description: 'folder: true when the folder holds more than 500 Blueprints and only the first 500 were compiled.' },
    },
    effect: 'write',
    behavior: { longRunning: true },
    latency: 'long-running',
    resources: 'high',
    exampleInput: { action: 'compile', blueprintPath: '/Game/Blueprints/BP_TestActor', saveAfterCompile: true },
  }),
  buildRecord({
    action: 'convert_actors_to_blueprint',
    family: FAMILY,
    topics: ['convert actors to a blueprint', 'create or make a prefab from actors', 'turn placed actors into a blueprint', 'blueprint from the selected actors'],
    summary: 'Turn placed actors into a Blueprint class named name in savePath, as the editor\'s Convert Selection to Blueprint Class does (a prefab): mode harvest (default) copies every component of every actor into one Blueprint, child_actors keeps each actor whole as a Child Actor component, subclass makes a Blueprint subclass of one actor\'s class that keeps its property values. With replace (default true) the actors give way to one instance of the new Blueprint where they stood (replacedWith), one undo step; the Blueprint itself stays (delete it to take it back). Every name and the path are checked before anything is made; the Blueprint is compiled and saved.',
    whenToUse: ['A group of placed actors (a lamp post with its light, a table set) should become one reusable Blueprint.', 'One configured actor should become a Blueprint class with its settings as defaults (subclass).'],
    whenNotToUse: ['A new empty Blueprint of a parent class: use create.', 'More copies of actors in the level: use control_actor duplicate.'],
    inputProps: {
      actorNames: { type: 'array', minItems: 1, maxItems: 500, items: { type: 'string' }, description: 'The placed actors, by label or name.' },
      name: P.name,
      savePath: P.savePath,
      mode: { type: 'string', enum: ['harvest', 'child_actors', 'subclass'], description: 'harvest (default): every actor\'s components copied into one Blueprint; child_actors: each actor kept whole as a Child Actor component; subclass: one actor\'s class subclassed with its property values (exactly one actor).' },
      replace: { type: 'boolean', description: 'Replace the actors in the level with one instance of the new Blueprint (default true); false leaves them as they are.' },
    },
    required: ['actorNames', 'name', 'savePath'],
    outputProps: {
      blueprintPath: P.blueprintPath,
      mode: { type: 'string', description: 'The mode used.' },
      actors: { type: 'array', items: { type: 'string' }, description: 'The actors made into the Blueprint.' },
      components: { type: 'number', description: 'Components in the new Blueprint\'s construction script; a subclass inherits its class\'s components and adds none, so it reads 0.' },
      replacedWith: { type: 'string', description: 'The instance placed where the actors stood (replace).' },
      saved: { type: 'boolean', description: 'Whether the new Blueprint reached disk.' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: the replacement in the level, one step. Absent without replace.' },
    },
    outputRequired: ['blueprintPath'],
    effect: 'destructive',
    latency: 'interactive',
    exampleInput: { action: 'convert_actors_to_blueprint', actorNames: ['LampPost', 'LampLight'], name: 'BP_LampPost', savePath: '/Game/Blueprints' },
    exampleOutput: { success: true, blueprintPath: '/Game/Blueprints/BP_LampPost', mode: 'harvest', actors: ['LampPost', 'LampLight'], components: 3, replacedWith: 'BP_LampPost', saved: true },
  }),
];

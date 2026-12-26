/**
 * set_default targets the Class Default Object (CDO) via
 * GeneratedClass->GetDefaultObject(); if the property denotes a component,
 * the handler dereferences the component CDO. This is the only true CDO
 * fallback path; SCS template writes go through set_scs_property instead.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord } from './helpers.js';
import { P } from './properties.js';

const FAMILY = 'variables';

export const VARIABLES_METADATA_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    action: 'add_variable',
    family: FAMILY,
    topics: ['new variable', 'member variable', 'add property', 'float variable', 'bool variable', 'integer variable', 'declare variable'],
    summary: 'Add a member variable named variableName of variableType (basic types, object and class references, structs, enums, arrays, sets and maps, as variableType lists) with defaultValue, category, and the isPublic (instance editable; instanceEditable is the same flag by the editor\'s name), isReplicated, exposeOnSpawn and exposeToCinematics flags, as one undo step, then compile and save the Blueprint (saved); variable reads the flags back. A variable the Blueprint already has with that name and type is answered as there already; one of another type, or a name a parent class uses, is VARIABLE_NAME_CONFLICT, a type that resolves to nothing TYPE_RESOLUTION_FAILED, and a default its type refuses DEFAULT_NOT_APPLIED; nothing is added then.',
    whenToUse: ['A Blueprint needs a new member variable with a type and default.'],
    whenNotToUse: ['A graph-local variable is needed (use create_node with a local variable).'],
    inputProps: {
      blueprintPath: P.blueprintPath, variableName: P.variableName, variableType: P.variableType, defaultValue: P.defaultValue, category: P.category, isReplicated: P.isReplicated, isPublic: P.isPublic, instanceEditable: P.instanceEditable,
      exposeOnSpawn: { type: 'boolean', description: 'Expose on Spawn: the variable becomes an input pin on SpawnActor and Create Widget nodes for this class, set as the actor is made (before its BeginPlay). Makes it instance-editable too, as the editor does.' },
      exposeToCinematics: { type: 'boolean', description: 'Expose to Cinematics, as the variable\'s checkbox in the editor sets it: Sequencer can then key the variable on placed actors of this Blueprint. Default false.' },
    },
    required: ['blueprintPath', 'variableName', 'variableType'],
    outputProps: {
      variableName: P.variableName,
      variable: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The variable as the Blueprint holds it after the call: name, type, replicated, public (instance editable), exposeToCinematics, category and metadata. A variable that already existed is read back unchanged.' },
    },
    outputRequired: ['variableName'],
    effect: 'write',
    latency: 'interactive',
    exampleInput: { action: 'add_variable', blueprintPath: '/Game/Blueprints/BP_Test', variableName: 'Health', variableType: 'Float', defaultValue: 100, category: 'Stats', isReplicated: false, isPublic: true },
    exampleOutput: { success: true, variableName: 'Health' },
  }),
  buildRecord({
    action: 'remove_variable',
    family: FAMILY,
    summary: 'Permanently remove one or more member variables from a Blueprint, then compile and save it. Every get and set node of the variable is deleted with it, as the editor does once you confirm, leaving what they were wired to unwired; removedNodes names them. A name the Blueprint lacks removes nothing (NOT_FOUND, listing its variables).',
    whenToUse: ['A member variable must be permanently deleted.', 'Several variables must go at once: variableNames removes them under one consent, with one compile and save.'],
    whenNotToUse: ['The variable should be renamed rather than removed (use edit_variable rename_variable: its nodes follow the new name).', 'Logic still reads the variable: find its nodes first (inspect_graph) and rewire them, or they are deleted and their pins left unwired.'],
    inputProps: {
      blueprintPath: P.blueprintPath, variableName: P.variableName,
      variableNames: {
        type: 'array', items: { type: 'string' },
        description: 'Several variables to remove in one call, in place of or besides variableName. Every name must exist (any letter case), or nothing is removed and the reply lists the Blueprint\'s variables.',
      },
    },
    required: ['blueprintPath'],
    requiredOneOf: ['variableName', 'variableNames'],
    outputProps: {
      variableName: P.variableName,
      variableNames: { type: 'array', items: { type: 'string' }, description: 'Every variable removed, in the Blueprint\'s own spelling.' },
      removedNodes: { type: 'array', items: { type: 'string' }, description: 'The get and set nodes deleted with the variables, each "Graph (node <guid>)".' },
    },
    effect: 'destructive',
    behavior: { safeToRetry: false },
    latency: 'interactive',
    exampleInput: { action: 'remove_variable', blueprintPath: '/Game/Blueprints/BP_Test', variableName: 'OldStat' },
  }),
  buildRecord({
    action: 'rename_variable',
    family: FAMILY,
    topics: ['rename component', 'rename blueprint component'],
    summary: 'Rename a member variable or a component in a Blueprint; its graph nodes follow.',
    whenToUse: ['A member variable needs a new name.', 'A component (Simple Construction Script node) needs a new name.'],
    whenNotToUse: ['The variable should be removed rather than renamed.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      oldName: { type: 'string', description: 'Current name of the variable or component.' },
      newName: P.newName,
    },
    required: ['blueprintPath', 'oldName', 'newName'],
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    latency: 'interactive',
    exampleInput: { action: 'rename_variable', blueprintPath: '/Game/Blueprints/BP_Test', oldName: 'HP', newName: 'Health' },
  }),
  buildRecord({
    action: 'set_variable_type',
    family: FAMILY,
    topics: ['change variable type', 'variable type', 'make a variable a float', 'retype variable'],
    summary: 'Change a member variable\'s type, as the My Blueprint panel\'s type picker does: variableType as add_variable takes it. Its get and set nodes follow the new type and links that no longer fit are broken; the Blueprint is compiled and saved, and compiled false says what now fails (a binding or a node reading the old type). The reply gives previousType and variableType. NOT_FOUND names the Blueprint\'s variables; TYPE_RESOLUTION_FAILED changes nothing.',
    whenToUse: ['A variable must hold another type (an integer score that must become a float, an Actor reference narrowed to Pawn).'],
    whenNotToUse: ['A new variable is wanted (add_variable).', 'Only the default value changes (set_default).'],
    inputProps: { blueprintPath: P.blueprintPath, variableName: P.variableName, variableType: P.variableType },
    required: ['blueprintPath', 'variableName', 'variableType'],
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    latency: 'interactive',
    exampleInput: { action: 'set_variable_type', blueprintPath: '/Game/Blueprints/BP_Test', variableName: 'Score', variableType: 'Float' },
  }),
  buildRecord({
    action: 'set_variable_flags',
    family: FAMILY,
    topics: ['transient variable', 'savegame variable', 'save game flag', 'config variable', 'advanced display', 'deprecate variable', 'do not save variable'],
    summary: 'Set a member variable\'s Details checkboxes, as the editor sets them: transient (not saved or loaded, so a SaveGame drops it), saveGame (written by SaveGame archives of actors and objects), config (read from and saved to ini; refused on object references), advancedDisplay, deprecated. The Blueprint is compiled and saved; flags reads all five back. NOT_FOUND names the Blueprint\'s variables.',
    whenToUse: ['A variable must not be saved (transient), must be saved by a SaveGame archive (saveGame), or read from config.', 'A variable is retired (deprecated) or tucked under Advanced in the Details panel.'],
    whenNotToUse: ['Tooltip, category or replication (set_variable_metadata).', 'Instance editable or expose on spawn are chosen when the variable is added (add_variable isPublic, exposeOnSpawn).'],
    inputProps: {
      blueprintPath: P.blueprintPath, variableName: P.variableName,
      transient: { type: 'boolean', description: 'Transient: the value is never serialized.' },
      saveGame: { type: 'boolean', description: 'SaveGame: written when an archive saves only SaveGame properties.' },
      config: { type: 'boolean', description: 'Config Variable: read from the class\'s ini section.' },
      advancedDisplay: { type: 'boolean', description: 'Shown under Advanced in the Details panel.' },
      deprecated: { type: 'boolean', description: 'Deprecated: kept for loading old data, flagged where it is still used.' },
    },
    required: ['blueprintPath', 'variableName'],
    requiredOneOf: ['transient', 'saveGame', 'config', 'advancedDisplay', 'deprecated'],
    outputProps: { flags: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'transient, saveGame, config, advancedDisplay and deprecated after the call.' } },
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    latency: 'interactive',
    exampleInput: { action: 'set_variable_flags', blueprintPath: '/Game/Saves/BP_PlayerSave', variableName: 'CachedTarget', transient: true },
  }),
  buildRecord({
    action: 'set_blueprint_parent_class',
    family: FAMILY,
    topics: ['reparent blueprint', 'change blueprint parent class', 'class settings parent class', 'make a blueprint derive from another class'],
    summary: 'Reparent a Blueprint, as Class Settings\' Parent Class does: parentClass is a native class (/Script/Module.Class or a short name) or a Blueprint class path ending in _C. Its nodes are refreshed and it is compiled and saved; compiled false says what no longer fits. Refused with INVALID_PARENT_CLASS, changing nothing: a class no Blueprint can be made from, the Blueprint\'s own class or a child of it, a parent of another kind (an actor Blueprint keeps an actor parent; a Widget Blueprint is reparented with edit_widget_blueprint set_parent_class). CLASS_NOT_FOUND for a parentClass that resolves to nothing.',
    whenToUse: ['A Blueprint must derive from another class: a Character instead of a Pawn, a project base class put under existing Blueprints, a viewmodel moved off MVVMViewModelBase.'],
    whenNotToUse: ['A Widget Blueprint (edit_widget_blueprint set_parent_class).', 'A new Blueprint (create with parentClass).'],
    inputProps: { blueprintPath: P.blueprintPath, parentClass: { type: 'string', description: 'The new parent: /Script/Module.Class, a short native name (Actor, Pawn, Object), or a Blueprint class path ending in _C.' } },
    required: ['blueprintPath', 'parentClass'],
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    latency: 'interactive',
    exampleInput: { action: 'set_blueprint_parent_class', blueprintPath: '/Game/Blueprints/BP_Enemy', parentClass: '/Script/Engine.Character' },
  }),
  buildRecord({
    action: 'set_variable_metadata',
    family: FAMILY,
    summary: 'Set metadata (tooltip, category or any other key) on a Blueprint member variable.',
    whenToUse: ['Variable metadata such as tooltip or category must be updated.'],
    whenNotToUse: ['Only the default value is needed (use set_default).', 'The variable must replicate: that is a flag, not metadata (manage_networking configure_replication).'],
    inputProps: {
      blueprintPath: P.blueprintPath, variableName: P.variableName,
      metadata: { ...P.metadata, description: 'Metadata pairs for the variable: tooltip, category, ClampMin, ClampMax, ExposeOnSpawn, MultiLine or any other key the editor reads; an empty value removes the key.' },
      variableNames: {
        type: 'array', items: { type: 'string' },
        description: 'Several variables to give the same metadata in one call (one compile and save), in place of or besides variableName.',
      },
    },
    required: ['blueprintPath', 'metadata'],
    requiredOneOf: ['variableName', 'variableNames'],
    outputProps: {
      variableName: P.variableName,
      variableNames: { type: 'array', items: { type: 'string' }, description: 'Every variable that took the metadata.' },
    },
    effect: 'write',
    behavior: { idempotency: 'idempotent', safeToRetry: true },
    exampleInput: { action: 'set_variable_metadata', blueprintPath: '/Game/Blueprints/BP_Test', variableName: 'Health', metadata: { tooltip: 'Current health points', category: 'Stats' } },
  }),
  buildRecord({
    action: 'set_metadata',
    family: FAMILY,
    summary: 'Set arbitrary metadata key-value pairs on a Blueprint class, or on one member variable.',
    whenToUse: ['Freeform metadata must be attached to a Blueprint or its members.'],
    whenNotToUse: ['Several variables need the same metadata (set_variable_metadata takes variableNames).'],
    inputProps: {
      blueprintPath: P.blueprintPath, metadata: P.metadata,
      propertyName: { ...P.propertyName, description: 'A member variable to put the metadata on (as set_variable_metadata does); omitted, the keys go on the Blueprint class.' },
    },
    required: ['blueprintPath', 'metadata'],
    effect: 'write',
    behavior: { idempotency: 'idempotent', safeToRetry: true },
    exampleInput: { action: 'set_metadata', blueprintPath: '/Game/Blueprints/BP_Test', metadata: { author: 'MCP', version: '2' } },
  }),
  buildRecord({
    action: 'set_default',
    family: FAMILY,
    topics: ['default value', 'cdo default', 'variable default', 'set property default'],
    aliases: ['blueprint.set_default_value'],
    summary: 'Set a default property value on the Blueprint CDO (Class Default Object): propertyName (a variable of the Blueprint, an inherited property, or Component.Property) takes propertyValue. variableName and defaultValue, the names add_variable gives the same two things, are read as propertyName and propertyValue.',
    whenToUse: ['A default property must be set on the CDO; if the property denotes a component, the component CDO is targeted.'],
    whenNotToUse: ['An SCS component template property is the target (use set_scs_property).'],
    // variableName and defaultValue: the edit_variable family's other edits name a variable and its default so, and a
    // caller sent them to set_default first (MISSING_REQUIRED_PARAMETER propertyName).
    inputProps: { blueprintPath: P.blueprintPath, propertyName: P.propertyName, propertyValue: P.propertyValue, variableName: P.variableName, defaultValue: P.defaultValue },
    required: ['blueprintPath'],
    requiredOneOf: ['propertyName', 'variableName'],
    // The literal set_default path re-reads the CDO property after the write and
    // returns it as `value`, but only when it exports to JSON; the object path
    // returns neither value. `value` is therefore an optional output, and
    // `verifiedValue` (which no set_default path emits) is not declared.
    outputProps: {
      value: { description: 'Property value re-read from the Class Default Object after the write. Emitted on the literal path only and omitted when the value cannot be exported to JSON.' },
      instancesUpdated: { type: 'number', description: 'Placed actors (in loaded levels) that still held the old default and took the new value, as the Details panel propagates a class default; an actor that overrides the value keeps it. Save the level to keep them.' },
    },
    effect: 'write',
    behavior: { idempotency: 'idempotent', safeToRetry: true },
    exampleInput: { action: 'set_default', blueprintPath: '/Game/Blueprints/BP_Test', propertyName: 'InitialHealth', propertyValue: 100 },
    exampleOutput: { success: true, value: 100 },
  }),
];

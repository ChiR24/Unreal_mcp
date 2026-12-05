import type { CapabilityRecordSource } from '../../model.js';
import { utilityRecord, withTopics } from '../utility/utility-record-builders.js';
import { buildCoreRecord } from '../core/builder.js';

const T = 'manage_networking' as const;
const ENHANCED = ['EnhancedInput'] as const;
// The actions folded into configure_input share one availability, and enable_input_mapping works only on the local
// player of a running Play session: the fold runs outside Play and during it (input assets can be edited while
// playing, and the native handler refuses enable_input_mapping with PIE_NOT_RUNNING outside Play). Only edit made the
// gateway refuse every enable_input_mapping call before it reached the editor.
const CONFIGURE_INPUT: ReadonlySet<string> = new Set(['create_input_action', 'create_input_mapping_context', 'add_mapping', 'map_input_action',
  'set_input_trigger', 'set_input_modifier', 'enable_input_mapping']);
const i = (action: string, summary: string, params: readonly string[], required: readonly string[], outputs: readonly string[] = [], outputRequired: readonly string[] = [], enhanced = true, effect: 'read' | 'write' | 'destructive' = 'write'): CapabilityRecordSource => utilityRecord({
  tool: T, action, family: 'input', summary, params, required,
  outputs, outputRequired, plugins: enhanced ? ENHANCED : [], effect, ...(CONFIGURE_INPUT.has(action) ? { states: ['edit', 'pie'] as const } : {}),
  safeToRetry: effect === 'read', dispatchAction: 'manage_input',
});

export const NETWORKING_INPUT_RECORDS: readonly CapabilityRecordSource[] = [
  withTopics(i('create_input_action', 'Create an Enhanced Input Action asset (valueType: digital, axis1d, axis2d, or axis3d — movement/look actions need axes).', ['name', 'path', 'valueType'], ['name', 'path'], ['assetPath'], ['assetPath']), ['input action', 'enhanced input', 'new input action', 'key binding']),
  // A mapping context asset has no priority of its own; the priority is given when it is enabled.
  withTopics(i('create_input_mapping_context', 'Create an Enhanced Input Mapping Context asset; its priority is chosen when it is enabled (enable_input_mapping).', ['name', 'path'], ['name', 'path'], ['assetPath'], ['assetPath']), ['input mapping', 'mapping context', 'imc', 'key mapping', 'enhanced input mapping']),
  i('add_mapping', 'Add an Enhanced Input mapping with optional trigger and modifier types, or move one to another key (replaceKey) to remap a control with its modifiers.', ['contextPath', 'actionPath', 'key', 'triggerType', 'modifierType', 'replaceKey'], ['contextPath', 'actionPath', 'key']),
  // Enhanced Input has no per-action enable flag, so unbinding the action's keys is how an action is disabled.
  withTopics(i('remove_mapping', 'Remove an Enhanced Input mapping; removing an action\'s keys is how an input action is disabled.', ['contextPath', 'actionPath', 'key'], ['contextPath', 'actionPath'], [], [], true, 'destructive'), ['disable input action', 'unbind key', 'remove key binding']),
  i('add_legacy_action_mapping', 'Add a legacy action mapping; one with the same name, key and modifier keys (shift, ctrl, alt, cmd) is already bound and is left alone.', ['name', 'actionName', 'key', 'shift', 'ctrl', 'alt', 'cmd'], ['key'], [], [], false),
  i('remove_legacy_action_mapping', 'Remove a legacy action mapping: the one with this name, key and modifier keys (shift, ctrl, alt, cmd).', ['name', 'actionName', 'key', 'shift', 'ctrl', 'alt', 'cmd'], ['key'], [], [], false, 'destructive'),
  i('add_legacy_axis_mapping', 'Add a legacy axis mapping; one with the same name, key and scale is already bound and is left alone.', ['name', 'axisName', 'key', 'scale'], ['key'], [], [], false),
  i('remove_legacy_axis_mapping', 'Remove the legacy axis mappings of this name on this key, whatever their scale.', ['name', 'axisName', 'key', 'scale'], ['key'], [], [], false, 'destructive'),
  // Same native handler as add_mapping: mapping an action+key again redefines that mapping's trigger and modifier.
  i('map_input_action', 'Map an Enhanced Input Action to a key in a context, with an optional trigger and modifier on that mapping; mapping the same action and key again redefines it, and replaceKey moves the mapping of the action from that key to this one.', ['contextPath', 'actionPath', 'key', 'triggerType', 'modifierType', 'replaceKey'], ['contextPath', 'actionPath', 'key']),
  i('set_input_trigger', 'Add a trigger to an Enhanced Input Action; a trigger of that class already on the action is kept, not stacked.', ['actionPath', 'triggerType'], ['actionPath', 'triggerType']),
  i('set_input_modifier', 'Add a modifier to an Enhanced Input Action, or to one mapping when contextPath and key are given; a modifier of that class already there is kept, not stacked.', ['contextPath', 'actionPath', 'key', 'modifierType'], ['actionPath', 'modifierType']),
  i('enable_input_mapping', 'Enable an Enhanced Input Mapping Context on the first local player of the running Play In Editor session at priority (default 0; higher wins where mappings overlap); a context already enabled is re-added at the new priority. Outside Play In Editor it fails with PIE_NOT_RUNNING; for the packaged game, add it from the player controller BeginPlay (Add Mapping Context).', ['contextPath', 'priority'], ['contextPath']),
  // The mapping list comes back under details.mappings; searches for "key bindings" used to land on configure_input.
  withTopics(i('get_input_info', 'Read an input asset: every key mapping of an Input Mapping Context (details.mappings: key, action, triggers, modifiers) or an Input Action\'s value type and consume flag.', ['assetPath'], ['assetPath'],
    ['assetPath', 'assetClass', 'assetName', 'existsAfter', 'type', 'valueType', 'consumeInput', 'mappingCount'],
    ['assetPath', 'assetClass', 'assetName', 'existsAfter'], true, 'read'), ['key bindings', 'input mappings', 'which keys', 'game controls', 'mapping context keys', 'keys bound']),
  buildCoreRecord({
    parentTool: T, action: 'audit_input', dispatchAction: 'manage_input', domain: 'networking', family: 'input',
    summary: 'Sweep Enhanced Input for key conflicts the way the runtime resolves them: the mapping contexts and input actions under path, and the sets of contexts added together (activeSets, else read from each Blueprint\'s Add Mapping Context nodes with their Priority pins; a context added from C++ is not seen). Within a context, one key on two actions fires both (clash), unless a chord or different triggers (tap and hold) split them (trigger_split, a note); a chord whose chord action has no key never fires (broken_chord). Across a set, the higher priority\'s consuming action takes the key from the lower (shadowed), and at equal priority the winner is unspecified (tie). Also input actions no context maps (unmappedActions), a player-mappable name used by more than one action (duplicate_name) and actions with no gamepad button (no_gamepad, a note). At most 2,000 contexts and 2,000 actions under path are read (truncated says when there were more). Read-only.',
    topics: ['key conflict', 'input clash', 'same key two actions', 'shadowed input', 'mapping context priority', 'unmapped input action', 'check gamepad support'],
    whenToUse: ['Key bindings must be checked for two actions on one key, contexts that hide each other\'s keys, or actions no key reaches.'],
    whenNotToUse: ['One context\'s mappings must be read (use get_input_info) or changed (configure_input).'],
    inputProps: {
      path: { type: 'string', description: 'Content folder of the mapping contexts and input actions (default /Game).' },
      activeSets: {
        type: 'array', description: 'The sets of contexts the game adds together, each a list of {context (path or name), priority}; given, Blueprints are not read.',
        items: { type: 'array', items: { type: 'object', additionalProperties: false, properties: { context: { type: 'string' }, priority: { type: 'number' } } } },
      },
    },
    required: [],
    effect: 'read', costLatency: 'interactive', costResources: 'medium', plugins: ENHANCED,
    outputProps: {
      verdict: { type: 'string', description: 'conflicts when a finding is a defect, else clean.' },
      issues: { type: 'array', description: 'Findings: {kind, defect, key, actions[], contexts[], detail}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      defects: { type: 'number', description: 'Findings that are defects (the rest are notes).' },
      unmappedActions: { type: 'array', items: { type: 'string' }, description: 'Input actions no context maps.' },
      contextSets: { type: 'number', description: 'Sets of contexts added together that were judged.' },
      truncated: { type: 'boolean', description: 'path held more than 2,000 contexts or actions: only the first 2,000 of each were read.' },
      runTimePriority: { type: 'array', items: { type: 'string' }, description: 'Blueprint: context pairs whose AddMappingContext Priority pin is wired, so the priority is known only in play; they are left out of the sets (give activeSets to judge them).' },
      setSources: { type: 'array', items: { type: 'string' }, description: 'Where each set came from: activeSets or the Blueprint that adds it.' },
      contexts: { type: 'number', description: 'Mapping contexts read.' }, mappings: { type: 'number', description: 'Mappings read.' },
    },
    exampleInput: { action: 'audit_input', path: '/Game/Input' },
    exampleOutput: { success: true, message: '1 conflict(s) and 0 note(s) over 2 mapping context(s) and 1 set(s) added together.', verdict: 'conflicts', defects: 1 },
  }),
];

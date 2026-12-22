#!/usr/bin/env node
/**
 * manage_gas Tool Integration Tests
 * Covers all 27 actions with real captured asset paths.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TEST_FOLDER = `/Game/MCPTest/GameplayAssets/ManageGAS_${ts}`;
const blueprintName = `BP_TestGAS_${ts}`;
const attributeSetName = `BP_TestAttributes_${ts}`;
const abilityName = `BP_TestAbility_${ts}`;
const effectName = `BP_TestEffect_${ts}`;
const cueName = `BP_TestCue_${ts}`;
const attributeName = `Health_${ts}`;
const abilityTag = `Ability.Test.${ts}`;
const effectTag = `Effect.Test.${ts}`;
const cueTag = `GameplayCue.Test.${ts}`;

const testCases = [
  // === SETUP ===
  { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success' },
  {
    scenario: 'Setup: create test blueprint',
    toolName: 'manage_blueprint',
    arguments: { action: 'create', name: blueprintName, savePath: TEST_FOLDER, parentClass: 'Actor' },
    expected: 'success',
    captureResult: { key: 'blueprintPath', fromField: 'result.blueprintPath' }
  },

  // === COMPONENTS / ATTRIBUTES ===
  { scenario: 'ADD: add_ability_system_component', toolName: 'manage_gas', arguments: { action: 'add_ability_system_component', blueprintPath: '${captured:blueprintPath}', componentName: 'AbilitySystemComponent' }, expected: 'success' },
  { scenario: 'ADD: add_ability_system_component keeps the one already there', toolName: 'manage_gas', arguments: { action: 'add_ability_system_component', blueprintPath: '${captured:blueprintPath}', componentName: 'SecondASC' }, expected: 'success', assertions: [{ path: 'structuredContent.result.alreadyExists', equals: true, label: 'existing ASC kept, none doubled' }, { path: 'structuredContent.result.componentName', equals: 'AbilitySystemComponent', label: 'the existing ASC is named' }] },
  { scenario: 'CONFIG: configure_asc', toolName: 'manage_gas', arguments: { action: 'configure_asc', blueprintPath: '${captured:blueprintPath}', componentName: 'AbilitySystemComponent', replicationMode: 'Mixed' }, expected: 'success' },
  {
    scenario: 'CREATE: create_attribute_set',
    toolName: 'manage_gas',
    arguments: { action: 'create_attribute_set', name: attributeSetName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'attributeSetPath', fromField: 'result.assetPath' }
  },
  { scenario: 'ADD: add_attribute', toolName: 'manage_gas', arguments: { action: 'add_attribute', attributeSetPath: '${captured:attributeSetPath}', attributeName, defaultValue: 100 }, expected: 'success' },
  { scenario: 'ADD: add_attribute refuses a name already there', toolName: 'manage_gas', arguments: { action: 'add_attribute', attributeSetPath: '${captured:attributeSetPath}', attributeName, defaultValue: 50 }, expected: 'error|NAME_TAKEN' },
  { scenario: 'CONFIG: set_attribute_base_value', toolName: 'manage_gas', arguments: { action: 'set_attribute_base_value', attributeSetPath: '${captured:attributeSetPath}', attributeName, baseValue: 125 }, expected: 'success' },
  // An actor holds an attribute set only once its Ability System Component is given it. The engine makes the set from the
  // component's starting data, and only for an entry that names a table of starting values: one with no rows is made.
  { scenario: 'ADD: add_asc_attribute_set gives the actor its attribute set', toolName: 'manage_gas', arguments: { action: 'add_asc_attribute_set', blueprintPath: '${captured:blueprintPath}', attributeSetPath: '${captured:attributeSetPath}', componentName: 'AbilitySystemComponent' }, expected: 'success', assertions: [{ path: 'structuredContent.result.startingTableCreated', equals: true, label: 'a table of starting values was made' }, { path: 'structuredContent.result.attributeSets.0', includes: attributeSetName, label: 'the component makes the set' }, { path: 'structuredContent.result.startingRows', equals: 0, label: 'the table has no rows, so the set keeps its own values' }], captureResult: { key: 'startingTablePath', fromField: 'result.startingTablePath' } },
  { scenario: 'ADD: add_asc_attribute_set a second time changes nothing', toolName: 'manage_gas', arguments: { action: 'add_asc_attribute_set', blueprintPath: '${captured:blueprintPath}', attributeSetPath: '${captured:attributeSetPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.alreadyExists', equals: true, label: 'the set is not given twice' }] },
  { scenario: 'ADD: add_asc_attribute_set takes the table it is given', toolName: 'manage_gas', arguments: { action: 'add_asc_attribute_set', blueprintPath: '${captured:blueprintPath}', attributeSetPath: '${captured:attributeSetPath}', startingTablePath: '${captured:startingTablePath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.alreadyExists', equals: true, label: 'the table already in use is kept' }, { path: 'structuredContent.result.startingTableCreated', equals: false, label: 'no second table' }] },
  { scenario: 'ERROR: add_asc_attribute_set refuses a path that is no attribute set', toolName: 'manage_gas', arguments: { action: 'add_asc_attribute_set', blueprintPath: '${captured:blueprintPath}', attributeSetPath: '${captured:blueprintPath}' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: add_asc_attribute_set refuses a table of other rows', toolName: 'manage_gas', arguments: { action: 'add_asc_attribute_set', blueprintPath: '${captured:blueprintPath}', attributeSetPath: '${captured:attributeSetPath}', startingTablePath: '${captured:blueprintPath}' }, expected: 'error|INVALID_ARGUMENT' },

  // === GAMEPLAY ABILITY ===
  {
    scenario: 'CREATE: create_gameplay_ability',
    toolName: 'manage_gas',
    arguments: { action: 'create_gameplay_ability', name: abilityName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'abilityPath', fromField: 'result.assetPath' }
  },
  // set_ability_tags now VALIDATES tags against the project's GameplayTags registry BEFORE writing
  // anything: an unregistered tag is refused (GAMEPLAY_TAG_NOT_REGISTERED) with zero side effects.
  // Previously the same call answered success while silently writing nothing (the tag strings below
  // are Date.now()-suffixed, so they are never registered) -- the old expectation was asserting the
  // silent-failure bug. This case now asserts the refusal contract instead.
  { scenario: 'CONFIG: set_ability_tags refuses unregistered tags before writing', toolName: 'manage_gas', arguments: { action: 'set_ability_tags', abilityPath: '${captured:abilityPath}', abilityTags: [abilityTag], cancelAbilitiesWithTag: [`Ability.Cancel.${ts}`], blockAbilitiesWithTag: [`Ability.Block.${ts}`], activationRequiredTags: [`Ability.Required.${ts}`], activationBlockedTags: [`Ability.Blocked.${ts}`] }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', includes: 'GAMEPLAY_TAG_NOT_REGISTERED', label: 'unregistered tags refused, nothing written' }] },
  { scenario: 'CONFIG: set_activation_policy', toolName: 'manage_gas', arguments: { action: 'set_activation_policy', abilityPath: '${captured:abilityPath}', activationPolicy: 'ServerOnly' }, expected: 'success' },
  { scenario: 'CONFIG: set_instancing_policy', toolName: 'manage_gas', arguments: { action: 'set_instancing_policy', abilityPath: '${captured:abilityPath}', instancingPolicy: 'InstancedPerExecution' }, expected: 'success' },

  // === GAMEPLAY EFFECT ===
  {
    scenario: 'CREATE: create_gameplay_effect',
    toolName: 'manage_gas',
    arguments: { action: 'create_gameplay_effect', name: effectName, path: TEST_FOLDER, durationType: 'Instant' },
    expected: 'success',
    captureResult: { key: 'effectPath', fromField: 'result.assetPath' },
    assertions: [{ path: 'structuredContent.result.durationType', equals: 'Instant', label: 'effect duration type preserved at creation' }]
  },
  { scenario: 'CREATE: create_gameplay_effect with a duration and period', toolName: 'manage_gas', arguments: { action: 'create_gameplay_effect', name: `BP_TestTimedEffect_${ts}`, path: TEST_FOLDER, durationType: 'HasDuration', duration: 5, period: 1 }, expected: 'success' },
  { scenario: 'INFO: get_gas_info reads the duration and period back', toolName: 'manage_gas', arguments: { action: 'get_gas_info', assetPath: `${TEST_FOLDER}/BP_TestTimedEffect_${ts}` }, expected: 'success', assertions: [{ path: 'structuredContent.result.durationType', equals: 'HasDuration', label: 'the duration type, under the name create takes' }, { path: 'structuredContent.result.duration', equals: 5, label: 'how long it lasts' }, { path: 'structuredContent.result.period', equals: 1, label: 'how often it ticks' }] },
  // A duration with no durationType was taken as Instant, which has no duration.
  { scenario: 'CREATE: create_gameplay_effect from a duration alone', toolName: 'manage_gas', arguments: { action: 'create_gameplay_effect', name: `BP_TestDurationOnly_${ts}`, path: TEST_FOLDER, duration: 3 }, expected: 'success', assertions: [{ path: 'structuredContent.result.durationType', equals: 'HasDuration', label: 'a duration alone makes a timed effect' }] },
  { scenario: 'ERROR: create_gameplay_effect refuses an unknown duration policy', toolName: 'manage_gas', arguments: { action: 'create_gameplay_effect', name: `BP_TestBadPolicy_${ts}`, path: TEST_FOLDER, durationType: 'Forever' }, expected: 'error|not an allowed value' },
  { scenario: 'ERROR: create_gameplay_effect refuses a lasting effect with no duration', toolName: 'manage_gas', arguments: { action: 'create_gameplay_effect', name: `BP_TestNoDuration_${ts}`, path: TEST_FOLDER, durationType: 'HasDuration' }, expected: 'error|needs duration' },
  { scenario: 'CONFIG: set_ability_costs', toolName: 'manage_gas', arguments: { action: 'set_ability_costs', abilityPath: '${captured:abilityPath}', costEffectPath: '${captured:effectPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.costEffectAssigned', equals: true, label: 'cost effect class assigned' }] },
  // The engine refuses a cooldown effect that grants no tags (the cooldown is the tag), so the call does before writing.
  { scenario: 'ERROR: set_ability_cooldown refuses an effect that grants no tags', toolName: 'manage_gas', arguments: { action: 'set_ability_cooldown', abilityPath: '${captured:abilityPath}', cooldownEffectPath: '${captured:effectPath}' }, expected: { condition: 'error', errorPattern: 'COOLDOWN_GRANTS_NO_TAGS' } },
  { scenario: 'CONFIG: register_gameplay_tags registers the cooldown tag', toolName: 'manage_gas', arguments: { action: 'register_gameplay_tags', tags: [`Cooldown.Test.${ts}`], comment: 'MCP test cooldown' }, expected: 'success', assertions: [{ path: 'structuredContent.result.registered', includes: `Cooldown.Test.${ts}`, label: 'the tag registered' }] },
  { scenario: 'CONFIG: register_gameplay_tags again leaves it as it is', toolName: 'manage_gas', arguments: { action: 'register_gameplay_tags', tags: [`Cooldown.Test.${ts}`] }, expected: 'success', assertions: [{ path: 'structuredContent.result.alreadyRegistered', includes: `Cooldown.Test.${ts}`, label: 'already registered' }, { path: 'structuredContent.result.registered', length: 0, label: 'none added' }] },
  { scenario: 'ERROR: register_gameplay_tags refuses an invalid tag and registers none', toolName: 'manage_gas', arguments: { action: 'register_gameplay_tags', tags: [`Cooldown.Other.${ts}`, 'Bad Tag, Here'] }, expected: { condition: 'error', errorPattern: 'INVALID_ARGUMENT' } },
  { scenario: 'ERROR: an instant effect is refused granted tags', toolName: 'manage_gas', arguments: { action: 'set_effect_tags', effectPath: '${captured:effectPath}', grantedTags: [`Cooldown.Test.${ts}`] }, expected: { condition: 'error', errorPattern: 'INSTANT_EFFECT_GRANTS_NO_TAGS' }, foldTwin: false },
  { scenario: 'CONFIG: the effect lasts, as a cooldown does', toolName: 'manage_gas', arguments: { action: 'set_effect_duration', effectPath: '${captured:effectPath}', durationType: 'HasDuration', duration: 2 }, expected: 'success' },
  { scenario: 'CONFIG: the effect grants the registered tag', toolName: 'manage_gas', arguments: { action: 'set_effect_tags', effectPath: '${captured:effectPath}', grantedTags: [`Cooldown.Test.${ts}`] }, expected: 'success' },
  { scenario: 'CONFIG: set_ability_cooldown', toolName: 'manage_gas', arguments: { action: 'set_ability_cooldown', abilityPath: '${captured:abilityPath}', cooldownEffectPath: '${captured:effectPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.cooldownEffectAssigned', equals: true, label: 'cooldown effect class assigned' }] },
  { scenario: 'CONFIG: set_effect_duration', toolName: 'manage_gas', arguments: { action: 'set_effect_duration', effectPath: '${captured:effectPath}', durationType: 'HasDuration', duration: 5, period: 1 }, expected: 'success' },
  // A periodic effect also executes as it is applied unless told not to; with stacks that reset the period, every
  // application then deals an execution at once.
  { scenario: 'CONFIG: set_effect_duration turns the execution at application off', toolName: 'manage_gas', arguments: { action: 'set_effect_duration', effectPath: '${captured:effectPath}', durationType: 'HasDuration', duration: 5, period: 1, executeOnApplication: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.executeOnApplication', equals: false, label: 'read back from the compiled class' }] },
  { scenario: 'CONFIG: set_effect_duration turns it back on', toolName: 'manage_gas', arguments: { action: 'set_effect_duration', effectPath: '${captured:effectPath}', durationType: 'HasDuration', duration: 5, period: 1, executeOnApplication: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.executeOnApplication', equals: true, label: 'read back from the compiled class' }] },
  // A type left out stays the effect's own: taken as Instant, this call ended a lasting effect's duration.
  { scenario: 'CONFIG: set_effect_duration with the flag alone keeps type and duration', toolName: 'manage_gas', arguments: { action: 'set_effect_duration', effectPath: '${captured:effectPath}', executeOnApplication: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.durationType', equals: 'HasDuration', label: 'still lasts' }, { path: 'structuredContent.result.duration', equals: 5, label: 'as long as before' }] },
  // An effect's settings are class defaults, which its undo step does not hold: a script that fails after setting one names
  // the effect in notUndone and does not call itself rolled back.
  { scenario: 'ERROR: a failed script names the effect its rollback does not reach', toolName: 'system_control', arguments: { action: 'run_script', script: '(manage_gas.configure_gameplay_effect :setting "duration" :effectPath "${captured:effectPath}" :period 2)\n(expect (== 1 2))' }, expected: 'error|EXPECTATION_FAILED', assertions: [
    { path: 'structuredContent.typedError.unrealDetail.rolledBack', equals: false, label: 'not claimed rolled back' },
    { path: 'structuredContent.typedError.unrealDetail.notUndone', includes: `${TEST_FOLDER}/${effectName}`, label: 'the effect the step changed is named' },
    { path: 'structuredContent.message', includes: 'notUndone', label: 'and the message points at it' }] },
  { scenario: 'ADD: add_effect_modifier', toolName: 'manage_gas', arguments: { action: 'add_effect_modifier', effectPath: '${captured:effectPath}', attributeName, modifierOperation: 'Add', modifierMagnitude: 25, targetAttribute: attributeName }, expected: 'success' },
  // An operation it did not know became Additive without a word, so "Subtract" 10 added 10.
  { scenario: 'ERROR: add_effect_modifier refuses an unknown operation', toolName: 'manage_gas', arguments: { action: 'add_effect_modifier', effectPath: '${captured:effectPath}', attributeName, modifierOperation: 'Subtract', modifierMagnitude: 10 }, expected: 'error|not an allowed value' },
  { scenario: 'CONFIG: set_modifier_magnitude', toolName: 'manage_gas', arguments: { action: 'set_modifier_magnitude', effectPath: '${captured:effectPath}', modifierIndex: 0, magnitudeCalculationType: 'SetByCaller', modifierMagnitude: 50, setByCallerTag: `Data.Damage.${ts}` }, expected: 'success' },
  { scenario: 'ERROR: set_modifier_magnitude with no value', toolName: 'manage_gas', arguments: { action: 'set_modifier_magnitude', effectPath: '${captured:effectPath}', modifierIndex: 0 }, expected: 'error|needs modifierMagnitude' },
  { scenario: 'ADD: add_effect_execution_calculation', toolName: 'manage_gas', arguments: { action: 'add_effect_execution_calculation', effectPath: '${captured:effectPath}', calculationClass: '/Script/GameplayAbilities.GameplayEffectExecutionCalculation' }, expected: 'success' },
  // cueTag is Date.now()-suffixed and never registered: the cue is refused instead of the old silent no-op success.
  { scenario: 'ADD: add_effect_cue refuses an unregistered cue tag', toolName: 'manage_gas', arguments: { action: 'add_effect_cue', effectPath: '${captured:effectPath}', cueTag }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', includes: 'GAMEPLAY_TAG_NOT_REGISTERED', label: 'unregistered cue tag refused, nothing written' }] },
  { scenario: 'CONFIG: set_effect_stacking', toolName: 'manage_gas', arguments: { action: 'set_effect_stacking', effectPath: '${captured:effectPath}', stackingType: 'AggregateByTarget', stackLimitCount: 3, stackDurationRefreshPolicy: 'RefreshOnSuccessfulApplication', stackPeriodResetPolicy: 'ResetOnSuccessfulApplication', stackExpirationPolicy: 'RemoveSingleStackAndRefreshDuration' }, expected: 'success' },
  // The engine's defaults make every application of a stacking periodic effect an execution of its own: the reply
  // says so, with the two ways out, instead of leaving it to be found in play.
  { scenario: 'CONFIG: a stacking periodic effect that executes at every application says so', toolName: 'manage_gas', arguments: { action: 'set_effect_stacking', effectPath: '${captured:effectPath}', stackPeriodResetPolicy: 'ResetOnSuccessfulApplication' }, expected: 'success', assertions: [{ path: 'structuredContent.result.note', includes: 'NeverReset', label: 'the reply names the execution at each application' }] },
  // The tags are Date.now()-suffixed and never registered, so the call is refused before anything is written.
  { scenario: 'CONFIG: set_effect_tags refuses unregistered tags before writing', toolName: 'manage_gas', arguments: { action: 'set_effect_tags', effectPath: '${captured:effectPath}', grantedTags: [effectTag], applicationRequiredTags: [`Effect.Required.${ts}`], removalTags: [`Effect.Remove.${ts}`], immunityTags: [`Effect.Immune.${ts}`] }, expected: 'error', assertions: [{ path: 'structuredContent.errorCode', includes: 'GAMEPLAY_TAG_NOT_REGISTERED', label: 'unregistered effect tags refused, nothing written' }] },

  // === GAMEPLAY CUES / UTILITY ===
  {
    scenario: 'CREATE: create_gameplay_cue_notify',
    toolName: 'manage_gas',
    arguments: { action: 'create_gameplay_cue_notify', name: cueName, path: TEST_FOLDER, cueType: 'Static', cueTag },
    expected: 'success',
    captureResult: { key: 'cuePath', fromField: 'result.assetPath' }
  },
  // `tag` is the handler-level fallback for `tagName` (gas-special-actions.ts#handleAddTagToAsset),
  // so it needs its own case: the tagName spelling above never exercises that branch.
  // get_live_gas_state reads the Play world: in the editor world it is refused before it runs.
  { scenario: 'ERROR: get_live_gas_state outside Play', toolName: 'manage_gas', arguments: { action: 'get_live_gas_state', actorName: 'NoSuchHero_MCP', saveAs: 'mcp_before', compareWith: 'mcp_none' }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'INFO: get_gas_info', toolName: 'manage_gas', arguments: { action: 'get_gas_info', assetPath: '${captured:abilityPath}' }, expected: 'success' },
  // params envelope: clients that cannot send arbitrary top-level fields nest them
  // under `params`, which is merged with top-level arguments before routing.
  // get_gas_info requires assetPath, so a success proves the merge reached the handler.
  { scenario: 'INFO: get_gas_info via params envelope', toolName: 'manage_gas', arguments: { action: 'get_gas_info', params: { assetPath: '${captured:abilityPath}' } }, expected: 'success' },

  // === AUDIT ===
  { scenario: 'AUDIT: audit_gas judges the abilities made above', toolName: 'manage_gas', arguments: { action: 'audit_gas', path: TEST_FOLDER, startTags: ['State.Alive'], castTimes: {}, regen: { Mana: 5 }, pools: { Mana: 100, Health: 500 }, fightSeconds: 60, globalCooldown: 1, targetHealth: 500, healthAttribute: 'Health', damageAttribute: 'Damage' }, expected: 'success', assertions: [{ path: 'structuredContent.result.abilities', minLength: 1, label: 'the abilities are read' }, { path: 'structuredContent.result.truncated', equals: false, label: 'every Blueprint under the folder is read' }] },
  { scenario: 'ERROR: audit_gas on a folder with no ability', toolName: 'manage_gas', arguments: { action: 'audit_gas', path: `${TEST_FOLDER}/Empty` }, expected: 'error|NOT_FOUND' },

  // === CLEANUP ===
  { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' }
];

runToolTests('manage-gas', testCases);

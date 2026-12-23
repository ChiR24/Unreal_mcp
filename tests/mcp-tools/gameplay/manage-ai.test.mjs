#!/usr/bin/env node
/**
 * manage_ai Tool Integration Tests
 * Covers all 43 actions with real captured asset paths.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TEST_FOLDER = `/Game/MCPTest/GameplayAssets/ManageAI_${ts}`;
const testActorName = `TestAIActor_${ts}`;
const controllerName = `TestAIController_${ts}`;
const blackboardName = `TestBlackboard_${ts}`;
const aliasBlackboardName = `TestAliasBlackboard_${ts}`;
const behaviorTreeName = `TestBehaviorTree_${ts}`;
const eqsQueryName = `TestEQSQuery_${ts}`;
const stateTreeName = `TestStateTree_${ts}`;
const smartObjectName = `TestSmartObject_${ts}`;
const massConfigName = `TestMassConfig_${ts}`;
const blueprintName = `BP_TestAI_${ts}`;
const navLinkName = `BP_TestNavLink_${ts}`;
const massSpawnerName = `TestMassSpawner_${ts}`;
const blackboardKeyName = `TargetActor_${ts}`;
const moveGoalKeyName = `MoveGoal_${ts}`;
const childStateName = `Patrol_${ts}`;
// A one-node ONNX model (Relu on a float [1, 3]), sent with the import call so the test needs no file on the editor's machine.
const NN_TINY_ONNX = 'CAgSD2VuZ2luZXdpcmUtdGVzdDpEChIKAXgSAXkaBHJlbHUiBFJlbHUSBHRpbnlaEwoBeBIOCgwIARIICgIIAQoCCANiEwoBeRIOCgwIARIICgIIAQoCCANCBAoAEA0=';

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
  { scenario: 'Setup: spawn test actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: testActorName, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },

  // === CREATE / CONTROLLER ===
  {
    scenario: 'CREATE: create_ai_controller',
    toolName: 'manage_ai',
    arguments: { action: 'create_ai_controller', name: controllerName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'controllerPath', fromField: 'result.assetPath' }
  },
  {
    scenario: 'CREATE: create_blackboard_asset',
    toolName: 'manage_ai',
    arguments: { action: 'create_blackboard_asset', name: blackboardName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'blackboardPath', fromField: 'result.assetPath' }
  },
  {
    scenario: 'CREATE: create_behavior_tree',
    toolName: 'manage_ai',
    arguments: { action: 'create_behavior_tree', name: behaviorTreeName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'behaviorTreePath', fromField: 'result.assetPath' }
  },
  // The controller actions write engine nodes into the Blueprint; they used to add an empty variable and say done.
  { scenario: 'CONNECT: assign_behavior_tree', toolName: 'manage_ai', arguments: { action: 'assign_behavior_tree', controllerPath: '${captured:controllerPath}', behaviorTreePath: '${captured:behaviorTreePath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.compiled', equals: true, label: 'the variable compiles with its default' }, { path: 'structuredContent.result.variable', equals: 'DefaultBehaviorTree', label: 'a new variable, as the controller had none' }] },
  { scenario: 'CONNECT: assign_blackboard', toolName: 'manage_ai', arguments: { action: 'assign_blackboard', controllerPath: '${captured:controllerPath}', blackboardPath: '${captured:blackboardPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.propertyAssigned', equals: true, label: 'the controller holds the Blackboard' }] },
  { scenario: 'ERROR: assign_blackboard refuses a Blueprint that is no AI controller', toolName: 'manage_ai', arguments: { action: 'assign_blackboard', controllerPath: '${captured:blueprintPath}', blackboardPath: '${captured:blackboardPath}' }, expected: 'error|NOT_AI_CONTROLLER' },

  // === BLACKBOARD ===
  { scenario: 'ADD: add_blackboard_key', toolName: 'manage_ai', arguments: { action: 'add_blackboard_key', blackboardPath: '${captured:blackboardPath}', keyName: blackboardKeyName, keyType: 'Bool', isInstanceSynced: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'ADD: add_blackboard_key vector goal', toolName: 'manage_ai', arguments: { action: 'add_blackboard_key', blackboardPath: '${captured:blackboardPath}', keyName: moveGoalKeyName, keyType: 'Vector' }, expected: 'success' },
  { scenario: 'ERROR: add_blackboard_key refuses a name the Blackboard already has', toolName: 'manage_ai', arguments: { action: 'add_blackboard_key', blackboardPath: '${captured:blackboardPath}', keyName: blackboardKeyName, keyType: 'Int' }, expected: 'error|NAME_TAKEN' },
  { scenario: 'ADD: add_blackboard_key enum with its enum type', toolName: 'manage_ai', arguments: { action: 'add_blackboard_key', blackboardPath: '${captured:blackboardPath}', keyName: `Channel_${ts}`, keyType: 'Enum', enumType: '/Script/Engine.ECollisionChannel' }, expected: 'success' },
  { scenario: 'ADD: add_blackboard_key object based on Actor', toolName: 'manage_ai', arguments: { action: 'add_blackboard_key', blackboardPath: '${captured:blackboardPath}', keyName: `Chased_${ts}`, keyType: 'Object', baseObjectClass: '/Script/Engine.Actor' }, expected: 'success', assertions: [{ path: 'structuredContent.result.baseClass', equals: '/Script/Engine.Actor', label: 'the key holds actors, so a MoveTo target accepts it' }] },
  { scenario: 'CONFIG: set_key_instance_synced', toolName: 'manage_ai', arguments: { action: 'set_key_instance_synced', blackboardPath: '${captured:blackboardPath}', keyName: blackboardKeyName, isInstanceSynced: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'CONFIG: set_blackboard_value', toolName: 'manage_ai', arguments: { action: 'set_blackboard_value', blackboardPath: '${captured:blackboardPath}', keyName: blackboardKeyName, value: 'true' }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'ERROR: set_blackboard_value refuses a value the key cannot hold', toolName: 'manage_ai', arguments: { action: 'set_blackboard_value', blackboardPath: '${captured:blackboardPath}', keyName: blackboardKeyName, value: 'maybe' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CONFIG: set_blackboard_value sets a vector default', toolName: 'manage_ai', arguments: { action: 'set_blackboard_value', blackboardPath: '${captured:blackboardPath}', keyName: moveGoalKeyName, value: { x: 100, y: 200, z: 0 } }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  // A vector default sent as an array is exactly three numbers: [1, 2, 3, 4] was cut to three, ["a", "b", "c"] read as 0.
  { scenario: 'CONFIG: set_blackboard_value takes a vector as three numbers', toolName: 'manage_ai', arguments: { action: 'set_blackboard_value', blackboardPath: '${captured:blackboardPath}', keyName: moveGoalKeyName, value: [100, 200, 0] }, expected: 'success' },
  { scenario: 'ERROR: set_blackboard_value refuses a vector of four numbers', toolName: 'manage_ai', arguments: { action: 'set_blackboard_value', blackboardPath: '${captured:blackboardPath}', keyName: moveGoalKeyName, value: [1, 2, 3, 4] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'INFO: get_blackboard_value', toolName: 'manage_ai', arguments: { action: 'get_blackboard_value', blackboardPath: '${captured:blackboardPath}', keyName: blackboardKeyName }, expected: 'success' },

  // === BEHAVIOR TREE ===
  { scenario: 'ADD: add_composite_node', toolName: 'manage_ai', arguments: { action: 'add_composite_node', behaviorTreePath: '${captured:behaviorTreePath}', compositeType: 'Sequence' }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'ADD: add_composite_node named', toolName: 'manage_ai', arguments: { action: 'add_composite_node', behaviorTreePath: '${captured:behaviorTreePath}', compositeType: 'Selector', nodeName: 'RootSelector' }, expected: 'success' },
  { scenario: 'ADD: add_composite_node SimpleParallel', toolName: 'manage_ai', arguments: { action: 'add_composite_node', behaviorTreePath: '${captured:behaviorTreePath}', compositeType: 'SimpleParallel', parentNodeId: 'RootSelector' }, expected: 'success' },
  { scenario: 'ADD: add_task_node', toolName: 'manage_ai', arguments: { action: 'add_task_node', behaviorTreePath: '${captured:behaviorTreePath}', taskType: 'Wait' }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'ADD: add_task_node of a task found by its class name', toolName: 'manage_ai', arguments: { action: 'add_task_node', behaviorTreePath: '${captured:behaviorTreePath}', taskType: 'SetTagCooldown' }, expected: 'success' },
  { scenario: 'ADD: add_decorator of a decorator found by its class name', toolName: 'manage_ai', arguments: { action: 'add_decorator', behaviorTreePath: '${captured:behaviorTreePath}', decoratorType: 'CheckGameplayTagsOnActor' }, expected: 'success' },
  { scenario: 'ADD: add_decorator', toolName: 'manage_ai', arguments: { action: 'add_decorator', behaviorTreePath: '${captured:behaviorTreePath}', decoratorType: 'Blackboard' }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'ADD: add_decorator on a named node', toolName: 'manage_ai', arguments: { action: 'add_decorator', behaviorTreePath: '${captured:behaviorTreePath}', decoratorType: 'Cooldown', parentNodeId: 'RootSelector' }, expected: 'success', assertions: [{ path: 'structuredContent.result.attachedTo', equals: 'RootSelector' }, { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'ADD: add_task_node MoveTo', toolName: 'manage_ai', arguments: { action: 'add_task_node', behaviorTreePath: '${captured:behaviorTreePath}', taskType: 'MoveTo' }, expected: 'success', captureResult: { key: 'moveToNodeId', fromField: 'result.nodeId' } },
  { scenario: 'CONFIG: configure_bt_node sets a key selector by key name', toolName: 'manage_ai', arguments: { action: 'configure_bt_node', behaviorTreePath: '${captured:behaviorTreePath}', nodeId: '${captured:moveToNodeId}', properties: { BlackboardKey: moveGoalKeyName } }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'ADD: add_service', toolName: 'manage_ai', arguments: { action: 'add_service', behaviorTreePath: '${captured:behaviorTreePath}', serviceType: 'DefaultFocus' }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'ERROR: configure_bt_node refuses a call that sets nothing', toolName: 'manage_ai', arguments: { action: 'configure_bt_node', behaviorTreePath: '${captured:behaviorTreePath}', nodeId: 'Root', properties: {} }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ACTION: run_behavior_tree', toolName: 'manage_ai', arguments: { action: 'run_behavior_tree', controllerPath: '${captured:controllerPath}', behaviorTreePath: '${captured:behaviorTreePath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.compiled', equals: true, label: 'On Possess runs the tree and the Blueprint compiles' }, { path: 'structuredContent.result.variable', equals: 'DefaultBehaviorTree', label: 'it reads the variable assign_behavior_tree set' }] },
  { scenario: 'PLAYBACK: stop_behavior_tree', toolName: 'manage_ai', arguments: { action: 'stop_behavior_tree', controllerPath: '${captured:controllerPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.removed', equals: true, label: 'the run logic came out' }] },
  { scenario: 'PLAYBACK: stop_behavior_tree again finds nothing to take out', toolName: 'manage_ai', arguments: { action: 'stop_behavior_tree', controllerPath: '${captured:controllerPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.removed', equals: false, label: 'nothing was installed, and it says so' }] },
  { scenario: 'ERROR: run_behavior_tree refuses a Blueprint that is not an AI controller', toolName: 'manage_ai', arguments: { action: 'run_behavior_tree', controllerPath: '${captured:blueprintPath}', behaviorTreePath: '${captured:behaviorTreePath}' }, expected: 'error|NOT_AI_CONTROLLER' },

  // === EQS ===
  {
    scenario: 'CREATE: create_eqs_query',
    toolName: 'manage_ai',
    arguments: { action: 'create_eqs_query', name: eqsQueryName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'queryPath', fromField: 'result.assetPath' }
  },
  { scenario: 'ADD: add_eqs_generator', toolName: 'manage_ai', arguments: { action: 'add_eqs_generator', queryPath: '${captured:queryPath}', generatorType: 'ActorsOfClass', generatorSettings: { searchRadius: 600, actorClass: '/Script/Engine.Actor' } }, expected: 'success' },
  { scenario: 'ADD: add_eqs_context', toolName: 'manage_ai', arguments: { action: 'add_eqs_context', queryPath: '${captured:queryPath}', contextType: 'Querier' }, expected: 'success' },
  { scenario: 'ADD: add_eqs_test', toolName: 'manage_ai', arguments: { action: 'add_eqs_test', queryPath: '${captured:queryPath}', testType: 'Distance' }, expected: 'success' },
  { scenario: 'ADD: add_eqs_test Dot, one of the engine tests that used to fail', toolName: 'manage_ai', arguments: { action: 'add_eqs_test', queryPath: '${captured:queryPath}', testType: 'Dot' }, expected: 'success' },
  { scenario: 'ADD: add_eqs_context measures the Distance test to the querier', toolName: 'manage_ai', arguments: { action: 'add_eqs_context', queryPath: '${captured:queryPath}', contextType: 'Querier', testIndex: 0, contextProperty: 'DistanceTo' }, expected: 'success' },
  { scenario: 'ADD: add_eqs_context with a context class on the generator', toolName: 'manage_ai', arguments: { action: 'add_eqs_context', queryPath: '${captured:queryPath}', contextType: 'Custom', contextClass: '/Script/AIModule.EnvQueryContext_Querier', optionIndex: 0 }, expected: 'success' },
  { scenario: 'ERROR: add_eqs_context refuses a property the generator lacks', toolName: 'manage_ai', arguments: { action: 'add_eqs_context', queryPath: '${captured:queryPath}', contextType: 'Querier', contextProperty: 'NoSuchContextProperty' }, expected: 'error|NO_CONTEXT_PROPERTY' },
  { scenario: 'CONFIG: configure_test_scoring', toolName: 'manage_ai', arguments: { action: 'configure_test_scoring', queryPath: '${captured:queryPath}', testIndex: 0, testSettings: { scoringEquation: 'Square', clampMin: 0, clampMax: 1, filterType: 'Range', floatMin: 0, floatMax: 5000 } }, expected: 'success' },
  { scenario: 'ERROR: configure_test_scoring refuses a call that sets nothing', toolName: 'manage_ai', arguments: { action: 'configure_test_scoring', queryPath: '${captured:queryPath}', testIndex: 0 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: add_eqs_generator Donut takes its radii', toolName: 'manage_ai', arguments: { action: 'add_eqs_generator', queryPath: '${captured:queryPath}', generatorType: 'Donut', generatorSettings: { innerRadius: 200, outerRadius: 600 } }, expected: 'success' },
  { scenario: 'ERROR: add_eqs_generator refuses a setting the generator does not read', toolName: 'manage_ai', arguments: { action: 'add_eqs_generator', queryPath: '${captured:queryPath}', generatorType: 'SimpleGrid', generatorSettings: { innerRadius: 100 } }, expected: 'error|INVALID_ARGUMENT' },

  // === PERCEPTION ===
  { scenario: 'ADD: add_ai_perception_component', toolName: 'manage_ai', arguments: { action: 'add_ai_perception_component', blueprintPath: '${captured:blueprintPath}' }, expected: 'success' },
  { scenario: 'ADD: add_ai_perception_component keeps the component already there', toolName: 'manage_ai', arguments: { action: 'add_ai_perception_component', blueprintPath: '${captured:blueprintPath}' }, expected: 'success' },
  { scenario: 'CONFIG: configure_sight_config', toolName: 'manage_ai', arguments: { action: 'configure_sight_config', blueprintPath: '${captured:blueprintPath}', sightConfig: { sightRadius: 3000, loseSightRadius: 3500, peripheralVisionAngle: 90 } }, expected: 'success' },
  { scenario: 'CONFIG: configure_hearing_config', toolName: 'manage_ai', arguments: { action: 'configure_hearing_config', blueprintPath: '${captured:blueprintPath}', hearingConfig: { hearingRange: 2000 } }, expected: 'success' },
  { scenario: 'CONFIG: configure_damage_sense_config', toolName: 'manage_ai', arguments: { action: 'configure_damage_sense_config', blueprintPath: '${captured:blueprintPath}', damageConfig: { maxAge: 10 } }, expected: 'success' },
  { scenario: 'CONFIG: set_perception_team', toolName: 'manage_ai', arguments: { action: 'set_perception_team', blueprintPath: '${captured:blueprintPath}', teamId: 1 }, expected: 'success' },
  { scenario: 'ACTION: setup_perception', toolName: 'manage_ai', arguments: { action: 'setup_perception', blueprintPath: '${captured:blueprintPath}', enableSight: true, sightRadius: 2800, loseSightRadius: 3300, peripheralVisionAngle: 85, enableHearing: true, hearingRange: 1900, enableDamage: true, dominantSense: 'Sight' }, expected: 'success' },

  // === STATE TREE ===
  {
    scenario: 'CREATE: create_state_tree',
    toolName: 'manage_ai',
    arguments: { action: 'create_state_tree', name: stateTreeName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'stateTreePath', fromField: 'result.assetPath' }
  },
  { scenario: 'ADD: add_state_tree_state', toolName: 'manage_ai', arguments: { action: 'add_state_tree_state', stateTreePath: '${captured:stateTreePath}', stateName: childStateName, parentStateName: 'Root', stateType: 'State' }, expected: 'success' },
  { scenario: 'ERROR: add_state_tree_state refuses a name the tree already has', toolName: 'manage_ai', arguments: { action: 'add_state_tree_state', stateTreePath: '${captured:stateTreePath}', stateName: childStateName, parentStateName: 'Root' }, expected: 'error|NAME_TAKEN' },
  { scenario: 'ERROR: add_state_tree_state refuses an unknown state type', toolName: 'manage_ai', arguments: { action: 'add_state_tree_state', stateTreePath: '${captured:stateTreePath}', stateName: `Odd_${ts}`, stateType: 'Wobbly' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: add_state_tree_transition', toolName: 'manage_ai', arguments: { action: 'add_state_tree_transition', stateTreePath: '${captured:stateTreePath}', fromState: 'Root', toState: childStateName, triggerType: 'OnStateCompleted' }, expected: 'success' },
  { scenario: 'ERROR: add_state_tree_transition refuses an unknown trigger', toolName: 'manage_ai', arguments: { action: 'add_state_tree_transition', stateTreePath: '${captured:stateTreePath}', fromState: 'Root', toState: childStateName, triggerType: 'Whenever' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CREATE: create_state_tree with the AI controller schema', toolName: 'manage_ai', arguments: { action: 'create_state_tree', name: `${stateTreeName}_AI`, path: TEST_FOLDER, schema: 'ai' }, expected: 'success' },
  { scenario: 'ERROR: create_state_tree refuses a schema class that is no State Tree schema', toolName: 'manage_ai', arguments: { action: 'create_state_tree', name: `${stateTreeName}_Bad`, path: TEST_FOLDER, schema: '/Script/Engine.Actor' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: add_state_tree_node puts a task on a state', toolName: 'manage_ai', arguments: { action: 'add_state_tree_node', stateTreePath: '${captured:stateTreePath}', stateName: childStateName, list: 'task', nodeType: 'StateTreeDelayTask', transitionIndex: 0, properties: { Duration: 2 } }, expected: 'success', assertions: [{ path: 'structuredContent.result.nodeType', equals: 'StateTreeDelayTask', label: 'the struct added' }] },
  { scenario: 'ERROR: add_state_tree_node refuses a struct of another kind', toolName: 'manage_ai', arguments: { action: 'add_state_tree_node', stateTreePath: '${captured:stateTreePath}', list: 'evaluator', nodeType: 'StateTreeDelayTask' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: configure_state_tree_task refuses a call that sets nothing', toolName: 'manage_ai', arguments: { action: 'configure_state_tree_task', stateTreePath: '${captured:stateTreePath}', stateName: childStateName }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CONFIG: configure_state_tree_task with task properties', toolName: 'manage_ai', arguments: { action: 'configure_state_tree_task', stateTreePath: '${captured:stateTreePath}', stateName: childStateName, taskIndex: 0, taskName: 'Delay', selectionBehavior: 'TryEnterState', properties: { Duration: 1.5 } }, expected: 'success|not found' },

  // === SMART OBJECTS ===
  {
    scenario: 'CREATE: create_smart_object_definition',
    toolName: 'manage_ai',
    arguments: { action: 'create_smart_object_definition', name: smartObjectName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'definitionPath', fromField: 'result.definitionPath' }
  },
  { scenario: 'ADD: add_smart_object_slot', toolName: 'manage_ai', arguments: { action: 'add_smart_object_slot', definitionPath: '${captured:definitionPath}', offset: { x: 100, y: 0, z: 0 }, rotation: { pitch: 0, yaw: 0, roll: 0 }, enabled: true }, expected: 'success' },
  { scenario: 'CONFIG: configure_slot_behavior', toolName: 'manage_ai', arguments: { action: 'configure_slot_behavior', definitionPath: '${captured:definitionPath}', slotIndex: 0, enabled: true }, expected: 'success' },
  { scenario: 'CONFIG: configure_slot_behavior refuses an unregistered activity tag', toolName: 'manage_ai', arguments: { action: 'configure_slot_behavior', definitionPath: '${captured:definitionPath}', slotIndex: 0, activityTags: ['MCP.Test.UnregisteredTag'] }, expected: 'error' },
  { scenario: 'ERROR: configure_slot_behavior refuses a call that sets nothing', toolName: 'manage_ai', arguments: { action: 'configure_slot_behavior', definitionPath: '${captured:definitionPath}', slotIndex: 0 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: add_smart_object_component', toolName: 'manage_ai', arguments: { action: 'add_smart_object_component', blueprintPath: '${captured:blueprintPath}' }, expected: 'success' },
  { scenario: 'ERROR: add_smart_object_component refuses a component name the Blueprint has', toolName: 'manage_ai', arguments: { action: 'add_smart_object_component', blueprintPath: '${captured:blueprintPath}' }, expected: 'error|ALREADY_EXISTS' },
  { scenario: 'ERROR: add_smart_object_component refuses a definition that does not load', toolName: 'manage_ai', arguments: { action: 'add_smart_object_component', blueprintPath: '${captured:blueprintPath}', componentName: `SmartObject_${ts}`, definitionPath: `${TEST_FOLDER}/NoSuchDefinition` }, expected: 'error|NOT_FOUND' },

  // === MASS AI ===
  {
    scenario: 'CREATE: create_mass_entity_config',
    toolName: 'manage_ai',
    arguments: { action: 'create_mass_entity_config', name: massConfigName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'configPath', fromField: 'result.configPath' }
  },
  { scenario: 'ERROR: configure_mass_entity refuses a call that sets nothing', toolName: 'manage_ai', arguments: { action: 'configure_mass_entity', configPath: '${captured:configPath}' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: configure_mass_entity refuses a config as its own parent', toolName: 'manage_ai', arguments: { action: 'configure_mass_entity', configPath: '${captured:configPath}', parentConfigPath: '${captured:configPath}', traitIndex: 0, traitClass: 'MassMovementTrait', properties: {} }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CONFIG: configure_mass_entity adds a trait the new config lacks', toolName: 'manage_ai', arguments: { action: 'configure_mass_entity', configPath: '${captured:configPath}', traitClass: 'MassMovementTrait' }, expected: 'success' },
  { scenario: 'ERROR: configure_mass_entity refuses a traitClass that is no Mass trait', toolName: 'manage_ai', arguments: { action: 'configure_mass_entity', configPath: '${captured:configPath}', traitClass: 'StaticMeshActor' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: add_mass_spawner places a spawner', toolName: 'manage_ai', arguments: { action: 'add_mass_spawner', configPath: '${captured:configPath}', queryPath: '${captured:queryPath}', actorName: massSpawnerName, spawnCount: 10, location: { x: 0, y: 400, z: 100 } }, expected: 'success' },
  { scenario: 'ERROR: add_mass_spawner refuses a label already in the level', toolName: 'manage_ai', arguments: { action: 'add_mass_spawner', configPath: '${captured:configPath}', queryPath: '${captured:queryPath}', actorName: massSpawnerName }, expected: 'error|NAME_TAKEN' },
  { scenario: 'ERROR: add_mass_spawner refuses a query path that is no Environment Query', toolName: 'manage_ai', arguments: { action: 'add_mass_spawner', configPath: '${captured:configPath}', queryPath: '${captured:configPath}' }, expected: 'error|TYPE_MISMATCH' },

  // === UTILITY / ALIASES ===
  // prove_reachable reads a Character's movement: a class that is none is refused before anything is sampled.
  { scenario: 'ERROR: prove_reachable refuses a pawn class that is no Character', toolName: 'manage_ai', arguments: { action: 'prove_reachable', goals: [[0, 0, 0]], from: [100, 0, 0], pawnClass: '/Script/Engine.Actor', budgetMs: 1000, maxCells: 500 }, expected: 'error|NOT_A_CHARACTER' },
  // get_live_ai_state reads the Play world: in the editor world it is refused before it runs.
  { scenario: 'ERROR: get_live_ai_state outside Play', toolName: 'manage_ai', arguments: { action: 'get_live_ai_state', actorName: 'NoSuchAI_MCP' }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'INFO: get_ai_info', toolName: 'manage_ai', arguments: { action: 'get_ai_info', controllerPath: '${captured:controllerPath}' }, expected: 'success' },
  // `params` is the gateway passthrough merged into top-level arguments by
  // consolidated-call-utils.ts for clients that cannot send arbitrary top-level
  // fields; this case proves the merged form reaches the handler identically.
  { scenario: 'INFO: get_ai_info via params passthrough', toolName: 'manage_ai', arguments: { action: 'get_ai_info', params: { controllerPath: '${captured:controllerPath}' } }, expected: 'success' },
  {
    scenario: 'CREATE: create_blackboard',
    toolName: 'manage_ai',
    arguments: { action: 'create_blackboard', name: aliasBlackboardName, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'aliasBlackboardPath', fromField: 'result.blackboardPath' }
  },
  {
    scenario: 'CREATE: create_nav_link_proxy',
    toolName: 'manage_ai',
    arguments: {
      action: 'create_nav_link_proxy',
      actorName: navLinkName,
      location: { x: 250, y: 0, z: 100 },
      startPoint: { x: -100, y: 0, z: 0 },
      endPoint: { x: 100, y: 0, z: 0 },
      direction: 'BothWays'
    },
    expected: 'success',
    captureResult: { key: 'navLinkPath', fromField: 'result.actorPath' }
  },
  { scenario: 'CONFIG: set_focus on the player', toolName: 'manage_ai', arguments: { action: 'set_focus', controllerPath: '${captured:controllerPath}', focusPlayer: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.compiled', equals: true, label: 'the Tick logic compiles' }, { path: 'structuredContent.result.focusTarget', equals: 'player', label: 'the player is the target' }] },
  { scenario: 'CONFIG: set_focus on a tag replaces the player target', toolName: 'manage_ai', arguments: { action: 'set_focus', controllerPath: '${captured:controllerPath}', focusTag: 'FocusTarget' }, expected: 'success', assertions: [{ path: 'structuredContent.result.previousRemoved', gte: 1, label: 'the player logic was taken out first' }] },
  { scenario: 'ERROR: set_focus refuses two targets', toolName: 'manage_ai', arguments: { action: 'set_focus', controllerPath: '${captured:controllerPath}', focusPlayer: true, focusTag: 'FocusTarget' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'DELETE: clear_focus', toolName: 'manage_ai', arguments: { action: 'clear_focus', controllerPath: '${captured:controllerPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.removed', equals: true, label: 'the focus logic came out' }] },

  // === VERIFY ===
  { scenario: 'VERIFY: verify_quests proves a key-and-gate chain finishable in every order', toolName: 'manage_ai', arguments: { action: 'verify_quests', quests: [{ name: 'FindKey', grants: ['Key'] }, { name: 'OpenGate', requires: ['Key'], grants: ['GateOpen'] }, { name: 'Escape', requires: ['GateOpen', 'Map'] }], startFacts: ['Map'], maxStates: 100000 }, expected: 'success', assertions: [{ path: 'structuredContent.result.verdict', equals: 'sound', label: 'every required quest can be finished' }, { path: 'structuredContent.result.exhausted', equals: true, label: 'the search finished' }] },
  { scenario: 'VERIFY: verify_quests finds the quest a choice locks out', toolName: 'manage_ai', arguments: { action: 'verify_quests', quests: [{ name: 'SideWithA', forbids: ['SidedB'], grants: ['SidedA'] }, { name: 'SideWithB', forbids: ['SidedA'], grants: ['SidedB'] }, { name: 'FinaleA', requires: ['SidedA'] }, { name: 'FinaleB', requires: ['SidedB'] }] }, expected: 'success', assertions: [{ path: 'structuredContent.result.verdict', equals: 'issues', label: 'one side strands the other finale' }] },
  { scenario: 'Setup: a row struct for quests read from a table', toolName: 'manage_asset', arguments: { action: 'create_row_struct', name: `S_Quest_${ts}`, path: TEST_FOLDER, save: true }, expected: 'success', captureResult: { key: 'questStruct', fromField: 'receipt.changes.0' } },
  { scenario: 'Setup: a quest table', toolName: 'manage_asset', arguments: { action: 'create_data_table', name: `DT_Quests_${ts}`, path: TEST_FOLDER, rowStructPath: '${captured:questStruct}', save: true }, expected: 'success', captureResult: { key: 'questTable', fromField: 'receipt.changes.0' } },
  { scenario: 'Setup: a quest row', toolName: 'manage_asset', arguments: { action: 'add_data_table_row', dataTablePath: '${captured:questTable}', rowName: 'Tutorial', rowData: {}, save: true }, expected: 'success' },
  { scenario: 'VERIFY: verify_quests reads quests from a Data Table\'s rows', toolName: 'manage_ai', arguments: { action: 'verify_quests', dataTable: '${captured:questTable}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.quests', length: 1, label: 'the row is a quest' }] },
  { scenario: 'ERROR: verify_quests with neither quests nor a table', toolName: 'manage_ai', arguments: { action: 'verify_quests', startFacts: ['Map'] }, expected: 'error|MISSING_REQUIRED_ONEOF' },
  { scenario: 'Setup: a second child under Root, which selection never reaches past the first', toolName: 'manage_ai', arguments: { action: 'add_state_tree_state', stateTreePath: '${captured:stateTreePath}', stateName: `Orphan_${ts}`, parentStateName: 'Root', stateType: 'State' }, expected: 'success' },
  { scenario: 'VERIFY: verify_state_tree finds the child no play selects', toolName: 'manage_ai', arguments: { action: 'verify_state_tree', stateTreePath: '${captured:stateTreePath}', maxStates: 100000 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.unreachable', includes: `Orphan_${ts}`, label: 'the second child is unreachable' },
    { path: 'structuredContent.result.exhausted', equals: true, label: 'the search finished' },
  ] },
  { scenario: 'ERROR: verify_state_tree on a State Tree that does not exist', toolName: 'manage_ai', arguments: { action: 'verify_state_tree', stateTreePath: `${TEST_FOLDER}/ST_NoSuchTree`, maxStates: 100000 }, expected: 'error|NOT_FOUND' },

  // === CLEANUP ===
  { scenario: 'Cleanup: delete test actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: testActorName }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete mass spawner', toolName: 'control_actor', arguments: { action: 'delete', actorName: massSpawnerName }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' }
];

// === BEHAVIOR TREE GRAPH ACTIONS ===
{
  /**
   * manage_ai behavior tree action integration tests
   * Covers all 6 actions with proper setup/teardown sequencing.
   */

  const TEST_FOLDER = '/Game/MCPTest/GameplayAssets';
  const ts = Date.now();
  const behaviorTreeName = `BT_Test_${ts}`;

  testCases.push(
    // === SETUP ===
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },

    // === ACTION ===
    {
      scenario: 'ACTION: create',
      toolName: 'manage_ai',
      arguments: { action: 'create', name: behaviorTreeName, savePath: TEST_FOLDER },
      expected: 'success',
      captureResult: { key: 'behaviorTreePath', fromField: 'result.assetPath' }
    },
    // The graph route builds a tree from nothing, as the editor does: nodes first, then the Root node linked to a
    // composite. A tree with no root composite was refused ("requires UE 5.3+" on every version).
    // === ADD ===
    {
      scenario: 'ADD: add sequence node',
      assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }],
      toolName: 'manage_ai',
      arguments: { action: 'add_node', assetPath: '${captured:behaviorTreePath}', nodeType: 'Sequence', x: 0, y: 0 },
      expected: 'success',
      captureResult: { key: 'sequenceNodeId', fromField: 'result.nodeId' }
    },
    {
      scenario: 'ADD: add wait task node',
      toolName: 'manage_ai',
      arguments: { action: 'add_node', assetPath: '${captured:behaviorTreePath}', nodeType: 'Wait', x: 300, y: 120 },
      expected: 'success',
      captureResult: { key: 'waitNodeId', fromField: 'result.nodeId' }
    },
    // === CONNECT ===
    {
      scenario: 'CONNECT: the Root node to the Sequence makes it the tree root',
      toolName: 'manage_ai',
      arguments: {
        action: 'connect_nodes',
        assetPath: '${captured:behaviorTreePath}',
        parentNodeId: 'BehaviorTreeGraphNode_Root_0',
        childNodeId: '${captured:sequenceNodeId}'
      },
      expected: 'success'
    },
    {
      scenario: 'CONNECT: undo takes the root link back in one step',
      toolName: 'control_editor',
      arguments: { action: 'undo' },
      expected: 'success',
      assertions: [{ path: 'structuredContent.result.transaction', equals: 'Connect Behavior Tree Nodes', label: 'the link was the step undone' }]
    },
    {
      scenario: 'CONNECT: redo links it again',
      toolName: 'control_editor',
      arguments: { action: 'redo' },
      expected: 'success',
      // A twin would redo a second time with nothing left to redo.
      foldTwin: false,
      assertions: [{ path: 'structuredContent.result.transaction', equals: 'Connect Behavior Tree Nodes', label: 'the link is redone' }]
    },
    {
      scenario: 'CONNECT: connect_nodes',
      assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }],
      toolName: 'manage_ai',
      arguments: {
        action: 'connect_nodes',
        assetPath: '${captured:behaviorTreePath}',
        parentNodeId: '${captured:sequenceNodeId}',
        childNodeId: '${captured:waitNodeId}'
      },
      expected: 'success'
    },
    // === CONFIG ===
    {
      scenario: 'CONFIG: set_node_properties',
      assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }],
      toolName: 'manage_ai',
      arguments: {
        action: 'set_node_properties',
        assetPath: '${captured:behaviorTreePath}',
        nodeId: '${captured:waitNodeId}',
        comment: 'MCP behavior tree live test node',
        properties: { WaitTime: 1.0 }
      },
      expected: 'success'
    },
    // The graph route reads the tree as assetPath or behaviorTreePath (ReadBehaviorTreePath); every variant declares both.
    {
      scenario: 'CONFIG: set_node_properties names the tree as behaviorTreePath',
      toolName: 'manage_ai',
      arguments: {
        action: 'set_node_properties',
        behaviorTreePath: '${captured:behaviorTreePath}',
        nodeId: '${captured:waitNodeId}',
        comment: 'MCP behavior tree test node, named by behaviorTreePath'
      },
      expected: 'success'
    },
    // A call that sets nothing (a property the node lacks) is refused instead of answering success.
    {
      scenario: 'ERROR: set_node_properties refuses a call that sets nothing',
      toolName: 'manage_ai',
      arguments: { action: 'set_node_properties', assetPath: '${captured:behaviorTreePath}', nodeId: '${captured:waitNodeId}', properties: { NoSuchProperty: 1 } },
      expected: 'error|PROPERTY_NOT_FOUND'
    },
    // Properties go through the import configure_bt_node uses (WaitTime is a struct from 5.5); one the node lacks is
    // skipped and named instead of failing the call.
    {
      scenario: 'CONFIG: set_node_properties sets a struct property and skips one the node lacks',
      toolName: 'manage_ai',
      arguments: { action: 'set_node_properties', assetPath: '${captured:behaviorTreePath}', nodeId: '${captured:waitNodeId}', properties: { WaitTime: 2.0, NoSuchProperty: 1 } },
      expected: 'success'
    },
    // === ACTION ===
    {
      scenario: 'ACTION: break_connections',
      assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }],
      toolName: 'manage_ai',
      arguments: { action: 'break_connections', assetPath: '${captured:behaviorTreePath}', nodeId: '${captured:sequenceNodeId}' },
      expected: 'success'
    },
    // === DELETE ===
    {
      scenario: 'DELETE: remove_node',
      assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }],
      toolName: 'manage_ai',
      arguments: { action: 'remove_node', assetPath: '${captured:behaviorTreePath}', nodeId: '${captured:waitNodeId}' },
      expected: 'success'
    },

    // === CLEANUP ===
    { scenario: 'Cleanup: delete behavior tree', toolName: 'manage_asset', arguments: { action: 'delete', path: `${TEST_FOLDER}/${behaviorTreeName}`, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
  );
}

// === NAVIGATION ACTIONS ===
{
  /**
   * manage_ai navigation action integration tests
   * Covers all 12 actions with proper setup/teardown sequencing.
   */

  const ts = Date.now();
  const TEST_FOLDER = `/Game/MCPTest/WorldAssets_${ts}`;
  const NAV_BLUEPRINT = `BP_NavTest_${ts}`;
  const NAV_ACTOR = `NavTestActor_${ts}`;
  const NAV_LINK = `TestNavLinkProxy_${ts}`;
  const SMART_LINK = `TestSmartLink_${ts}`;
  const NAV_MODIFIER = `NavModifier_${ts}`;
  const NAV_VOLUME = `NavModifierVolume_${ts}`;
  const OBSTACLE_AREA = '/Script/NavigationSystem.NavArea_Obstacle';
  // get_navigation_path: an open floor with a walled room on it, far from everything else.
  const PATH_TAG = `MCPPathTag_${ts}`;
  const PATH_BOUNDS = `MCP_PathBounds_${ts}`;
  // The nav settings live on the level's RecastNavMesh: a floor and bounds of the suite's own give it one to configure.
  const CONFIG_TAG = `MCPNavConfigTag_${ts}`;
  const CONFIG_BOUNDS = `MCP_NavConfigBounds_${ts}`;
  const PATH_MARK = `MCP_PathMark_${ts}`;
  const wall = (side, x, y, sx, sy) => ({ actorName: `MCP_PathWall${side}_${ts}`, location: { x, y, z: 150 }, scale: [sx, sy, 3] });
  // analyze_level_layout: floor slabs far from everything else, read as spaces. A 10 m room joined by a 3 m wide
  // corridor to an 8 m room with a 2 x 3 m alcove off it, and a 6 m room 4 m away that nothing joins.
  const LAYOUT_TAG = `MCPLayoutTag_${ts}`;
  const LAYOUT_BOUNDS = `MCP_LayoutBounds_${ts}`;
  const LAYOUT_START = `MCP_LayoutStart_${ts}`;
  const LAYOUT_GOAL = `MCP_LayoutGoal_${ts}`;
  const LO = -34000;
  const slab = (name, x0, y0, x1, y1) => ({ actorName: `MCP_Layout${name}_${ts}`, location: { x: LO + (x0 + x1) / 2, y: LO + (y0 + y1) / 2, z: -10 }, scale: [(x1 - x0) / 100, (y1 - y0) / 100, 0.2] });
  const LAYOUT_BOX = { center: { x: LO + 1800, y: LO + 500, z: 0 }, extent: { x: 1900, y: 600, z: 200 } };
  // verify_lock_and_key: a 20 x 10 m floor far from everything else. A 3 m wall at x 1000 parts the hall (x 0 to 1000)
  // from two rooms a wall at y 500 parts: room A (the dead end, y 500 to 1000) behind door A, room B (the goal, y 0 to
  // 500) behind door B; each door fills a 2 m gap in the wall. The key lies in the hall, and a pillar stands in it.
  const LOCKS_TAG = `MCPLocksTag_${ts}`;
  const KO = 52000;
  const locksName = (name) => `MCP_Locks${name}_${ts}`;
  const block = (name, x0, y0, x1, y1, z1 = 300) => ({ actorName: locksName(name), location: { x: KO + (x0 + x1) / 2, y: KO + (y0 + y1) / 2, z: z1 / 2 }, scale: [(x1 - x0) / 100, (y1 - y0) / 100, z1 / 100] });
  const point = (name, x, y) => ({ actorName: locksName(name), classPath: '/Script/Engine.TargetPoint', location: { x: KO + x, y: KO + y, z: 50 } });
  const FLOW_TAG = `MCPFlowTag_${ts}`;
  const FO = 70000;
  const flowName = (name) => `MCP_Flow${name}_${ts}`;
  const FLOW_BOUNDS = flowName('Bounds');
  const FLOW_FIELD = flowName('Field');
  const RACE_TAG = `MCPRaceTag_${ts}`;
  const RO = 90000;
  const raceName = (name) => `MCP_Race${name}_${ts}`;
  const RACE_TRACK = raceName('Track');
  const CROWD_TAG = `MCPCrowdTag_${ts}`;
  const CO = 110000;
  const PARKOUR_TAG = `MCPParkourTag_${ts}`;
  const PK = 130000;
  const parkourName = (name) => `MCP_Parkour${name}_${ts}`;
  const PARKOUR_RUNNER = `${TEST_FOLDER}/BP_ParkourRunner_${ts}`;
  const PARKOUR = `Pk${ts}`;
  const PLAYTEST_TAG = `MCPPlaytestTag_${ts}`;
  const PT = 150000;
  const playtestName = (name) => `MCP_Playtest${name}_${ts}`;
  const crowdName = (name) => `MCP_Crowd${name}_${ts}`;
  const CROWD = crowdName('Day');
  const CROWD_OBJECTS = [crowdName('Cafe'), crowdName('Bench')];
  const CROWD_HOME = [CO, CO + 1500, 0];
  const CROWD_DAY = [{ activity: 'Crowd.Eat', from: 12, to: 13, agents: 4 }, { activity: 'Crowd.Rest', from: 17, to: 19, agents: 3 }];
  const LOCKS_CALL = { action: 'verify_lock_and_key', pawnClass: '/Script/Engine.Character', startActor: locksName('Start'), goals: [locksName('Goal')], budgetMs: 8000, maxCells: 20000, maxStates: 100000 };

  testCases.push(
    // === SETUP ===
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'Setup: create navigation blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: NAV_BLUEPRINT, savePath: TEST_FOLDER, parentClass: 'Actor' }, expected: 'success', captureResult: { key: 'navBlueprintPath', fromField: 'result.blueprintPath' } },
    { scenario: 'Setup: a floor of its own for the level nav mesh', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `MCP_NavConfigFloor_${ts}`, location: { x: 20000, y: -20000, z: -50 }, scale: { x: 10, y: 10, z: 1 }, tags: [CONFIG_TAG] }, expected: 'success' },
    { scenario: 'Setup: nav mesh bounds over it', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: CONFIG_BOUNDS, location: { x: 20000, y: -20000, z: 0 }, extent: { x: 600, y: 600, z: 300 } }, expected: 'success' },
    { scenario: 'Setup: the nav mesh built there', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success' },
    // === CONFIG ===
    { scenario: 'CONFIG: configure_nav_mesh_settings', toolName: 'manage_ai', arguments: {"action": "configure_nav_mesh_settings", "cellSize": 19, "cellHeight": 10, "tileSizeUU": 1000, "minRegionArea": 0, "mergeRegionSize": 400, "maxSimplificationError": 1.3}, expected: 'success' },
    { scenario: 'CONFIG: set_nav_agent_properties', toolName: 'manage_ai', arguments: {"action": "set_nav_agent_properties", "agentRadius": 35, "agentHeight": 144, "agentStepHeight": 35, "agentMaxSlope": 44}, expected: 'success' },
    { scenario: 'ERROR: configure_nav_mesh_settings refuses a cell size the engine does not take', toolName: 'manage_ai', arguments: {"action": "configure_nav_mesh_settings", "cellSize": 0}, expected: 'error' },
    { scenario: 'ERROR: set_nav_agent_properties refuses a slope past 89 degrees', toolName: 'manage_ai', arguments: {"action": "set_nav_agent_properties", "agentMaxSlope": 95}, expected: 'error' },
    // === ACTION ===
    { scenario: 'ACTION: rebuild_navigation', toolName: 'manage_ai', arguments: {"action": "rebuild_navigation"}, expected: 'success' },
    { scenario: 'Cleanup: the nav config floor', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: CONFIG_TAG }, expected: 'success|not found' },
    { scenario: 'Cleanup: the nav config bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: CONFIG_BOUNDS }, expected: 'success|not found' },
    // === CREATE ===
    { scenario: 'CREATE: create_nav_modifier_component', toolName: 'manage_ai', arguments: {"action": "create_nav_modifier_component", "blueprintPath": "${captured:navBlueprintPath}", "componentName": NAV_MODIFIER, "areaClass": OBSTACLE_AREA, "failsafeExtent": {"x": 120, "y": 80, "z": 60}, "save": true}, expected: 'success' },
    { scenario: 'Setup: spawn nav test actor', toolName: 'control_actor', arguments: { action: 'spawn_blueprint', blueprintPath: '${captured:navBlueprintPath}', actorName: NAV_ACTOR, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
    // === CONFIG ===
    { scenario: 'CONFIG: set_nav_area_class', toolName: 'manage_ai', arguments: {"action": "set_nav_area_class", "actorName": NAV_ACTOR, "areaClass": OBSTACLE_AREA, "componentName": NAV_MODIFIER}, expected: 'success' },
    { scenario: 'CREATE: create_nav_modifier_component on a placed actor', toolName: 'manage_ai', arguments: { action: 'create_nav_modifier_component', actorName: NAV_ACTOR, componentName: `NavModifierInstance_${ts}`, areaClass: OBSTACLE_AREA }, expected: 'success' },
    { scenario: 'CREATE: create_nav_modifier places a volume without a Blueprint', toolName: 'manage_ai', arguments: { action: 'create_nav_modifier', actorName: NAV_VOLUME, location: { x: 0, y: 400, z: 0 }, extent: { x: 150, y: 150, z: 100 }, areaClass: OBSTACLE_AREA }, expected: 'success' },
    { scenario: 'CONFIG: configure_nav_area_cost', toolName: 'manage_ai', arguments: {"action": "configure_nav_area_cost", "areaClass": OBSTACLE_AREA, "areaCost": 1.0, "fixedAreaEnteringCost": 0}, expected: 'success' },
    // === CREATE ===
    { scenario: 'CREATE: create_nav_link_proxy', toolName: 'manage_ai', arguments: {"action": "create_nav_link_proxy", "actorName": NAV_LINK, "location": {"x": 0, "y": 0, "z": 100}, "startPoint": {"x": -100, "y": 0, "z": 0}, "endPoint": {"x": 100, "y": 0, "z": 0}, "direction": "BothWays"}, expected: 'success' },
    { scenario: 'ERROR: create_nav_link_proxy refuses a label already in the level', toolName: 'manage_ai', arguments: {"action": "create_nav_link_proxy", "actorName": NAV_LINK, "location": {"x": 0, "y": 0, "z": 100}, "startPoint": {"x": -100, "y": 0, "z": 0}, "endPoint": {"x": 100, "y": 0, "z": 0}}, expected: 'error|NAME_TAKEN' },
    // === CONFIG ===
    { scenario: 'CONFIG: configure_nav_link', toolName: 'manage_ai', arguments: {"action": "configure_nav_link", "actorName": NAV_LINK, "snapRadius": 30}, expected: 'success' },
    { scenario: 'ERROR: configure_nav_link refuses a call that sets nothing', toolName: 'manage_ai', arguments: { action: 'configure_nav_link', actorName: NAV_LINK }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'CONFIG: configure_nav_link direction alone', toolName: 'manage_ai', arguments: { action: 'configure_nav_link', actorName: NAV_LINK, direction: 'LeftToRight' }, expected: 'success' },
    { scenario: 'CONFIG: set_nav_link_type', toolName: 'manage_ai', arguments: {"action": "set_nav_link_type", "actorName": NAV_LINK, "linkType": "smart"}, expected: 'success' },
    // === CREATE ===
    { scenario: 'CREATE: create_smart_link', toolName: 'manage_ai', arguments: {"action": "create_smart_link", "actorName": SMART_LINK, "location": {"x": 0, "y": 200, "z": 100}, "startPoint": {"x": -100, "y": 0, "z": 0}, "endPoint": {"x": 100, "y": 0, "z": 0}, "direction": "BothWays"}, expected: 'success' },
    // === CONFIG ===
    { scenario: 'CONFIG: configure_smart_link_behavior', toolName: 'manage_ai', arguments: {"action": "configure_smart_link_behavior", "actorName": SMART_LINK, "linkEnabled": true, "enabledAreaClass": "/Script/NavigationSystem.NavArea_Default", "disabledAreaClass": "/Script/NavigationSystem.NavArea_Null", "broadcastRadius": 900, "broadcastInterval": 0, "bCreateBoxObstacle": true, "obstacleAreaClass": "/Script/NavigationSystem.NavArea_Null", "obstacleExtent": {"x": 75, "y": 50, "z": 40}, "obstacleOffset": {"x": 0, "y": 0, "z": 20}}, expected: 'success' },
    { scenario: 'ERROR: configure_smart_link_behavior refuses an area class that does not load', toolName: 'manage_ai', arguments: { action: 'configure_smart_link_behavior', actorName: SMART_LINK, enabledAreaClass: '/Script/NavigationSystem.NoSuchNavArea' }, expected: 'error|INVALID_AREA_CLASS' },
    // === INFO ===
    { scenario: 'INFO: get_navigation_info', toolName: 'manage_ai', arguments: {"action": "get_navigation_info"}, expected: 'success' },
    { scenario: 'Setup: a floor with a closed room on it, and a marker', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [PATH_TAG] }, actors: [
      { actorName: `MCP_PathFloor_${ts}`, location: { x: 34000, y: 34000, z: -10 }, scale: [20, 20, 0.2] },
      wall('N', 34600, 34760, 3.4, 0.2), wall('S', 34600, 34440, 3.4, 0.2), wall('E', 34760, 34600, 0.2, 3.4), wall('W', 34440, 34600, 0.2, 3.4),
      { actorName: PATH_MARK, classPath: '/Script/Engine.TargetPoint', location: { x: 33300, y: 33300, z: 50 } },
    ] }, expected: 'success' },
    { scenario: 'Setup: nav mesh bounds around the floor', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: PATH_BOUNDS, location: { x: 34000, y: 34000, z: 0 }, extent: { x: 1100, y: 1100, z: 400 } }, expected: 'success' },
    { scenario: 'Setup: build the nav mesh', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success' },
    { scenario: 'READ: a path across the open floor', toolName: 'manage_ai', arguments: { action: 'get_navigation_path', from: { x: 33200, y: 33200, z: 20 }, to: { x: 33200, y: 34800, z: 20 } }, expected: 'success', assertions: [
      { path: 'structuredContent.result.reachable', equals: true, label: 'the open floor connects' },
      { path: 'structuredContent.result.reason', equals: 'ok', label: 'reason ok' },
    ] },
    { scenario: 'READ: no full path into the closed room', toolName: 'manage_ai', arguments: { action: 'get_navigation_path', fromActor: PATH_MARK, to: { x: 34600, y: 34600, z: 20 }, projectExtent: { x: 50, y: 50, z: 250 } }, expected: 'success', assertions: [
      { path: 'structuredContent.result.reachable', equals: false, label: 'the walls close it off' },
    ] },
    { scenario: 'READ: a goal high above the floor is off the nav mesh', toolName: 'manage_ai', arguments: { action: 'get_navigation_path', from: { x: 33200, y: 33200, z: 20 }, to: { x: 33200, y: 33200, z: 3000 } }, expected: 'success', assertions: [
      { path: 'structuredContent.result.reason', equals: 'goal_off_navmesh', label: 'nothing walkable near the goal' },
    ] },
    { scenario: 'ERROR: get_navigation_path needs a goal', toolName: 'manage_ai', arguments: { action: 'get_navigation_path', from: { x: 33200, y: 33200, z: 20 } }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: get_navigation_path with an actor not in the level', toolName: 'manage_ai', arguments: { action: 'get_navigation_path', from: { x: 33200, y: 33200, z: 20 }, toActor: `MCP_NoSuchActor_${ts}` }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'Cleanup: the path scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: PATH_TAG }, expected: 'success|not found' },
    { scenario: 'Cleanup: the path nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: PATH_BOUNDS }, expected: 'success|not found' },
    { scenario: 'Setup: two rooms, a corridor, an alcove and a room nothing joins', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [LAYOUT_TAG] }, actors: [
      slab('RoomA', 0, 0, 1000, 1000), slab('Corridor', 1000, 350, 1600, 650), slab('RoomB', 1600, 100, 2400, 900), slab('Alcove', 2400, 600, 2800, 900), slab('Island', 3000, 200, 3600, 800),
      { actorName: LAYOUT_START, classPath: '/Script/Engine.TargetPoint', location: { x: LO + 300, y: LO + 500, z: 50 } },
      { actorName: LAYOUT_GOAL, classPath: '/Script/Engine.TargetPoint', location: { x: LO + 2500, y: LO + 800, z: 50 } },
    ] }, expected: 'success' },
    { scenario: 'Setup: nav mesh bounds around the slabs', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: LAYOUT_BOUNDS, location: { x: LO + 1800, y: LO + 500, z: 0 }, extent: { x: 2000, y: 700, z: 400 } }, expected: 'success' },
    { scenario: 'Setup: build the layout nav mesh', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success' },
    { scenario: 'READ: analyze_level_layout reads rooms, corridors, the choke and the dead ends', toolName: 'manage_ai', arguments: { action: 'analyze_level_layout', ...LAYOUT_BOX, startActor: LAYOUT_START, goalActor: LAYOUT_GOAL, image: true }, expected: 'success', assertions: [
      { path: 'structuredContent.result.message', includes: '3 room(s) and 2 corridor(s)', label: 'three rooms (one cut off) and two corridors (the passage and the alcove)' },
      { path: 'structuredContent.result.chokes.0', equals: 'Corridor 1', label: 'the passage between the rooms is the top choke' },
      { path: 'structuredContent.result.deadEnds', length: 2, label: 'two dead ends' },
      { path: 'structuredContent.result.deadEnds.1', equals: 'Corridor 2', label: 'the alcove is one' },
      { path: 'structuredContent.result.loops', equals: 0, label: 'no loop' },
      { path: 'structuredContent.result.unreachable.0', equals: 'Room 3', label: 'the room nothing joins cannot be walked to' },
      { path: 'structuredContent.result.path.spaces', length: 4, label: 'the walk crosses room, passage, room, alcove' },
      { path: 'structuredContent.result.imagePath', exists: true, label: 'the picture was written' },
    ] },
    { scenario: 'READ: analyze_level_layout says a goal on the cut-off room cannot be walked to', toolName: 'manage_ai', arguments: { action: 'analyze_level_layout', ...LAYOUT_BOX, startActor: LAYOUT_START, goal: { x: LO + 3300, y: LO + 500, z: 20 }, cellCm: 100, roomWidthCm: 400 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.path.reachable', equals: false, label: 'no walk reaches it' },
    ] },
    { scenario: 'READ: analyze_level_layout widens the cell past maxNodes and says so', toolName: 'manage_ai', arguments: { action: 'analyze_level_layout', ...LAYOUT_BOX, startActor: LAYOUT_START, maxNodes: 100 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.message', includes: 'Sampled every', label: 'the wider cell is named' },
    ] },
    { scenario: 'ERROR: analyze_level_layout needs center and extent together', toolName: 'manage_ai', arguments: { action: 'analyze_level_layout', center: LAYOUT_BOX.center }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: analyze_level_layout with a goal outside the area read', toolName: 'manage_ai', arguments: { action: 'analyze_level_layout', ...LAYOUT_BOX, startActor: LAYOUT_START, goal: { x: LO + 9000, y: LO + 500, z: 20 } }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: analyze_level_layout with a start not in the level', toolName: 'manage_ai', arguments: { action: 'analyze_level_layout', ...LAYOUT_BOX, startActor: `MCP_NoSuchActor_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
    { scenario: 'ERROR: analyze_level_layout over a box with no nav mesh', toolName: 'manage_ai', arguments: { action: 'analyze_level_layout', center: { x: LO - 6000, y: LO - 6000, z: 0 }, extent: { x: 300, y: 300, z: 100 } }, expected: 'error|NO_WALKABLE_AREA' },
    { scenario: 'Cleanup: the layout scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: LAYOUT_TAG }, expected: 'success|not found' },
    { scenario: 'Cleanup: the layout nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: LAYOUT_BOUNDS }, expected: 'success|not found' },
    { scenario: 'Setup: a hall, two locked rooms, a key and a pillar', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [LOCKS_TAG] }, actors: [
      { actorName: locksName('Floor'), location: { x: KO + 1000, y: KO + 500, z: -10 }, scale: [20, 10, 0.2] },
      block('WallLow', 990, 0, 1010, 150), block('DoorB', 990, 150, 1010, 350), block('WallMid', 990, 350, 1010, 650),
      block('DoorA', 990, 650, 1010, 850), block('WallHigh', 990, 850, 1010, 1000), block('Split', 1010, 490, 2000, 510),
      block('Pillar', 450, 750, 550, 850),
      point('Start', 200, 500), point('Key', 500, 300), point('Goal', 1500, 250),
      // A door of another layout in the same level, tagged as generate_dungeon tags its doors: a request naming its locks leaves it out.
      { ...block('StrayDoor', 4000, 0, 4020, 200), tags: [LOCKS_TAG, 'mcp.lock:green'] },
    ] }, expected: 'success' },
    { scenario: 'READ: verify_lock_and_key proves one key and its door playable', toolName: 'manage_ai', arguments: { ...LOCKS_CALL, locks: [{ actor: locksName('DoorB'), key: 'red' }], keys: [{ actor: locksName('Key'), key: 'red' }] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'playable', label: 'every goal reached, no soft-lock' },
      { path: 'structuredContent.result.witness', length: 3, label: 'take, open, through' },
      { path: 'structuredContent.result.witness.2.do', equals: 'through', label: 'it ends through the door' },
      { path: 'structuredContent.result.locks.0.status', equals: 'door', label: 'door B stands between two rooms' },
      { path: 'structuredContent.result.locks', length: 1, label: 'only the named lock, not the tagged door of another layout' },
      { path: 'structuredContent.result.timing.redone', equals: 0, label: 'checked off the game thread, the level still' },
      { path: 'structuredContent.result.timing.seconds', lte: 8.5, label: 'answered within its budget' },
      { path: 'structuredContent.result.timing.gameThread.readMs', lte: 200, label: 'the game thread only reads the level' },
    ] },
    { scenario: 'READ: prove_reachable walks from the hall to the key off the game thread', toolName: 'manage_ai', arguments: { action: 'prove_reachable', pawnClass: '/Script/Engine.Character', from: locksName('Start'), goals: [locksName('Key')], budgetMs: 8000, maxCells: 20000 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.goals.0.reachable', equals: true, label: 'the key lies on the hall floor' },
      { path: 'structuredContent.result.timing.redone', equals: 0, label: 'searched off the game thread, the level still' },
      { path: 'structuredContent.result.timing.gameThread.readMs', lte: 200, label: 'the game thread only reads the level' },
    ] },
    { scenario: 'READ: verify_lock_and_key finds the soft-lock of one small key and two doors', toolName: 'manage_ai', arguments: { ...LOCKS_CALL, locks: [{ actor: locksName('DoorA'), key: 'red', consumesKey: true }, { actor: locksName('DoorB'), key: 'red', consumesKey: true }], keys: [{ actor: locksName('Key'), key: 'red' }] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'soft_lock', label: 'spending the key on the dead end strands the player' },
      { path: 'structuredContent.result.softLock.steps.1.actor', equals: locksName('DoorA'), label: 'the trap is opening door A' },
      { path: 'structuredContent.result.softLock.stranded.0', equals: locksName('Goal'), label: 'the goal is what is lost' },
    ] },
    { scenario: 'READ: verify_lock_and_key says no order reaches a goal behind a door with no key', toolName: 'manage_ai', arguments: { ...LOCKS_CALL, locks: [{ actor: locksName('DoorB'), key: 'blue' }], keys: [{ actor: locksName('Key'), key: 'red' }] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'goal_unreachable', label: 'the blue door never opens' },
    ] },
    { scenario: 'READ: verify_lock_and_key reads a lock the floor runs past as bypassed', toolName: 'manage_ai', arguments: { ...LOCKS_CALL, goals: [locksName('Key')], locks: [{ actor: locksName('Pillar'), key: 'red' }] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'playable', label: 'the hall is walked' },
      { path: 'structuredContent.result.locks.0.status', equals: 'bypassed', label: 'the pillar locks nothing' },
    ] },
    { scenario: 'ERROR: verify_lock_and_key with a lock not in the level', toolName: 'manage_ai', arguments: { ...LOCKS_CALL, locks: [{ actor: `MCP_NoSuchActor_${ts}`, key: 'red' }] }, expected: 'error|ACTOR_NOT_FOUND' },
    { scenario: 'ERROR: verify_lock_and_key with a key that names no key type', toolName: 'manage_ai', arguments: { ...LOCKS_CALL, keys: [{ actor: locksName('Key') }] }, expected: 'error|MISSING_REQUIRED_PARAMETER' },
    { scenario: 'ERROR: verify_lock_and_key refuses a pawn class that is no Character', toolName: 'manage_ai', arguments: { ...LOCKS_CALL, pawnClass: '/Script/Engine.Actor' }, expected: 'error|NOT_A_CHARACTER' },
    { scenario: 'Cleanup: the lock-and-key scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: LOCKS_TAG }, expected: 'success|not found' },

    // Flow fields (EngineWireGameplayAI pack): a 20 x 20 m floor with a walled pen nothing can enter. The field to a goal
    // at the north reaches every cell but the pen's; the generated field verifies the same, and is refused on a goal off
    // the navmesh and on an actor that holds no field.
    { scenario: 'Setup: the flow field floor and its pen', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [FLOW_TAG] }, actors: [
      { actorName: flowName('Floor'), location: { x: FO, y: FO, z: -50 }, scale: [20, 20, 1] },
      { actorName: flowName('PenN'), location: { x: FO - 500, y: FO - 200, z: 100 }, scale: [4, 0.5, 2] },
      { actorName: flowName('PenS'), location: { x: FO - 500, y: FO - 600, z: 100 }, scale: [4, 0.5, 2] },
      { actorName: flowName('PenE'), location: { x: FO - 300, y: FO - 400, z: 100 }, scale: [0.5, 4, 2] },
      { actorName: flowName('PenW'), location: { x: FO - 700, y: FO - 400, z: 100 }, scale: [0.5, 4, 2] },
    ] }, expected: 'success' },
    { scenario: 'Setup: nav mesh bounds around the flow field floor', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: FLOW_BOUNDS, location: { x: FO, y: FO, z: 100 }, extent: { x: 1050, y: 1050, z: 400 } }, expected: 'success' },
    { scenario: 'Setup: build the flow field nav mesh', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success' },
    { scenario: 'READ: verify_flow_field finds the pen no unit reaches', toolName: 'manage_ai', arguments: { action: 'verify_flow_field', goals: [[FO, FO + 800, 0]], area: FLOW_BOUNDS, filterClass: '/Script/NavigationSystem.NavigationQueryFilter' }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'problems', label: 'the pen is a problem' },
      { path: 'structuredContent.result.problems', includesObject: { check: 'unreachable' }, label: 'its cells are unreachable' },
      { path: 'structuredContent.result.stuckCells', equals: 0, label: 'no reached cell is stuck' },
      { path: 'structuredContent.result.unwalkableSteps', equals: 0, label: 'every step is a navmesh walk' },
    ] },
    { scenario: 'Setup: the flow field unit Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_FlowUnit_${ts}`, savePath: TEST_FOLDER, parentClass: 'Character' }, expected: 'success' },
    { scenario: 'CREATE: generate_flow_field places the field and proves it', toolName: 'manage_ai', arguments: { action: 'generate_flow_field', goals: [[FO, FO + 800, 0]], area: FLOW_BOUNDS, name: FLOW_FIELD, blueprintPath: `${TEST_FOLDER}/BP_FlowField`,
      filterClass: '/Script/NavigationSystem.NavigationQueryFilter', stopCm: 75, units: [`${TEST_FOLDER}/BP_FlowUnit_${ts}.BP_FlowUnit_${ts}`] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.units.0.unit', equals: `${TEST_FOLDER}/BP_FlowUnit_${ts}.BP_FlowUnit_${ts}`, label: 'the unit follows the field' },
      { path: 'structuredContent.result.compiled', equals: true, label: 'the field Blueprint compiles' },
      { path: 'structuredContent.result.verify.stuckCells', equals: 0, label: 'the stored field strands no reached unit' },
      { path: 'structuredContent.result.verify.staleCells', equals: 0, label: 'the stored field matches the navmesh' },
    ] },
    { scenario: 'READ: verify_flow_field reads the stored field back', toolName: 'manage_ai', arguments: { action: 'verify_flow_field', field: FLOW_FIELD }, expected: 'success', assertions: [
      { path: 'structuredContent.result.field', equals: FLOW_FIELD, label: 'the stored field is judged' },
      { path: 'structuredContent.result.reached', gte: 1, label: 'its walks reach the goal' },
    ] },
    { scenario: 'ERROR: verify_flow_field with a goal off the navmesh', toolName: 'manage_ai', arguments: { action: 'verify_flow_field', goals: [[FO - 500, FO - 200, 0]], area: FLOW_BOUNDS }, expected: 'error|GOAL_OFF_NAVMESH' },
    { scenario: 'ERROR: verify_flow_field on an actor that holds no field', toolName: 'manage_ai', arguments: { action: 'verify_flow_field', field: flowName('Floor') }, expected: 'error|NOT_A_FLOW_FIELD' },
    { scenario: 'Cleanup: the flow field scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: FLOW_TAG }, expected: 'success|not found' },
    { scenario: 'Cleanup: the flow field actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: FLOW_FIELD }, expected: 'success|not found' },
    { scenario: 'Cleanup: the flow field nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: FLOW_BOUNDS }, expected: 'success|not found' },

    // Racing lines: a closed 377 m loop on a floor. The best line is clean; the planned line verifies as it was planned; a
    // barrier where the line runs puts it off the track; an open spline is no track.
    { scenario: 'Setup: the racing floor', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [RACE_TAG] }, actors: [
      { actorName: raceName('Floor'), location: { x: RO, y: RO, z: -50 }, scale: [200, 120, 1] },
    ] }, expected: 'success' },
    { scenario: 'Setup: the track centre, a closed spline', toolName: 'build_environment', arguments: { action: 'create_spline', kind: 'actor', name: RACE_TRACK, location: { x: 0, y: 0, z: 0 }, bClosedLoop: true,
      points: [[-6000, -3000], [0, -3500], [6000, -3000], [7000, 0], [6000, 3000], [0, 2500], [-6000, 3000], [-7000, 0]].map(([x, y]) => ({ position: { x: RO + x, y: RO + y, z: 0 } })) }, expected: 'success' },
    { scenario: 'READ: verify_racing_line finds the best line clean', toolName: 'manage_ai', arguments: { action: 'verify_racing_line', track: RACE_TRACK, widthCm: 1200 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the car fits and the line stays on the track' },
      { path: 'structuredContent.result.lengthCm', gte: 37000, label: 'the line runs the whole loop' },
    ] },
    { scenario: 'READ: verify_racing_line with the car figures given', toolName: 'manage_ai', arguments: { action: 'verify_racing_line', track: RACE_TRACK, widthCm: 1200, gripG: 1.2, accelG: 0.6, brakeG: 1.1, topSpeedKmh: 200,
      carWidthCm: 180, marginCm: 30, sampleCm: 250, gripUse: 0.95, tolerancePercent: 5 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the narrower car fits the line' },
      { path: 'structuredContent.result.lengthCm', gte: 37000, label: 'the line runs the whole loop' },
    ] },
    { scenario: 'READ: verify_racing_line with a measured car', toolName: 'manage_ai', arguments: { action: 'verify_racing_line', track: RACE_TRACK, widthCm: 1200, car: { gripG: 1.03, accelG: 0.54, brakeG: 1.14, topSpeedKmh: 176.3, topSpeedReached: true, accel: [[13.5, 0.54], [58.5, 0.26], [117, 0.12]], brake: [[13.5, 1.04], [117, 1.1]], coast: [[13.5, 0.06], [117, 0.1]] } }, expected: 'success', assertions: [
      { path: 'structuredContent.result.lengthCm', gte: 37000, label: 'the line runs the whole loop' },
    ] },
    { scenario: 'CREATE: plan_racing_line places the line and proves it', toolName: 'manage_ai', arguments: { action: 'plan_racing_line', track: RACE_TRACK, widthCm: 1200, blueprintPath: `${TEST_FOLDER}/BP_RacingLine`,
      gripG: 1, accelG: 0.5, brakeG: 1, topSpeedKmh: 220, carWidthCm: 200, marginCm: 25, sampleCm: 200, gripUse: 1 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.compiled', equals: true, label: 'the line Blueprint compiles' },
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the placed line verifies' },
      { path: 'structuredContent.result.verify.gapPercent', equals: 0, label: 'it is the best line' },
    ] },
    { scenario: 'READ: verify_racing_line judges the named line', toolName: 'manage_ai', arguments: { action: 'verify_racing_line', track: RACE_TRACK, widthCm: 1200, line: `RacingLine_${RACE_TRACK}` }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the placed line holds' },
    ] },
    { scenario: 'Setup: a barrier where the line runs wide', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: raceName('Barrier'), location: { x: RO, y: RO - 3950, z: 100 }, scale: [20, 2, 2], tags: [RACE_TAG] }, expected: 'success' },
    { scenario: 'READ: verify_racing_line finds the stored line off the track', toolName: 'manage_ai', arguments: { action: 'verify_racing_line', track: RACE_TRACK, widthCm: 1200 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.problems', includesObject: { check: 'off_track' }, label: 'the line runs into the barrier' },
      { path: 'structuredContent.result.walledSamples', gte: 1, label: 'the barrier narrows the track' },
    ] },
    { scenario: 'CREATE: plan_racing_line for a measured car', toolName: 'manage_ai', arguments: { action: 'plan_racing_line', track: RACE_TRACK, widthCm: 1200, blueprintPath: `${TEST_FOLDER}/BP_RacingLine`, car: { gripG: 1.03, accelG: 0.54, brakeG: 1.14, topSpeedKmh: 176.3, topSpeedReached: true, accel: [[13.5, 0.54], [58.5, 0.26], [117, 0.12]], brake: [[13.5, 1.04], [117, 1.1]], coast: [[13.5, 0.06], [117, 0.1]] } }, expected: 'success', assertions: [
      { path: 'structuredContent.result.compiled', equals: true, label: 'the line Blueprint compiles' },
    ] },
    { scenario: 'Setup: an open spline', toolName: 'build_environment', arguments: { action: 'create_spline', kind: 'actor', name: raceName('Open'), location: { x: 0, y: 0, z: 0 }, points: [0, 1000, 2000].map((x) => ({ position: { x: RO + x, y: RO + 5000, z: 0 } })) }, expected: 'success' },
    { scenario: 'ERROR: verify_racing_line on an open spline', toolName: 'manage_ai', arguments: { action: 'verify_racing_line', track: raceName('Open') }, expected: 'error|NOT_A_LOOP' },
    { scenario: 'ERROR: plan_racing_line with a driver that is no vehicle or Character', toolName: 'manage_ai', arguments: { action: 'plan_racing_line', track: RACE_TRACK, drivers: [`${TEST_FOLDER}/NoSuchDriver_${ts}`] }, expected: 'error|NOT_A_DRIVER' },
    { scenario: 'Cleanup: the racing scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: RACE_TAG }, expected: 'success|not found' },
    { scenario: 'Cleanup: the track and its line', toolName: 'control_actor', arguments: { action: 'delete', actorName: RACE_TRACK }, expected: 'success|not found' },
    { scenario: 'Cleanup: the open spline', toolName: 'control_actor', arguments: { action: 'delete', actorName: raceName('Open') }, expected: 'success|not found' },
    { scenario: 'Cleanup: the racing line actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: `RacingLine_${RACE_TRACK}` }, expected: 'success|not found' },

    // Crowds: a cafe table and a bench on a floor. place_smart_objects finds slots round them; a day of lunch and rest
    // fits them, six for lunch do not; the planned day verifies as stored; a floor holds no plan and an Actor is no agent.
    { scenario: 'Setup: the crowd floor, a cafe table and a bench', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [CROWD_TAG] }, actors: [
      { actorName: crowdName('Floor'), location: { x: CO, y: CO, z: -50 }, scale: [40, 40, 1] },
      { actorName: crowdName('Cafe'), location: { x: CO + 800, y: CO, z: 50 }, scale: [2, 2, 1] },
      { actorName: crowdName('Bench'), location: { x: CO - 800, y: CO, z: 25 }, scale: [3, 0.6, 0.5] },
      // A kiosk with a walled pocket on its +x side (where the search ring starts): no way out of it to the floor.
      { actorName: crowdName('Kiosk'), location: { x: CO, y: CO + 1200, z: 100 }, scale: [2, 2, 2] },
      { actorName: crowdName('PocketN'), location: { x: CO + 180, y: CO + 1320, z: 100 }, scale: [2.4, 0.4, 2] },
      { actorName: crowdName('PocketS'), location: { x: CO + 180, y: CO + 1080, z: 100 }, scale: [2.4, 0.4, 2] },
      { actorName: crowdName('PocketE'), location: { x: CO + 280, y: CO + 1200, z: 100 }, scale: [0.4, 2.8, 2] },
    ] }, expected: 'success' },
    { scenario: 'Setup: nav mesh bounds around the crowd floor', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: crowdName('Bounds'), location: { x: CO, y: CO, z: 100 }, extent: { x: 2050, y: 2050, z: 400 } }, expected: 'success' },
    { scenario: 'Setup: build the crowd nav mesh', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success' },
    { scenario: 'Setup: the walker Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_CrowdWalker_${ts}`, savePath: TEST_FOLDER, parentClass: 'Character' }, expected: 'success' },
    { scenario: 'CREATE: place_smart_objects finds slots round the table and the bench', toolName: 'manage_ai', arguments: { action: 'place_smart_objects', definitionFolder: `${TEST_FOLDER}/SmartObjects`, objects: [
      { actor: crowdName('Cafe'), activity: 'Crowd.Eat', slots: 4 }, { actor: crowdName('Bench'), activity: 'Crowd.Rest', slots: 3 },
    ] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'every slot can be used' },
      { path: 'structuredContent.result.verify.usable', equals: 7, label: 'seven usable slots' },
    ] },
    { scenario: 'CREATE: place_smart_objects leaves the walled pocket behind the kiosk out', toolName: 'manage_ai', arguments: { action: 'place_smart_objects', definitionFolder: `${TEST_FOLDER}/SmartObjects`, objects: [
      { actor: crowdName('Kiosk'), activity: 'Crowd.Shop', slots: 3 },
    ] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'its slots can be used' },
    ] },
    { scenario: 'READ: verify_smart_objects from the open floor reaches every kiosk slot', toolName: 'manage_ai', arguments: { action: 'verify_smart_objects', objects: [crowdName('Kiosk')], from: [CO - 400, CO + 600, 0] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'none is in the pocket' },
      { path: 'structuredContent.result.usable', equals: 3, label: 'three usable slots' },
    ] },
    { scenario: 'CREATE: place_smart_objects with from walks in from the floor', toolName: 'manage_ai', arguments: { action: 'place_smart_objects', definitionFolder: `${TEST_FOLDER}/SmartObjects`, from: [CO - 400, CO + 600, 0], objects: [
      { actor: crowdName('Kiosk'), activity: 'Crowd.Shop', slots: 3 },
    ] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'judged from the floor, every slot reached' },
      { path: 'structuredContent.result.verify.usable', equals: 3, label: 'three usable slots' },
    ] },
    { scenario: 'ERROR: place_smart_objects from an actor that is not there', toolName: 'manage_ai', arguments: { action: 'place_smart_objects', from: crowdName('Nowhere'), objects: [{ actor: crowdName('Kiosk'), activity: 'Crowd.Shop' }] }, expected: 'error|ACTOR_NOT_FOUND' },
    { scenario: 'CREATE: place_smart_objects again with the behaviour class and agent size given', toolName: 'manage_ai', arguments: { action: 'place_smart_objects', definitionFolder: `${TEST_FOLDER}/SmartObjects`, objects: [
      { actor: crowdName('Cafe'), activity: 'Crowd.Eat', slots: 4 }, { actor: crowdName('Bench'), activity: 'Crowd.Rest', slots: 3 },
    ], behaviorClass: '/Script/GameplayBehaviorSmartObjectsModule.GameplayBehaviorSmartObjectBehaviorDefinition', agentRadiusCm: 34, agentHalfHeightCm: 88 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verify.usable', equals: 7, label: 'the rewritten definitions keep seven usable slots' },
    ] },
    { scenario: 'READ: verify_smart_objects with the agent size given', toolName: 'manage_ai', arguments: { action: 'verify_smart_objects', objects: CROWD_OBJECTS, agentRadiusCm: 34, agentHalfHeightCm: 88 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.usable', equals: 7, label: 'a smaller capsule fits every slot' },
    ] },
    { scenario: 'READ: verify_smart_objects finds every slot usable', toolName: 'manage_ai', arguments: { action: 'verify_smart_objects', objects: CROWD_OBJECTS }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'no problem' },
      { path: 'structuredContent.result.usable', equals: 7, label: 'four seats to eat at and three to rest on' },
    ] },
    { scenario: 'READ: verify_crowd_schedule finds the day fits', toolName: 'manage_ai', arguments: { action: 'verify_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'every agent has a place in time' },
      { path: 'structuredContent.result.agents', equals: 4, label: 'four agents' },
    ] },
    { scenario: 'READ: verify_crowd_schedule with the crowd and its walk given', toolName: 'manage_ai', arguments: { action: 'verify_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS,
      agents: 4, walkSpeedCmS: 300, secondsPerHour: 60, startHour: 8, arriveWithinPercent: 25, agentRadiusCm: 34, agentHalfHeightCm: 88, tolerancePercent: 10 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'four walkers at 3 m/s make every period' },
      { path: 'structuredContent.result.agents', equals: 4, label: 'four agents' },
    ] },
    { scenario: 'READ: verify_crowd_schedule finds six for lunch over capacity', toolName: 'manage_ai', arguments: { action: 'verify_crowd_schedule', schedule: [{ activity: 'Crowd.Eat', from: 12, to: 13, agents: 6 }], home: CROWD_HOME, objects: CROWD_OBJECTS }, expected: 'success', assertions: [
      { path: 'structuredContent.result.problems', includesObject: { check: 'over_capacity' }, label: 'two have nowhere to eat' },
    ] },
    { scenario: 'CREATE: plan_crowd_schedule places the day, its agents, and proves it', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS, name: CROWD,
      blueprintPath: `${TEST_FOLDER}/BP_CrowdSchedule`, agentBlueprint: `${TEST_FOLDER}/BP_CrowdWalker_${ts}` }, expected: 'success', assertions: [
      { path: 'structuredContent.result.compiled', equals: true, label: 'the plan Blueprint compiles' },
      { path: 'structuredContent.result.agent.compiled', equals: true, label: 'the walker compiles with its behaviour' },
      { path: 'structuredContent.result.spawned', equals: 4, label: 'four agents placed' },
      { path: 'structuredContent.result.agent.navmesh', includes: 'Dynamic', label: 'the navmesh cuts seated agents out at runtime' },
      { path: 'structuredContent.result.agent.obstacle', includes: `/BP_CrowdWalker_${ts}_Obstacle.`, label: 'the walker\'s seat obstacle is its own, kept beside it' },
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the placed plan verifies' },
    ] },
    { scenario: 'READ: verify_crowd_schedule reads the stored plan back', toolName: 'manage_ai', arguments: { action: 'verify_crowd_schedule', name: CROWD, objects: CROWD_OBJECTS }, expected: 'success', assertions: [
      { path: 'structuredContent.result.judged', equals: `CrowdSchedule_${CROWD}`, label: 'the stored plan is judged' },
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'it still fits' },
    ] },
    { scenario: 'CREATE: plan_crowd_schedule again with the walk given and no agents placed', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS, name: CROWD,
      blueprintPath: `${TEST_FOLDER}/BP_CrowdSchedule`, agentBlueprint: `${TEST_FOLDER}/BP_CrowdWalker_${ts}`, spawnAgents: false, agents: 4, walkSpeedCmS: 300, secondsPerHour: 60, startHour: 8, arriveWithinPercent: 25, agentRadiusCm: 34, agentHalfHeightCm: 88 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.spawned', equals: 0, label: 'no agent placed' },
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the replaced plan verifies' },
    ] },
    // A second crowd, of wider ogres, planned on the same plan Blueprint gets a seat obstacle of its own: the walkers'
    // keeps the walker's capsule. A plan Blueprint where the walker's obstacle is kept is refused before anything is written.
    { scenario: 'Setup: an ogre with a wider, taller capsule', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_CrowdOgre_${ts}`, savePath: TEST_FOLDER, parentClass: 'Character',
      properties: { 'CollisionCylinder.CapsuleRadius': 60, 'CollisionCylinder.CapsuleHalfHeight': 120 } }, expected: 'success' },
    { scenario: 'CREATE: plan_crowd_schedule a crowd of ogres on the same plan Blueprint', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS, name: `${CROWD}Ogres`,
      blueprintPath: `${TEST_FOLDER}/BP_CrowdSchedule`, agentBlueprint: `${TEST_FOLDER}/BP_CrowdOgre_${ts}`, spawnAgents: false }, expected: 'success', assertions: [
      { path: 'structuredContent.result.agent.obstacle', includes: `/BP_CrowdOgre_${ts}_Obstacle.`, label: 'the ogres\' seat obstacle is their own' },
    ] },
    { scenario: 'READ: the walkers\' seat obstacle keeps the walker\'s capsule', toolName: 'inspect', arguments: { action: 'get_component_details', blueprintPath: `${TEST_FOLDER}/BP_CrowdWalker_${ts}_Obstacle`,
      componentName: 'CrowdObstacle', propertyNames: ['FailsafeExtent'] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.properties.FailsafeExtent', equals: '(X=34.000000,Y=34.000000,Z=88.000000)', label: 'the walker\'s 34 x 88 capsule, not the ogre\'s' },
    ] },
    { scenario: 'ERROR: plan_crowd_schedule on the plan Blueprint where the walker\'s obstacle is kept', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS, name: CROWD,
      blueprintPath: `${TEST_FOLDER}/BP_CrowdWalker_${ts}_Obstacle`, agentBlueprint: `${TEST_FOLDER}/BP_CrowdWalker_${ts}` }, expected: 'error|INVALID_ARGUMENT' },
    // Another crowd's seat obstacle is never made a plan Blueprint: the ogres' obstacle stays theirs, and they plan again.
    { scenario: 'ERROR: plan_crowd_schedule for walkers on the ogres\' seat obstacle', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS, name: CROWD,
      blueprintPath: `${TEST_FOLDER}/BP_CrowdOgre_${ts}_Obstacle`, agentBlueprint: `${TEST_FOLDER}/BP_CrowdWalker_${ts}`, spawnAgents: false }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'CREATE: plan_crowd_schedule the ogres again on their own seat obstacle', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS, name: `${CROWD}Ogres`,
      blueprintPath: `${TEST_FOLDER}/BP_CrowdSchedule`, agentBlueprint: `${TEST_FOLDER}/BP_CrowdOgre_${ts}`, spawnAgents: false }, expected: 'success', assertions: [
      { path: 'structuredContent.result.agent.obstacle', includes: `/BP_CrowdOgre_${ts}_Obstacle.`, label: 'the ogres keep their seat obstacle' },
    ] },
    // A plan refused after the seat obstacle step puts the obstacle back: the town's own schedule Blueprint holds
    // CrowdAgents as text, so no plan can be written into it.
    { scenario: 'Setup: the town\'s own schedule Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_TownSchedule_${ts}`, savePath: TEST_FOLDER, parentClass: 'Actor' }, expected: 'success' },
    { scenario: 'Setup: its CrowdAgents is text', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: `${TEST_FOLDER}/BP_TownSchedule_${ts}`, variableName: 'CrowdAgents', variableType: 'String' }, expected: 'success' },
    { scenario: 'Setup: a clerk Character never planned', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_CrowdClerk_${ts}`, savePath: TEST_FOLDER, parentClass: 'Character' }, expected: 'success' },
    { scenario: 'ERROR: plan_crowd_schedule for clerks into the town\'s schedule Blueprint', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS, name: `${CROWD}Clerks`,
      blueprintPath: `${TEST_FOLDER}/BP_TownSchedule_${ts}`, agentBlueprint: `${TEST_FOLDER}/BP_CrowdClerk_${ts}`, spawnAgents: false }, expected: 'error|VARIABLE_TYPE_CONFLICT' },
    { scenario: 'ERROR: the refused plan left the clerk no seat obstacle', toolName: 'inspect', arguments: { action: 'get_component_details', blueprintPath: `${TEST_FOLDER}/BP_CrowdClerk_${ts}_Obstacle`,
      componentName: 'CrowdObstacle' }, expected: 'error|BLUEPRINT_NOT_FOUND' },
    { scenario: 'Setup: the walker grows', toolName: 'manage_blueprint', arguments: { action: 'set_default', blueprintPath: `${TEST_FOLDER}/BP_CrowdWalker_${ts}`, propertyName: 'CollisionCylinder.CapsuleRadius', propertyValue: 50 }, expected: 'success' },
    { scenario: 'ERROR: plan_crowd_schedule for the grown walkers into the town\'s schedule Blueprint', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS, name: CROWD,
      blueprintPath: `${TEST_FOLDER}/BP_TownSchedule_${ts}`, agentBlueprint: `${TEST_FOLDER}/BP_CrowdWalker_${ts}`, spawnAgents: false }, expected: 'error|VARIABLE_TYPE_CONFLICT' },
    { scenario: 'READ: the walkers\' seat obstacle keeps the size their placed plan was made with', toolName: 'inspect', arguments: { action: 'get_component_details', blueprintPath: `${TEST_FOLDER}/BP_CrowdWalker_${ts}_Obstacle`,
      componentName: 'CrowdObstacle', propertyNames: ['FailsafeExtent'] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.properties.FailsafeExtent', equals: '(X=34.000000,Y=34.000000,Z=88.000000)', label: 'still 34 x 88: the refused plan put it back' },
    ] },
    // A project's own Blueprint where an agent's seat obstacle would be kept (here a guard's barricade, named like it) is
    // never taken over: the plan is refused before anything is written, and the barricade keeps its mesh and gets no
    // nav modifier.
    { scenario: 'Setup: a guard Character', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_CrowdGuard_${ts}`, savePath: TEST_FOLDER, parentClass: 'Character' }, expected: 'success' },
    { scenario: 'Setup: the project\'s own barricade named like the guard\'s obstacle', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_CrowdGuard_${ts}_Obstacle`, savePath: TEST_FOLDER, parentClass: 'Actor' }, expected: 'success' },
    { scenario: 'Setup: the barricade\'s barrier mesh', toolName: 'manage_blueprint', arguments: { action: 'add_component', blueprintPath: `${TEST_FOLDER}/BP_CrowdGuard_${ts}_Obstacle`, componentClass: 'StaticMeshComponent', componentName: 'Barrier' }, expected: 'success' },
    { scenario: 'ERROR: plan_crowd_schedule for guards whose obstacle would take over the barricade', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, objects: CROWD_OBJECTS, name: `${CROWD}Guards`,
      blueprintPath: `${TEST_FOLDER}/BP_CrowdSchedule`, agentBlueprint: `${TEST_FOLDER}/BP_CrowdGuard_${ts}` }, expected: 'error|ASSET_EXISTS' },
    { scenario: 'ERROR: the barricade was given no nav modifier', toolName: 'inspect', arguments: { action: 'get_component_details', blueprintPath: `${TEST_FOLDER}/BP_CrowdGuard_${ts}_Obstacle`,
      componentName: 'CrowdObstacle' }, expected: 'error|COMPONENT_NOT_FOUND' },
    { scenario: 'READ: the barricade keeps its barrier mesh', toolName: 'inspect', arguments: { action: 'get_component_details', blueprintPath: `${TEST_FOLDER}/BP_CrowdGuard_${ts}_Obstacle`,
      componentName: 'Barrier' }, expected: 'success' },
    { scenario: 'ERROR: the refused plan placed no plan actor', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: `CrowdSchedule_${CROWD}Guards` }, expected: 'error|ACTOR_NOT_FOUND' },
    { scenario: 'ERROR: verify_crowd_schedule with home high above the floor', toolName: 'manage_ai', arguments: { action: 'verify_crowd_schedule', schedule: CROWD_DAY, home: [CO, CO + 1500, 3000], objects: CROWD_OBJECTS }, expected: 'error|HOME_OFF_NAVMESH' },
    { scenario: 'ERROR: verify_crowd_schedule on an actor that holds no plan', toolName: 'manage_ai', arguments: { action: 'verify_crowd_schedule', plan: crowdName('Floor') }, expected: 'error|NOT_A_CROWD_SCHEDULE' },
    { scenario: 'ERROR: plan_crowd_schedule with an agent that is no Character', toolName: 'manage_ai', arguments: { action: 'plan_crowd_schedule', schedule: CROWD_DAY, home: CROWD_HOME, agentBlueprint: `${TEST_FOLDER}/BP_CrowdSchedule` }, expected: 'error|NOT_A_CHARACTER' },
    { scenario: 'ERROR: place_smart_objects on an actor that is not there', toolName: 'manage_ai', arguments: { action: 'place_smart_objects', objects: [{ actor: crowdName('Nowhere'), activity: 'Crowd.Eat' }] }, expected: 'error|ACTOR_NOT_FOUND' },
    { scenario: 'Cleanup: the crowd scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: CROWD_TAG }, expected: 'success|not found' },
    { scenario: 'Cleanup: the crowd plan', toolName: 'control_actor', arguments: { action: 'delete', actorName: `CrowdSchedule_${CROWD}` }, expected: 'success|not found' },
    { scenario: 'Cleanup: the ogres\' plan', toolName: 'control_actor', arguments: { action: 'delete', actorName: `CrowdSchedule_${CROWD}Ogres` }, expected: 'success|not found' },
    { scenario: 'Cleanup: the guards\' plan', toolName: 'control_actor', arguments: { action: 'delete', actorName: `CrowdSchedule_${CROWD}Guards` }, expected: 'success|not found' },
    ...[0, 1, 2, 3].map((index) => ({ scenario: `Cleanup: crowd agent ${index}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `Crowd_${CROWD}_${index}` }, expected: 'success|not found' })),
    { scenario: 'Cleanup: the crowd nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: crowdName('Bounds') }, expected: 'success|not found' },

    // Traversal: three pillars on a floor, 300 cm and then 550 cm apart. The first gap is a jump, the second too far for
    // a Character's default jump; a lid over the first gap blocks the arc. A course built for the runner proves itself and
    // reads back as stored; moving one of its pillars makes it stale.
    { scenario: 'Setup: the parkour floor and pillars', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [PARKOUR_TAG] }, actors: [
      { actorName: parkourName('Floor'), location: { x: PK, y: PK, z: -50 }, scale: [40, 40, 1] },
      { actorName: parkourName('A'), location: { x: PK, y: PK, z: 75 }, scale: [2, 2, 1.5] },
      { actorName: parkourName('B'), location: { x: PK + 500, y: PK, z: 75 }, scale: [2, 2, 1.5] },
      { actorName: parkourName('C'), location: { x: PK + 1250, y: PK, z: 75 }, scale: [2, 2, 1.5] },
    ] }, expected: 'success' },
    { scenario: 'Setup: the runner Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_ParkourRunner_${ts}`, savePath: TEST_FOLDER, parentClass: 'Character' }, expected: 'success' },
    { scenario: 'READ: verify_traversal finds the first gap a jump', toolName: 'manage_ai', arguments: { action: 'verify_traversal', character: PARKOUR_RUNNER, route: [parkourName('A'), parkourName('B')] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the hop is made' },
      { path: 'structuredContent.result.moves.source', equals: 'CharacterMovement', label: 'the moves are the Character\'s own' },
      { path: 'structuredContent.result.route', includesObject: { kind: 'jump' }, label: 'by a jump' },
    ] },
    { scenario: 'READ: verify_traversal finds the second gap too far', toolName: 'manage_ai', arguments: { action: 'verify_traversal', character: PARKOUR_RUNNER, route: [parkourName('A'), parkourName('B'), parkourName('C')] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.problems', includesObject: { check: 'no_hop' }, label: 'one hop cannot be made' },
      { path: 'structuredContent.result.route', includesObject: { problem: 'too_far' }, label: 'it is too far' },
    ] },
    { scenario: 'READ: verify_traversal reaches B but not C from A', toolName: 'manage_ai', arguments: { action: 'verify_traversal', character: PARKOUR_RUNNER, from: parkourName('A'), to: parkourName('C') }, expected: 'success', assertions: [
      { path: 'structuredContent.result.problems', includesObject: { check: 'unreachable_goal' }, label: 'the goal is out of reach' },
    ] },
    { scenario: 'READ: verify_traversal with a stronger jump reaches every platform', toolName: 'manage_ai', arguments: { action: 'verify_traversal', character: PARKOUR_RUNNER, from: parkourName('A'), expectAll: true, marginCm: 1500,
      moves: { radiusCm: 42, halfHeightCm: 96, speedCmS: 600, jumpCmS: 700, gravityCmS2: 980, stepCm: 45, walkableDeg: 44, maxDropCm: 1000 } }, expected: 'success', assertions: [
      { path: 'structuredContent.result.moves.jumpCmS', equals: 700, label: 'the given jump is used' },
    ] },
    { scenario: 'Setup: a lid over the first gap', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: parkourName('Lid'), location: { x: PK + 250, y: PK, z: 270 }, scale: [1.2, 3, 0.2], tags: [PARKOUR_TAG] }, expected: 'success' },
    { scenario: 'READ: verify_traversal finds the lid in the way', toolName: 'manage_ai', arguments: { action: 'verify_traversal', character: PARKOUR_RUNNER, route: [parkourName('A'), parkourName('B')] }, expected: 'success', assertions: [
      { path: 'structuredContent.result.route', includesObject: { problem: 'blocked' }, label: 'the arc meets the lid' },
    ] },
    { scenario: 'CREATE: build_parkour_course builds a course and proves it', toolName: 'manage_ai', arguments: { action: 'build_parkour_course', character: PARKOUR_RUNNER, runner: PARKOUR_RUNNER, from: [PK - 1500, PK + 1500, 0], hops: 6, name: PARKOUR,
      blueprintPath: `${TEST_FOLDER}/BP_ParkourCourse` }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'every hop made, none skippable' },
      { path: 'structuredContent.result.hops', equals: 6, label: 'six hops stored' },
      { path: 'structuredContent.result.runner.compiled', equals: true, label: 'the runner compiles with its behaviour' },
    ] },
    { scenario: 'READ: verify_traversal reads the stored course back', toolName: 'manage_ai', arguments: { action: 'verify_traversal', character: PARKOUR_RUNNER, course: PARKOUR }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'it still holds' },
      { path: 'structuredContent.result.courseHops', equals: 6, label: 'six hops' },
    ] },
    { scenario: 'Setup: move a pillar of the course', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: `Parkour_${PARKOUR}_3`, location: { x: PK - 1500, y: PK - 1500, z: 100 } }, expected: 'success' },
    { scenario: 'READ: verify_traversal finds the course stale', toolName: 'manage_ai', arguments: { action: 'verify_traversal', character: PARKOUR_RUNNER, course: PARKOUR }, expected: 'success', assertions: [
      { path: 'structuredContent.result.problems', includesObject: { check: 'stale' }, label: 'the moved pillar breaks its hops' },
    ] },
    { scenario: 'CREATE: build_parkour_course with its shape and moves given', toolName: 'manage_ai', arguments: { action: 'build_parkour_course', character: PARKOUR_RUNNER, from: [PK + 1500, PK - 1500, 0], hops: 3, name: `${PARKOUR}p`,
      blueprintPath: `${TEST_FOLDER}/BP_ParkourCourse`, difficulty: 0.6, platformCm: 160, seed: 3, spawnRunner: false, startHeightCm: 120, yaw: 90,
      moves: { radiusCm: 42, halfHeightCm: 96, speedCmS: 600, jumpCmS: 420, gravityCmS2: 980, stepCm: 45 } }, expected: 'success', assertions: [
      { path: 'structuredContent.result.verdict', equals: 'ok', label: 'every hop made, none skippable' },
      { path: 'structuredContent.result.hops', equals: 3, label: 'three hops stored' },
    ] },
    { scenario: 'ERROR: verify_traversal on an actor that holds no course', toolName: 'manage_ai', arguments: { action: 'verify_traversal', course: parkourName('Floor') }, expected: 'error|NOT_A_PARKOUR_COURSE' },
    { scenario: 'ERROR: verify_traversal for a character with no movement', toolName: 'manage_ai', arguments: { action: 'verify_traversal', character: `${TEST_FOLDER}/BP_ParkourCourse`, from: parkourName('A') }, expected: 'error|NO_MOVEMENT' },
    { scenario: 'ERROR: build_parkour_course with a runner that is no Character', toolName: 'manage_ai', arguments: { action: 'build_parkour_course', from: [PK - 1500, PK - 1500, 0], hops: 1, name: `${PARKOUR}x`, runner: `${TEST_FOLDER}/BP_ParkourCourse` }, expected: 'error|NOT_A_CHARACTER' },
    { scenario: 'Cleanup: the parkour scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: PARKOUR_TAG }, expected: 'success|not found' },
    { scenario: 'Cleanup: the course pillars', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'McpParkour' }, expected: 'success|not found' },
    { scenario: 'Cleanup: the course and its runner', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'McpParkourCourse' }, expected: 'success|not found' },

    // Bot playtest: a floor with a step on it and a tower out of a jump's reach. In Play the Go-Explore bot reaches the
    // step and replays the way there, and finds no way up the tower. Outside Play it is refused; a model check needs a
    // model asset.
    { scenario: 'Setup: the playtest floor, step and tower', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [PLAYTEST_TAG] }, actors: [
      { actorName: playtestName('Floor'), location: { x: PT, y: PT, z: -50 }, scale: [20, 20, 1] },
      { actorName: playtestName('Step'), location: { x: PT - 600, y: PT, z: 20 }, scale: [2, 2, 0.4] },
      { actorName: playtestName('Tower'), location: { x: PT, y: PT - 600, z: 150 }, scale: [2, 2, 3] },
    ] }, expected: 'success' },
    // A Target Point marks the lamp on the tower's top (300 cm): nothing of it collides, so its bounding box is empty.
    { scenario: 'Setup: a target point on the tower', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Script/Engine.TargetPoint', tags: [PLAYTEST_TAG] }, actors: [
      { actorName: playtestName('Lamp'), location: { x: PT, y: PT - 600, z: 300 } },
    ] }, expected: 'success' },
    { scenario: 'ERROR: run_bot_playtest outside Play', toolName: 'manage_ai', arguments: { action: 'run_bot_playtest', from: [PT, PT, 0] }, expected: 'error|EDITOR_STATE_MISMATCH' },
    { scenario: 'Setup: start Play for the playtest', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
    { scenario: 'READ: run_bot_playtest reaches the step and not the tower', toolName: 'manage_ai', arguments: { action: 'run_bot_playtest', from: [PT, PT, 0], goals: [playtestName('Step'), playtestName('Tower')], seconds: 300, actionsPerRound: 10, goalRadiusCm: 100, seed: 1, stopAtGoals: true, compareTraversal: true, maxWallSeconds: 120,
      area: { min: [PT - 1100, PT - 1100, -500], max: [PT + 1100, PT + 1100, 1500] } }, expected: 'success', timeoutMs: 120000, assertions: [
      { path: 'structuredContent.result.goals', includesObject: { reached: true, replayed: true }, label: 'the step is reached, and again by its actions alone' },
      { path: 'structuredContent.result.problems', includesObject: { check: 'goal_unreached' }, label: 'the tower is not' },
    ] },
    { scenario: 'READ: run_bot_playtest starts on top of the actor named as from', toolName: 'manage_ai', arguments: { action: 'run_bot_playtest', from: playtestName('Step'), goals: [[PT, PT, 0]], seconds: 120, actionsPerRound: 10, goalRadiusCm: 150, seed: 2, maxWallSeconds: 60,
      area: { min: [PT - 1100, PT - 1100, -500], max: [PT + 1100, PT + 1100, 1500] } }, expected: 'success', timeoutMs: 90000, assertions: [
      { path: 'structuredContent.result.goals', includesObject: { reached: true }, label: 'it steps down off the step onto the floor' },
    ] },
    { scenario: 'READ: run_bot_playtest aims at a target point where it stands', toolName: 'manage_ai', arguments: { action: 'run_bot_playtest', from: [PT, PT, 0], goals: [playtestName('Lamp')], seconds: 5, actionsPerRound: 10, seed: 3, maxWallSeconds: 30,
      area: { min: [PT - 1100, PT - 1100, -500], max: [PT + 1100, PT + 1100, 1500] } }, expected: 'success', timeoutMs: 60000, assertions: [
      { path: 'structuredContent.result.goals.0.z', equals: 300, label: 'the goal is the target point\'s own height, not the empty box\'s 0' },
    ] },
    { scenario: 'ERROR: run_bot_playtest with a bot that is no Character', toolName: 'manage_ai', arguments: { action: 'run_bot_playtest', from: [PT, PT, 0], bot: '/Script/Engine.Actor' }, expected: 'error|NOT_A_CHARACTER' },
    { scenario: 'Cleanup: stop Play after the playtest', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
    { scenario: 'Setup: import a small ONNX model', toolName: 'manage_asset', arguments: { action: 'import', sourceData: NN_TINY_ONNX, fileName: 'NN_Tiny.onnx', destinationPath: `${TEST_FOLDER}/ML`, overwrite: true }, expected: 'success', timeoutMs: 60000 },
    { scenario: 'READ: verify_nne_model runs the model on the CPU runtime with the input given', toolName: 'manage_ai', arguments: { action: 'verify_nne_model', modelPath: `${TEST_FOLDER}/ML/NN_Tiny`, runtimes: ['NNERuntimeORTCpu'],
      batch: 1, input: [0.5, -1, 2], runs: 3, tolerance: 0.001 }, expected: 'success', assertions: [
      { path: 'structuredContent.result.runtimes', includesObject: { runtime: 'NNERuntimeORTCpu', ran: true }, label: 'ORT ran it' },
    ] },
    { scenario: 'Cleanup: the imported model', toolName: 'manage_asset', arguments: { action: 'delete', path: `${TEST_FOLDER}/ML/NN_Tiny` }, expected: 'success|not found' },
    { scenario: 'ERROR: verify_nne_model on an asset that is no model', toolName: 'manage_ai', arguments: { action: 'verify_nne_model', modelPath: `${TEST_FOLDER}/NoSuchModel_${ts}` }, expected: 'error|NOT_AN_NNE_MODEL' },
    { scenario: 'Cleanup: the playtest scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: PLAYTEST_TAG }, expected: 'success|not found' },

    // === CLEANUP ===
    { scenario: 'Cleanup: delete nav test actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: NAV_ACTOR }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete nav modifier volume', toolName: 'control_actor', arguments: { action: 'delete', actorName: NAV_VOLUME }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete nav link proxy', toolName: 'control_actor', arguments: { action: 'delete', actorName: NAV_LINK }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete smart link proxy', toolName: 'control_actor', arguments: { action: 'delete', actorName: SMART_LINK }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
  );
}

runToolTests('manage-ai', testCases, { absentOn: ['MASS_PLUGIN_NOT_ENABLED'] });

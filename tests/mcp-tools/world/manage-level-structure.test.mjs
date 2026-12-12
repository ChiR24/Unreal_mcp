#!/usr/bin/env node
/**
 * manage_level_structure Tool Integration Tests
 * Covers all 19 actions with concrete native payload contracts.
 */

import { runToolTests } from '../../test-runner.mjs';

const TEST_FOLDER = '/Game/MCPTest/WorldAssets';
const TEST_FOLDER_ALIAS = TEST_FOLDER.slice(1);
const ts = Date.now();
const LEVEL_NAME = `StructLevel_${ts}`;
const SUBLEVEL_NAME = `StructSublevel_${ts}`;
const LEVEL_PATH = `${TEST_FOLDER}/${LEVEL_NAME}`;
// A second saved level that is never opened: the level a "not open" refusal names, and an empty level to pack.
const CLOSED_LEVEL_NAME = `StructClosed_${ts}`;
const CLOSED_LEVEL_PATH = `${TEST_FOLDER}/${CLOSED_LEVEL_NAME}`;
const WP_AUDIT_PATH = `${TEST_FOLDER}/WPAudit_${ts}`;
const SUBLEVEL_PATH = `${TEST_FOLDER}/${SUBLEVEL_NAME}`;
const LEVEL_PATH_ALIAS = LEVEL_PATH.slice(1);
const SUBLEVEL_PATH_ALIAS = SUBLEVEL_PATH.slice(1);
const TEST_ACTOR = `StructActor_${ts}`;
const DATA_LAYER = `StructDataLayer_${ts}`;
const HLOD_LAYER = `StructHLOD_${ts}`;
const HLOD_FOLDER = `${TEST_FOLDER}/HLOD`;
const MINIMAP_VOLUME = `StructMiniMap_${ts}`;
const LEVEL_INSTANCE = `StructLevelInstance_${ts}`;
const PACKED_LEVEL = `StructPackedLevel_${ts}`;
const PACKED_BLUEPRINT = `${TEST_FOLDER}/${PACKED_LEVEL}`;
const TEMPLATE_MAP = '/Engine/Maps/Templates/Template_Default';
const SEQUENCE_NODE = `StructSequence_${ts}`;
const SEQUENCE_TARGET_NODE = `StructSequenceTarget_${ts}`;
const OVERLAP_NODE = `StructOverlap_${ts}`;
const DESTROY_NODE = `StructDestroy_${ts}`;
const LITERAL_NODE = `StructActorRef_${ts}`;
const MESH_NODE = `StructMeshGet_${ts}`;
const VISIBILITY_NODE = `StructVisibility_${ts}`;
const ACTOR_TAGS_NODE = `StructActorTags_${ts}`;
const LIGHT_COLOR_NODE = `StructLightColor_${ts}`;
const STREAMING_VOLUME = `StreamingVolume_${SUBLEVEL_PATH}`;

const testCases = [
  // === SETUP ===
  { scenario: 'Setup: spawn actor for data layer assignment', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: TEST_ACTOR, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },

  // === CREATE ===
  { scenario: 'CREATE: create_level', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: LEVEL_NAME, levelPath: TEST_FOLDER_ALIAS, bCreateWorldPartition: false, bUseExternalActors: false, loadAfterCreate: false, save: true }, expected: 'success|already exists' },
  { scenario: 'Setup: a second saved level that stays closed', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: CLOSED_LEVEL_NAME, levelPath: TEST_FOLDER_ALIAS, bCreateWorldPartition: false, bUseExternalActors: false, loadAfterCreate: false, save: true }, expected: 'success' },
  // parentLevel naming a level that is not open was checked to exist and then ignored: the sublevel streamed into the open one.
  { scenario: 'ERROR: create_sublevel refuses a parent level that is not open', toolName: 'manage_level_structure', arguments: { action: 'create_sublevel', sublevelName: SUBLEVEL_NAME, sublevelPath: SUBLEVEL_PATH_ALIAS, parentLevel: LEVEL_PATH_ALIAS, streamingMethod: 'Blueprint', save: true }, expected: 'error|PARENT_LEVEL_NOT_LOADED' },

  // === WORLD PARTITION GUARDED ACTIONS ===
  { scenario: 'TOGGLE: enable_world_partition', toolName: 'manage_level_structure', arguments: { action: 'enable_world_partition', bEnableWorldPartition: true, bUseExternalActors: false }, expected: 'success|cannot enable' },
  { scenario: 'CONFIG: configure_grid_size', toolName: 'manage_level_structure', arguments: { action: 'configure_grid_size', gridName: 'MainGrid', gridCellSize: 12800, loadingRange: 25600, bBlockOnSlowStreaming: false, priority: 0, createIfMissing: true }, expected: 'success|not enabled' },
  { scenario: 'CREATE: create_data_layer', toolName: 'manage_level_structure', arguments: { action: 'create_data_layer', dataLayerName: DATA_LAYER, dataLayerType: 'Runtime', bIsInitiallyVisible: true, bIsInitiallyLoaded: true, dataLayerAssetPath: '/Game/DataLayers', bIsPrivate: false }, expected: 'success|world partition|already exists' },
  { scenario: 'ERROR: create_data_layer refuses an asset folder in engine content', toolName: 'manage_level_structure', arguments: { action: 'create_data_layer', dataLayerName: 'DL_McpEngineFolder', dataLayerAssetPath: '/Engine/DataLayers' }, expected: 'error' },
  { scenario: 'ERROR: create_data_layer refuses a name an asset cannot take', toolName: 'manage_level_structure', arguments: { action: 'create_data_layer', dataLayerName: 'Bad Layer', dataLayerAssetPath: '/Game/DataLayers' }, expected: 'error' },
  { scenario: 'CONNECT: assign_actor_to_data_layer', toolName: 'manage_level_structure', arguments: { action: 'assign_actor_to_data_layer', actorName: TEST_ACTOR, dataLayerName: DATA_LAYER }, expected: 'success|world partition|not found' },
  { scenario: 'CONNECT: assign_actor_to_data_layer by actor path', toolName: 'manage_level_structure', arguments: { action: 'assign_actor_to_data_layer', actorPath: TEST_ACTOR, dataLayerName: DATA_LAYER }, expected: 'success|world partition|not found' },
  // An unknown layer type was written as nothing and answered success with layerTypeApplied false.
  { scenario: 'ERROR: configure_hlod_layer refuses an unknown layer type', toolName: 'manage_level_structure', arguments: { action: 'configure_hlod_layer', hlodLayerName: `${HLOD_LAYER}_Bad`, hlodLayerPath: HLOD_FOLDER, layerType: 'Nanite' }, expected: 'error|not an HLOD layer type' },
  { scenario: 'CONFIG: configure_hlod_layer', toolName: 'manage_level_structure', arguments: { action: 'configure_hlod_layer', hlodLayerName: HLOD_LAYER, hlodLayerPath: HLOD_FOLDER, cellSize: 12800, loadingDistance: 25600, layerType: 'Instancing', bIsSpatiallyLoaded: true }, expected: 'success|already exists' },
  { scenario: 'ERROR: build_hlods refuses an unknown mode', toolName: 'manage_level_structure', arguments: { action: 'build_hlods', mode: 'rebuild' }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'CREATE: create_minimap_volume', toolName: 'manage_level_structure', arguments: { action: 'create_minimap_volume', volumeName: MINIMAP_VOLUME, location: { x: 0, y: 0, z: 0 }, extent: { x: 1000, y: 1000, z: 1000 }, volumeLocation: { x: 0, y: 0, z: 0 }, volumeExtent: { x: 1000, y: 1000, z: 1000 } }, expected: 'success|world partition|already exists' },

  // === LEVEL BLUEPRINT ===
  // The level Blueprint cases edit the suite's own saved level: the level open until now may be an untitled one, whose
  // edits are gone once another level opens, and the cleanup below comes back to this one to remove its nodes.
  { scenario: 'Setup: open the structure test level', toolName: 'manage_level', arguments: { action: 'load', levelPath: LEVEL_PATH, streaming: false, discardUnsaved: true }, expected: 'success' },
  { scenario: 'Setup: the actor the level Blueprint binds to, in that level', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: TEST_ACTOR, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  // The sublevel streams into the suite's own saved level: create_sublevel saves the level it streams into, so the
  // delete at the end has a saved level to clean, whatever level the editor had open before the suite.
  { scenario: 'CREATE: create_sublevel', toolName: 'manage_level_structure', arguments: { action: 'create_sublevel', sublevelName: SUBLEVEL_NAME, sublevelPath: SUBLEVEL_PATH_ALIAS, streamingMethod: 'Blueprint', save: true }, expected: 'success|already exists' },
  { scenario: 'ERROR: create_sublevel refuses a path outside /Game', toolName: 'manage_level_structure', arguments: { action: 'create_sublevel', sublevelName: 'McpSubOutsideGame', sublevelPath: '/Engine/Maps', streamingMethod: 'Blueprint', save: true }, expected: 'error' },

  // === LEVEL CONFIG ===
  { scenario: 'CONFIG: configure_level_streaming', toolName: 'manage_level_structure', arguments: { action: 'configure_level_streaming', levelName: SUBLEVEL_PATH_ALIAS, streamingMethod: 'Blueprint', bShouldBeVisible: true, bShouldBlockOnLoad: false, bDisableDistanceStreaming: false }, expected: 'success|not found' },
  { scenario: 'CONFIG: set_streaming_distance', toolName: 'manage_level_structure', arguments: { action: 'set_streaming_distance', levelName: SUBLEVEL_PATH_ALIAS, streamingDistance: 5000, streamingUsage: 'LoadingAndVisibility', volumeLocation: { x: 0, y: 0, z: 0 }, createVolume: true }, expected: 'success|not found' },
  // The volume used to be scaled with no brush, bounds of zero that no viewer is ever inside.
  { scenario: 'ERROR: set_streaming_distance refuses a distance of 0', toolName: 'manage_level_structure', arguments: { action: 'set_streaming_distance', levelName: SUBLEVEL_PATH_ALIAS, streamingDistance: 0 }, expected: 'error|greater than 0' },

  { scenario: 'ACTION: open_level_blueprint', toolName: 'manage_level_structure', arguments: { action: 'open_level_blueprint' }, expected: 'success' },
  { scenario: 'ADD: add_level_blueprint_node', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ExecutionSequence', nodeName: SEQUENCE_NODE, nodePosition: { x: 200, y: 500 } }, expected: 'success|already exists|not found', captureResult: { key: 'lbpSequenceName', fromField: 'result.nodeName' } },
  { scenario: 'ADD: add_level_blueprint_node with functionName', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_CallFunction', functionName: 'PrintString' }, expected: 'success' },
  { scenario: 'REMOVE: remove_level_blueprint_node by name', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeName: 'K2Node_CallFunction_0', nodeId: '0F806A8F437089C69734C4BE30FA3B9D', save: false }, expected: 'success|not found' },
  { scenario: 'REMOVE: remove unbound call nodes', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', unboundOnly: true }, expected: 'success' },
  { scenario: 'ADD: add target level blueprint node', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ExecutionSequence', nodeName: SEQUENCE_TARGET_NODE, nodePosition: { x: 500, y: 100 } }, expected: 'success|already exists|not found', captureResult: { key: 'lbpSequenceTargetName', fromField: 'result.nodeName' } },
  { scenario: 'ADD: add_level_blueprint_node refuses a level that is not open', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ExecutionSequence', levelPath: CLOSED_LEVEL_PATH }, expected: 'error' },
  { scenario: 'CONNECT: connect_level_blueprint_nodes refuses a level that is not open', toolName: 'manage_level_structure', arguments: { action: 'connect_level_blueprint_nodes', sourceNodeName: SEQUENCE_NODE, targetNodeName: SEQUENCE_TARGET_NODE, levelPath: CLOSED_LEVEL_PATH }, expected: 'error' },
  { scenario: 'REMOVE: remove_level_blueprint_node refuses a level that is not open', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', unboundOnly: true, levelPath: CLOSED_LEVEL_PATH }, expected: 'error' },
  { scenario: 'CONNECT: connect_level_blueprint_nodes', toolName: 'manage_level_structure', arguments: { action: 'connect_level_blueprint_nodes', sourceNodeName: SEQUENCE_NODE, targetNodeName: SEQUENCE_TARGET_NODE, sourcePinName: 'then_0', targetPinName: 'execute' }, expected: 'success' },
  // Issue #675: a bound event and an actor reference used to come back unbound ("None (None)", "Unknown") as success.
  { scenario: 'ADD: add_level_blueprint_node binds an overlap event to a placed actor', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ActorBoundEvent', nodeName: OVERLAP_NODE, actorName: TEST_ACTOR, eventName: 'OnActorBeginOverlap', nodePosition: { x: 3000, y: 2000 } }, expected: 'success', captureResult: { key: 'lbpOverlapId', fromField: 'result.nodeId' } },
  { scenario: 'ADD: a second bound event for the same actor and event is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ActorBoundEvent', actorName: TEST_ACTOR, eventName: 'OnActorBeginOverlap', nodePosition: { x: 3000, y: 2400 } }, expected: 'error|ALREADY_EXISTS' },
  { scenario: 'ADD: an actor-bound event without its event is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ActorBoundEvent', actorName: TEST_ACTOR, nodePosition: { x: 3000, y: 2400 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: a misspelled actor event is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ActorBoundEvent', actorName: TEST_ACTOR, eventName: 'OnActorBeginOverlapp', nodePosition: { x: 3000, y: 2400 } }, expected: 'error|DELEGATE_NOT_FOUND' },
  { scenario: 'ADD: an actor-bound event for a missing actor is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ActorBoundEvent', actorName: `NoSuchActor_${ts}`, eventName: 'OnActorBeginOverlap', nodePosition: { x: 3000, y: 2400 } }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ADD: an actor reference without its actor is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_Literal', nodePosition: { x: 3000, y: 2400 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: actorName on a node that is not about an actor is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ExecutionSequence', actorName: TEST_ACTOR, nodePosition: { x: 3000, y: 2400 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: eventName on a node that is not a bound event is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ExecutionSequence', eventName: 'OnActorBeginOverlap', nodePosition: { x: 3000, y: 2400 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: add_level_blueprint_node references a placed actor', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_Literal', nodeName: LITERAL_NODE, actorName: TEST_ACTOR, nodePosition: { x: 3000, y: 2400 } }, expected: 'success', captureResult: { key: 'lbpLiteralId', fromField: 'result.nodeId' } },
  { scenario: 'ADD: destroy node for the overlapping actor', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'DestroyActor', nodeName: DESTROY_NODE, nodePosition: { x: 3600, y: 2000 } }, expected: 'success', captureResult: { key: 'lbpDestroyId', fromField: 'result.nodeId' } },
  { scenario: 'CONNECT: the bound event OtherActor drives further logic', toolName: 'manage_level_structure', arguments: { action: 'connect_level_blueprint_nodes', sourceNodeName: OVERLAP_NODE, sourcePinName: 'OtherActor', targetNodeName: DESTROY_NODE, targetPinName: 'self' }, expected: 'success' },
  { scenario: 'ADD: a function of another class binds through memberClass', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_CallFunction', nodeName: VISIBILITY_NODE, functionName: 'SetVisibility', memberClass: 'SceneComponent', nodePosition: { x: 3600, y: 2400 } }, expected: 'success', captureResult: { key: 'lbpVisibilityId', fromField: 'result.nodeId' } },
  { scenario: 'ADD: a memberClass that is not a class is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_CallFunction', functionName: 'SetVisibility', memberClass: `NoSuchClass_${ts}`, nodePosition: { x: 3600, y: 2800 } }, expected: 'error|FUNCTION_NOT_FOUND' },
  // A component function needs the component: a getter on the actor's class, fed from the actor's reference.
  { scenario: 'ADD: a getter reads a placed actor\'s component', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_VariableGet', nodeName: MESH_NODE, memberClass: 'StaticMeshActor', memberName: 'StaticMeshComponent', nodePosition: { x: 3300, y: 2800 } }, expected: 'success', captureResult: { key: 'lbpMeshId', fromField: 'result.nodeId' } },
  { scenario: 'CONNECT: the actor reference feeds the component getter', toolName: 'manage_level_structure', arguments: { action: 'connect_level_blueprint_nodes', sourceNodeName: LITERAL_NODE, sourcePinName: TEST_ACTOR, targetNodeName: MESH_NODE, targetPinName: 'self' }, expected: 'success' },
  { scenario: 'CONNECT: the component feeds its own function', toolName: 'manage_level_structure', arguments: { action: 'connect_level_blueprint_nodes', sourceNodeName: MESH_NODE, sourcePinName: 'StaticMeshComponent', targetNodeName: VISIBILITY_NODE, targetPinName: 'self' }, expected: 'success' },
  // MakeLinkTo linked any two pins, so a component wired into an actor target broke the level Blueprint's compile.
  { scenario: 'CONNECT: a component into an actor target is refused', toolName: 'manage_level_structure', arguments: { action: 'connect_level_blueprint_nodes', sourceNodeName: MESH_NODE, sourcePinName: 'StaticMeshComponent', targetNodeName: DESTROY_NODE, targetPinName: 'self' }, expected: 'error|CONNECTION_FAILED' },
  { scenario: 'ADD: a component the class does not have is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_VariableGet', memberClass: 'StaticMeshActor', memberName: `NoSuchComponent_${ts}`, nodePosition: { x: 3300, y: 3200 } }, expected: 'error|VARIABLE_NOT_FOUND' },
  { scenario: 'ADD: a getter without its member is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_VariableGet', nodePosition: { x: 3300, y: 3200 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: memberName on a node that is not a variable is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_ExecutionSequence', memberName: 'StaticMeshComponent', nodePosition: { x: 3300, y: 3200 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: memberName on a struct node, also a variable node, is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_BreakStruct', memberName: 'Tags', nodePosition: { x: 3300, y: 3200 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ADD: a setter of a read-only component is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_VariableSet', memberClass: 'StaticMeshActor', memberName: 'StaticMeshComponent', nodePosition: { x: 3300, y: 3200 } }, expected: 'error|VARIABLE_NOT_ACCESSIBLE' },
  { scenario: 'ADD: a property Blueprints cannot see is refused', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_VariableGet', memberClass: 'StaticMeshActor', memberName: 'bStaticMeshReplicateMovement', nodePosition: { x: 3300, y: 3200 } }, expected: 'error|VARIABLE_NOT_ACCESSIBLE' },
  // The level script actor is an Actor too; a named class still means the placed actor, so the getter keeps its self pin.
  { scenario: 'ADD: a getter on Actor keeps the self pin for a placed actor', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_VariableGet', nodeName: ACTOR_TAGS_NODE, memberClass: 'Actor', memberName: 'Tags', nodePosition: { x: 2400, y: 2400 } }, expected: 'success', captureResult: { key: 'lbpActorTagsId', fromField: 'result.nodeId' } },
  { scenario: 'CONNECT: the actor reference feeds the Actor getter', toolName: 'manage_level_structure', arguments: { action: 'connect_level_blueprint_nodes', sourceNodeName: LITERAL_NODE, sourcePinName: TEST_ACTOR, targetNodeName: ACTOR_TAGS_NODE, targetPinName: 'self' }, expected: 'success' },
  { scenario: 'SET: the Actor getter has the self pin a placed actor feeds (a pin it lacks lists its visible pins)', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: '${captured:lbpActorTagsId}', pinName: 'NoSuchPin', propertyValue: 'x', save: false }, expected: 'error|self (in)' },
  { scenario: 'ADD: a getter of the level Blueprint\'s inherited variable', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_VariableGet', memberName: 'Tags', nodePosition: { x: 2400, y: 2700 } }, expected: 'success', captureResult: { key: 'lbpOwnTagsGetId', fromField: 'result.nodeId' } },
  { scenario: 'ADD: a setter of the level Blueprint\'s inherited variable', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_VariableSet', memberName: 'Tags', nodePosition: { x: 2400, y: 3000 } }, expected: 'success', captureResult: { key: 'lbpOwnTagsSetId', fromField: 'result.nodeId' } },
  { scenario: 'ADD: a light color call whose color is a pin default', toolName: 'manage_level_structure', arguments: { action: 'add_level_blueprint_node', nodeClass: 'K2Node_CallFunction', nodeName: LIGHT_COLOR_NODE, functionName: 'SetLightColor', memberClass: 'LightComponent', nodePosition: { x: 3900, y: 2800 } }, expected: 'success', captureResult: [{ key: 'lbpLightColorId', fromField: 'result.nodeId' }, { key: 'lbpLightColorName', fromField: 'result.nodeName' }] },
  { scenario: 'SET: set_level_blueprint_pin_default sets a color pin from {r,g,b,a}', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: '${captured:lbpLightColorId}', pinName: 'NewLightColor', propertyValue: { r: 1, g: 0, b: 0, a: 1 }, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.appliedValue', includes: 'R=1', label: 'color stored on the pin' }, { path: 'structuredContent.result.saved', equals: false, label: 'level left unsaved' }] },
  // A node's name is the nodeName add_level_blueprint_node returned: the name asked for, or a free one beside it when the graph holds a node of that name.
  { scenario: 'SET: set_level_blueprint_pin_default finds a node by its name', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: '${captured:lbpLightColorName}', pinName: 'bSRGB', propertyValue: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.appliedValue', equals: 'false', label: 'bool stored on the pin' }] },
  { scenario: 'SET: a pin the node does not have is refused', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: '${captured:lbpLightColorId}', pinName: `NoSuchPin_${ts}`, propertyValue: 1 }, expected: 'error|PIN_NOT_FOUND' },
  { scenario: 'SET: an output pin is refused', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: '${captured:lbpMeshId}', pinName: 'StaticMeshComponent', propertyValue: 'None' }, expected: 'error|INVALID_PIN_DIRECTION' },
  { scenario: 'SET: a node the level Blueprint does not have is refused', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: `NoSuchNode_${ts}`, pinName: 'NewLightColor', propertyValue: 1 }, expected: 'error|NODE_NOT_FOUND' },
  { scenario: 'SET: set_level_blueprint_pin_default refuses a level that is not open', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: '${captured:lbpLightColorId}', pinName: 'NewLightColor', propertyValue: 1, levelPath: CLOSED_LEVEL_PATH }, expected: 'error' },
  { scenario: 'SET: set_level_blueprint_pin_default finds a node by its title', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: 'Set Light Color', pinName: 'bSRGB', propertyValue: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.nodeName', includes: LIGHT_COLOR_NODE, label: 'the titled node' }, { path: 'structuredContent.result.appliedValue', equals: 'false', label: 'bool stored on the pin' }] },
  { scenario: 'SET: a node that only contains the text is not taken', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: `LightColor_${ts}`, pinName: 'bSRGB', propertyValue: true }, expected: 'error|NODE_NOT_FOUND' },
  // The two sequence nodes share the title "Sequence": it names neither, so nothing is changed or removed.
  { scenario: 'SET: a title several nodes share is refused', toolName: 'manage_level_structure', arguments: { action: 'set_level_blueprint_pin_default', nodeId: 'Sequence', pinName: 'then_0', propertyValue: 1 }, expected: 'error|AMBIGUOUS_NODE' },
  { scenario: 'REMOVE: a title several nodes share is refused', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: 'Sequence' }, expected: 'error|AMBIGUOUS_NODE' },
  { scenario: 'Setup: a World Partition level to audit', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `WPAudit_${ts}`, levelPath: TEST_FOLDER, useWorldPartition: true, saveDirtyPackages: true }, expected: 'success|already exists' },
  { scenario: 'Setup: open it', toolName: 'manage_level', arguments: { action: 'load', levelPath: WP_AUDIT_PATH, streaming: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'AUDIT: audit_world_partition judges its grids and streaming', toolName: 'manage_level_structure', arguments: { action: 'audit_world_partition', speed: 1200, streamSeconds: 0.5, hotspotFactor: 4, hotspotMin: 50, maxAlwaysLoaded: 200 }, expected: 'success', assertions: [{ path: 'structuredContent.result.grids', minLength: 1, label: 'the runtime grids are read' }] },
  // The HLOD builder reads the saved files of a saved World Partition level, with nothing left unsaved: this one.
  { scenario: 'Setup: save every changed package for the HLOD builder', toolName: 'control_editor', arguments: { action: 'save_all' }, expected: 'success' },
  { scenario: 'ACTION: build_hlods mode delete removes the HLOD actors of a saved World Partition level', toolName: 'manage_level_structure', arguments: { action: 'build_hlods', mode: 'delete' }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.mode', equals: 'delete', label: 'the delete builder ran' },
    { path: 'structuredContent.result.levelPath', includes: `WPAudit_${ts}`, label: 'on the open level' },
    { path: 'structuredContent.result.reopened', equals: true, label: 'the level is open again' },
  ] },
  { scenario: 'Setup: back to the structure test level', toolName: 'manage_level', arguments: { action: 'load', levelPath: LEVEL_PATH, streaming: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Cleanup: remove the light color call by its name as nodeId', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpLightColorName}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.removedCount', equals: 1, label: 'one node removed' }] },
  { scenario: 'Cleanup: remove the sequence node', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpSequenceName}' }, expected: 'success' },
  { scenario: 'Cleanup: remove the target sequence node', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpSequenceTargetName}' }, expected: 'success' },
  { scenario: 'Cleanup: remove the bound event', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpOverlapId}' }, expected: 'success' },
  { scenario: 'Cleanup: remove the actor reference', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpLiteralId}' }, expected: 'success' },
  { scenario: 'Cleanup: remove the destroy node', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpDestroyId}' }, expected: 'success' },
  { scenario: 'Cleanup: remove the memberClass call', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpVisibilityId}' }, expected: 'success' },
  { scenario: 'Cleanup: remove the component getter', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpMeshId}' }, expected: 'success' },
  { scenario: 'Cleanup: remove the Actor getter', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpActorTagsId}' }, expected: 'success' },
  { scenario: 'Cleanup: remove the inherited variable getter', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpOwnTagsGetId}' }, expected: 'success' },
  { scenario: 'Cleanup: remove the inherited variable setter', toolName: 'manage_level_structure', arguments: { action: 'remove_level_blueprint_node', nodeId: '${captured:lbpOwnTagsSetId}' }, expected: 'success' },
  { scenario: 'COMPILE: read the open level path', toolName: 'manage_level_structure', arguments: { action: 'get_level_structure_info' }, expected: 'success', captureResult: { key: 'openLevelPath', fromField: 'result.levelStructureInfo.persistentLevel' } },
  // The suite's nodes are gone by now, so the open test level's own graph must compile.
  { scenario: 'COMPILE: blueprint compile takes the open level\'s path for its level Blueprint', toolName: 'manage_blueprint', arguments: { action: 'compile', blueprintPath: '${captured:openLevelPath}' }, expected: 'success', assertions: [{ path: 'structuredContent.result.compiled', equals: true, label: 'level Blueprint compiled' }] },
  { scenario: 'COMPILE: a level that is not open is refused with how to reach it', toolName: 'manage_blueprint', arguments: { action: 'compile', blueprintPath: CLOSED_LEVEL_PATH }, expected: 'error|not open in the editor' },

  // === LEVEL INSTANCE / PACKED LEVEL ===
  // The engine's default template map holds a floor mesh, so it can be both instanced and packed.
  { scenario: 'CREATE: create_level_instance loads the level it names', toolName: 'manage_level_structure', arguments: { action: 'create_level_instance', levelAssetPath: TEMPLATE_MAP, label: LEVEL_INSTANCE, location: { x: 5000, y: 0, z: 0 }, rotation: { pitch: 0, yaw: 90, roll: 0 }, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.loaded', equals: true, label: 'instanced level loaded' }, { path: 'structuredContent.result.childActorCount', gte: 1, label: 'instance holds the level actors' }] },
  { scenario: 'CREATE: create_level_instance of a missing level is refused', toolName: 'manage_level_structure', arguments: { action: 'create_level_instance', levelAssetPath: `${TEST_FOLDER}/NoSuchLevel_${ts}` }, expected: 'error|LEVEL_NOT_FOUND' },
  { scenario: 'Setup: a mesh asset beside the levels', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: '/Engine/BasicShapes/Cube', destinationPath: `${TEST_FOLDER}/SM_NotALevel_${ts}` }, expected: 'success' },
  { scenario: 'CREATE: create_level_instance of a mesh asset is refused, it holds no level', toolName: 'manage_level_structure', arguments: { action: 'create_level_instance', levelAssetPath: `${TEST_FOLDER}/SM_NotALevel_${ts}` }, expected: 'error|LEVEL_NOT_FOUND' },
  { scenario: 'CREATE: create_packed_level_actor bakes the level meshes', toolName: 'manage_level_structure', arguments: { action: 'create_packed_level_actor', levelAssetPath: TEMPLATE_MAP, blueprintPath: PACKED_BLUEPRINT, spawn: true, location: { x: 0, y: 5000, z: 0 }, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.instanceCount', gte: 1, label: 'meshes packed as instances' }, { path: 'structuredContent.result.ismComponentCount', gte: 1, label: 'instanced mesh components on the Blueprint' }] },
  // Packing a level opens no Content Drawer: its opening animation would hold the editor's responsive mode, and an
  // editor that never paints would tick no Play frame again.
  { scenario: 'PLAY: Play still runs after the pack', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: ['t >= 0'], holdSeconds: 1 }, expected: 'success', timeoutMs: 240000, assertions: [{ path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'Play ran its game time' }] },
  // The Blueprint above is unsaved (save false): a repeat must update it, not create over it (a modal overwrite dialog).
  { scenario: 'CREATE: create_packed_level_actor again updates the unsaved Blueprint', toolName: 'manage_level_structure', arguments: { action: 'create_packed_level_actor', levelAssetPath: TEMPLATE_MAP, blueprintPath: PACKED_BLUEPRINT, spawn: false, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.blueprintCreated', equals: false, label: 'existing Blueprint reused' }, { path: 'structuredContent.result.instanceCount', gte: 1, label: 'still packed' }] },
  { scenario: 'CREATE: create_packed_level_actor of an empty level into an existing Blueprint is refused', toolName: 'manage_level_structure', arguments: { action: 'create_packed_level_actor', levelAssetPath: CLOSED_LEVEL_PATH, blueprintPath: PACKED_BLUEPRINT, spawn: false, save: false }, expected: 'error|NOTHING_TO_PACK' },
  { scenario: 'CREATE: create_packed_level_actor of a level with no meshes is refused', toolName: 'manage_level_structure', arguments: { action: 'create_packed_level_actor', levelAssetPath: CLOSED_LEVEL_PATH, blueprintPath: `${TEST_FOLDER}/BPP_Empty_${ts}`, spawn: false }, expected: 'error|NOTHING_TO_PACK' },

  // === INFO ===
  { scenario: 'INFO: get_level_structure_info', toolName: 'manage_level_structure', arguments: { action: 'get_level_structure_info' }, expected: 'success' },
  { scenario: 'INFO: get_volumes_info via params passthrough', toolName: 'manage_level_structure', arguments: { action: 'get_volumes_info', params: { filter: 'Test' } }, expected: 'success' },

  // === CLEANUP ===
  { scenario: 'Cleanup: delete level instance', toolName: 'control_actor', arguments: { action: 'delete', actorName: LEVEL_INSTANCE }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete packed level actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: PACKED_LEVEL }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete packed level blueprint', toolName: 'manage_asset', arguments: { action: 'delete', path: PACKED_BLUEPRINT, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete minimap volume', toolName: 'control_actor', arguments: { action: 'delete', actorName: MINIMAP_VOLUME }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete streaming volume', toolName: 'control_actor', arguments: { action: 'delete', actorName: STREAMING_VOLUME }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete test actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: TEST_ACTOR }, expected: 'success|not found' },
  { scenario: 'Cleanup: unload sublevel', toolName: 'manage_level', arguments: { action: 'unload', levelPath: SUBLEVEL_PATH }, expected: 'success|not loaded|not found' },
  // An open level is never deleted (LEVEL_LOADED): the audit level opens in its place, and the cases below run there.
  { scenario: 'Cleanup: open the audit level so the structure test level can go', toolName: 'manage_level', arguments: { action: 'load', levelPath: WP_AUDIT_PATH, streaming: false, saveDirtyPackages: true }, expected: 'success' },
  // The structure test level streams the sublevel, saved and now closed: the delete takes the streaming level out of its
  // file, so no saved level keeps pointing at the deleted one.
  { scenario: 'Cleanup: delete SUBLEVEL_PATH, cleaning the level that streams it', toolName: 'manage_level', arguments: { action: 'delete', levelPath: SUBLEVEL_PATH }, expected: 'success', assertions: [
    { path: 'structuredContent.result.cleanedReferencingLevels', minLength: 1, label: 'the saved level that streamed it was cleaned' },
    { path: 'structuredContent.result.failedReferencingLevels', length: 0, label: 'no referencing level failed to save' },
  ] },
  { scenario: 'Cleanup: delete LEVEL_PATH', toolName: 'manage_level', arguments: { action: 'delete', levelPath: LEVEL_PATH }, expected: 'success' },
  { scenario: 'Cleanup: delete CLOSED_LEVEL_PATH', toolName: 'manage_level', arguments: { action: 'delete', levelPath: CLOSED_LEVEL_PATH }, expected: 'success' },
  { scenario: 'Cleanup: delete data layer asset', toolName: 'manage_asset', arguments: { action: 'delete', path: `/Game/DataLayers/${DATA_LAYER}`, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete HLOD asset', toolName: 'manage_asset', arguments: { action: 'delete', path: `${HLOD_FOLDER}/${HLOD_LAYER}`, force: true }, expected: 'success|not found' },
];

// === VOLUME ACTIONS ===
{
  /**
   * manage_level_structure volume action integration tests
   * Covers all 28 actions with proper setup/teardown sequencing.
   */

  const TEST_FOLDER = '/Game/MCPTest/WorldAssets';
  const ts = Date.now();
  const TEST_ACTOR = `TestActor_${ts}`;
  const TRIGGER_VOLUME = 'Testtrigger_volume';
  const BLOCKING_VOLUME = 'Testblocking_volume';
  const KILL_Z_VOLUME = 'Testkill_z_volume';
  const PHYSICS_VOLUME = 'Testphysics_volume';
  const CULL_DISTANCE_VOLUME = 'Testcull_distance_volume';
  const POST_PROCESS_VOLUME = 'Testpost_process_volume';

  testCases.push(
    // === SETUP ===
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'Setup: spawn test actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: TEST_ACTOR, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },

    // === CREATE ===
    { scenario: 'CREATE: create_trigger_volume', toolName: 'manage_level_structure', arguments: {"action": "create_trigger_volume", "volumeName": TRIGGER_VOLUME, "location": {"x": 0, "y": 0, "z": 0}, "extent": {"x": 100, "y": 100, "z": 100}}, expected: 'success|already exists' },
    // === ADD ===
    { scenario: 'ADD: add_trigger_volume', toolName: 'manage_level_structure', arguments: {"action": "add_trigger_volume", "actorPath": TEST_ACTOR, "volumeName": `${TRIGGER_VOLUME}_Actor`}, expected: 'success|already exists' },
    // === CREATE ===
    { scenario: 'CREATE: create_trigger_box', toolName: 'manage_level_structure', arguments: {"action": "create_trigger_box", "volumeName": "Testtrigger_box", "boxExtent": {"x": 100, "y": 100, "z": 100}}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_trigger_sphere', toolName: 'manage_level_structure', arguments: {"action": "create_trigger_sphere", "volumeName": "Testtrigger_sphere", "sphereRadius": 100, "rotation": {"pitch": 0, "yaw": 45, "roll": 0}}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_trigger_capsule', toolName: 'manage_level_structure', arguments: {"action": "create_trigger_capsule", "volumeName": "Testtrigger_capsule", "capsuleRadius": 50, "capsuleHalfHeight": 100}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_blocking_volume', toolName: 'manage_level_structure', arguments: {"action": "create_blocking_volume", "volumeName": BLOCKING_VOLUME, "extent": {"x": 100, "y": 100, "z": 100}}, expected: 'success|already exists' },
    // === ADD ===
    { scenario: 'ADD: add_blocking_volume', toolName: 'manage_level_structure', arguments: {"action": "add_blocking_volume", "actorPath": TEST_ACTOR, "volumeName": `${BLOCKING_VOLUME}_Actor`}, expected: 'success|already exists' },
    // === CREATE ===
    { scenario: 'CREATE: create_kill_z_volume', toolName: 'manage_level_structure', arguments: {"action": "create_kill_z_volume", "volumeName": KILL_Z_VOLUME, "extent": {"x": 100, "y": 100, "z": 100}}, expected: 'success|already exists' },
    // === ADD ===
    { scenario: 'ADD: add_kill_z_volume', toolName: 'manage_level_structure', arguments: {"action": "add_kill_z_volume", "actorPath": TEST_ACTOR, "volumeName": `${KILL_Z_VOLUME}_Actor`}, expected: 'success|already exists' },
    // === CREATE ===
    { scenario: 'CREATE: create_pain_causing_volume', toolName: 'manage_level_structure', arguments: {"action": "create_pain_causing_volume", "volumeName": "Testpain_causing_volume", "bPainCausing": false, "damagePerSec": 10}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_physics_volume', toolName: 'manage_level_structure', arguments: {"action": "create_physics_volume", "volumeName": PHYSICS_VOLUME, "bWaterVolume": false, "fluidFriction": 0.3}, expected: 'success|already exists' },
    // === ADD ===
    { scenario: 'ADD: add_physics_volume', toolName: 'manage_level_structure', arguments: {"action": "add_physics_volume", "actorPath": TEST_ACTOR, "volumeName": `${PHYSICS_VOLUME}_Actor`}, expected: 'success|already exists' },
    // === CREATE ===
    { scenario: 'CREATE: create_audio_volume', toolName: 'manage_level_structure', arguments: {"action": "create_audio_volume", "volumeName": "Testaudio_volume", "bEnabled": true}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_reverb_volume', toolName: 'manage_level_structure', arguments: {"action": "create_reverb_volume", "volumeName": "Testreverb_volume", "reverbVolume": 0.5, "fadeTime": 0.5}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_cull_distance_volume', toolName: 'manage_level_structure', arguments: {"action": "create_cull_distance_volume", "volumeName": CULL_DISTANCE_VOLUME, "cullDistances": [{"size": 100, "cullDistance": 1000}, {"size": 500, "cullDistance": 5000}]}, expected: 'success|already exists' },
    // === ADD ===
    { scenario: 'ADD: add_cull_distance_volume', toolName: 'manage_level_structure', arguments: {"action": "add_cull_distance_volume", "actorPath": TEST_ACTOR, "volumeName": `${CULL_DISTANCE_VOLUME}_Actor`}, expected: 'success|already exists' },
    // === CREATE ===
    { scenario: 'CREATE: create_precomputed_visibility_volume', toolName: 'manage_level_structure', arguments: {"action": "create_precomputed_visibility_volume", "volumeName": "Testprecomputed_visibility_volume"}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_lightmass_importance_volume', toolName: 'manage_level_structure', arguments: {"action": "create_lightmass_importance_volume", "volumeName": "Testlightmass_importance_volume"}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_nav_mesh_bounds_volume', toolName: 'manage_level_structure', arguments: {"action": "create_nav_mesh_bounds_volume", "volumeName": "Testnav_mesh_bounds_volume", "extent": {"x": 500, "y": 500, "z": 200}}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_nav_modifier_volume', toolName: 'manage_level_structure', arguments: {"action": "create_nav_modifier_volume", "volumeName": "Testnav_modifier_volume"}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_camera_blocking_volume', toolName: 'manage_level_structure', arguments: {"action": "create_camera_blocking_volume", "volumeName": "Testcamera_blocking_volume"}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_post_process_volume', toolName: 'manage_level_structure', arguments: {"action": "create_post_process_volume", "volumeName": POST_PROCESS_VOLUME, "priority": 0, "blendRadius": 100, "blendWeight": 1, "bUnbound": true}, expected: 'success|already exists' },
    // === ADD ===
    { scenario: 'ADD: add_post_process_volume', toolName: 'manage_level_structure', arguments: {"action": "add_post_process_volume", "actorPath": TEST_ACTOR, "volumeName": `${POST_PROCESS_VOLUME}_Actor`}, expected: 'success|already exists' },
    // === CONFIG ===
    { scenario: 'CONFIG: set_volume_extent', toolName: 'manage_level_structure', arguments: {"action": "set_volume_extent", "volumeName": TRIGGER_VOLUME, "extent": {"x": 150, "y": 150, "z": 150}}, expected: 'success' },
    { scenario: 'CONFIG: set_volume_bounds', toolName: 'manage_level_structure', arguments: {"action": "set_volume_bounds", "volumeName": BLOCKING_VOLUME, "bounds": [-100, -100, -100, 100, 100, 100]}, expected: 'success' },
    { scenario: 'CONFIG: set_volume_properties', toolName: 'manage_level_structure', arguments: {"action": "set_volume_properties", "volumeName": PHYSICS_VOLUME, "bWaterVolume": false, "fluidFriction": 0.3, "terminalVelocity": 4000}, expected: 'success' },
    // === DELETE ===
    { scenario: 'DELETE: remove_volume', toolName: 'manage_level_structure', arguments: {"action": "remove_volume", "volumeName": TRIGGER_VOLUME}, expected: 'success|not found' },
    // === INFO ===
    { scenario: 'INFO: get_volumes_info', toolName: 'manage_level_structure', arguments: {"action": "get_volumes_info", "filter": "Test"}, expected: 'success' },

    // === CREATE via the folded operation: one action, the class selects the native handler ===
    { scenario: 'CREATE: create_volume TriggerVolume', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'TriggerVolume', volumeName: 'TestVol_Trigger', location: { x: 0, y: 0, z: 0 }, rotation: { pitch: 0, yaw: 0, roll: 0 }, extent: { x: 100, y: 100, z: 100 }, save: false }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume TriggerBox', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'TriggerBox', volumeName: 'TestVol_Box', location: { x: 0, y: 0, z: 0 }, boxExtent: { x: 100, y: 100, z: 100 } }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume TriggerSphere', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'TriggerSphere', volumeName: 'TestVol_Sphere', location: { x: 0, y: 0, z: 0 }, sphereRadius: 100 }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume TriggerCapsule', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'TriggerCapsule', volumeName: 'TestVol_Capsule', location: { x: 0, y: 0, z: 0 }, capsuleRadius: 50, capsuleHalfHeight: 100 }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume BlockingVolume attached to actor', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'BlockingVolume', volumeName: 'TestVol_BlockingAttached', location: { x: 0, y: 0, z: 0 }, actorPath: TEST_ACTOR }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume PainCausingVolume', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'PainCausingVolume', volumeName: 'TestVol_Pain', location: { x: 0, y: 0, z: 0 }, bPainCausing: false, damagePerSec: 10 }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume PhysicsVolume', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'PhysicsVolume', volumeName: 'TestVol_Physics', location: { x: 0, y: 0, z: 0 }, bWaterVolume: false, fluidFriction: 0.3, terminalVelocity: 4000 }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume AudioVolume', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'AudioVolume', volumeName: 'TestVol_Audio', location: { x: 0, y: 0, z: 0 }, bEnabled: true }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume refuses a parameter its class ignores', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'AudioVolume', volumeName: 'TestVol_AudioBad', location: { x: 0, y: 0, z: 0 }, reverbVolume: 0.5 }, expected: 'error' },
    { scenario: 'CREATE: create_volume ReverbVolume', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'ReverbVolume', volumeName: 'TestVol_Reverb', location: { x: 0, y: 0, z: 0 }, reverbVolume: 0.5, fadeTime: 0.5 }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume KillZVolume at a kill height', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'KillZVolume', volumeName: 'TestVol_KillZ', location: { x: 0, y: 0, z: 0 }, killZHeight: -500 }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume CullDistanceVolume', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'CullDistanceVolume', volumeName: 'TestVol_Cull', location: { x: 0, y: 0, z: 0 }, cullDistances: [{ size: 100, cullDistance: 1000 }] }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_volume PostProcessVolume', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'PostProcessVolume', volumeName: 'TestVol_PostProcess', location: { x: 0, y: 0, z: 0 }, bUnbound: true, blendRadius: 100, blendWeight: 1, priority: 1, bEnabled: true, postProcessSettings: { exposureBias: 0.5, vignetteIntensity: 0.2 } }, expected: 'success|already exists' },
    { scenario: 'CONFIG: set_volume_properties on a post-process volume', toolName: 'manage_level_structure', arguments: { action: 'set_volume_properties', volumeName: 'TestVol_PostProcess', priority: 2, blendWeight: 0.5, bEnabled: true }, expected: 'success' },
    { scenario: 'CONFIG: set_volume_properties on a pain volume', toolName: 'manage_level_structure', arguments: { action: 'set_volume_properties', volumeName: 'TestVol_Pain', bPainCausing: true, damagePerSec: 5 }, expected: 'success' },
    { scenario: 'CONFIG: set_volume_properties on a reverb volume', toolName: 'manage_level_structure', arguments: { action: 'set_volume_properties', volumeName: 'TestVol_Reverb', reverbVolume: 0.4, fadeTime: 1 }, expected: 'success' },
    { scenario: 'DELETE: remove_volume TestVol_Reverb', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_Reverb' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_KillZ', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_KillZ' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_Trigger', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_Trigger' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_Box', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_Box' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_Sphere', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_Sphere' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_Capsule', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_Capsule' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_BlockingAttached', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_BlockingAttached' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_Pain', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_Pain' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_Physics', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_Physics' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_Audio', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_Audio' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_Cull', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_Cull' }, expected: 'success|not found' },
    { scenario: 'DELETE: remove_volume TestVol_PostProcess', toolName: 'manage_level_structure', arguments: { action: 'remove_volume', volumeName: 'TestVol_PostProcess' }, expected: 'success|not found' },

    // === CLEANUP ===
    // Every volume this block created. They carry FIXED names, so without this they
    // survived the run: the next run's create took the 'already exists' branch
    // against a stale actor, and the get_volumes_info filter above kept matching
    // volumes from previous runs. The TestVol_* block already removes each of its own.
    ...[
      `${TRIGGER_VOLUME}_Actor`,
      'Testtrigger_box', 'Testtrigger_sphere', 'Testtrigger_capsule',
      BLOCKING_VOLUME, `${BLOCKING_VOLUME}_Actor`,
      KILL_Z_VOLUME, `${KILL_Z_VOLUME}_Actor`,
      'Testpain_causing_volume',
      PHYSICS_VOLUME, `${PHYSICS_VOLUME}_Actor`,
      'Testaudio_volume', 'Testreverb_volume',
      CULL_DISTANCE_VOLUME, `${CULL_DISTANCE_VOLUME}_Actor`,
      'Testprecomputed_visibility_volume', 'Testlightmass_importance_volume',
      'Testnav_mesh_bounds_volume', 'Testnav_modifier_volume',
      'Testcamera_blocking_volume',
      POST_PROCESS_VOLUME, `${POST_PROCESS_VOLUME}_Actor`,
    ].map((volumeName) => ({
      scenario: `Cleanup: remove volume ${volumeName}`,
      toolName: 'manage_level_structure',
      arguments: { action: 'remove_volume', volumeName },
      expected: 'success|not found',
    })),
    { scenario: 'Cleanup: delete test actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: TEST_ACTOR }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
  );
}

// generate_dungeon: solved only, then built far from everything else (above the open world's landscape, inside its
// loading range) and proved on the level's collision; an impossible request by counting and one by search.
const DUNGEON = `McpDungeon_${ts}`;
const DUNGEON_ORIGIN = { x: 12000, y: -12000, z: 3000 };
testCases.push(
  { scenario: 'GENERATE: generate_dungeon solves a two-key layout without building', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', width: 12, height: 12, keys: 2, treasures: 1, seed: 3, minFloor: 40, maxFloor: 80, minDistance: 8, budgetMs: 10000, build: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.independentCheck', equals: 'passed', label: 'the grid check agrees' },
    { path: 'structuredContent.result.rows', length: 12, label: 'a row per cell row' },
    { path: 'structuredContent.result.keys', length: 2, label: 'two keys' },
  ] },
  { scenario: 'GENERATE: generate_dungeon names the counting conflict of minFloor over maxFloor', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', minFloor: 90, maxFloor: 50, build: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'impossible', label: 'no such dungeon' },
    { path: 'structuredContent.result.conflict', includes: 'floor_min', label: 'floor_min is in it' },
    { path: 'structuredContent.result.conflict', includes: 'floor_max', label: 'and floor_max' },
  ] },
  { scenario: 'GENERATE: generate_dungeon proves a full 3x3 floor impossible and shrinks the conflict', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', width: 5, height: 5, minFloor: 9, maxFloor: 9, minDistance: 0, build: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'impossible', label: 'no such dungeon' },
    { path: 'structuredContent.result.conflict', includes: 'floor_min', label: 'floor_min is in it' },
    { path: 'structuredContent.result.minimal', equals: true, label: 'every rule in it is needed' },
  ] },
  { scenario: 'GENERATE: generate_dungeon builds a dungeon the lock-and-key proof finds playable', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', keys: 2, seed: 3, name: DUNGEON, origin: DUNGEON_ORIGIN, cellSize: 400, wallHeight: 300, pawnClass: '/Script/Engine.Character' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.proof.verdict', equals: 'playable', label: 'playable on the level collision' },
    { path: 'structuredContent.result.proof.locks.0.status', equals: 'door', label: 'door 1 is a real door' },
    { path: 'structuredContent.result.proof.locks.1.status', equals: 'door', label: 'door 2 is a real door' },
    { path: 'structuredContent.result.proof.timing.redone', equals: 0, label: 'checked off the game thread' },
  ] },
  { scenario: 'ERROR: generate_dungeon refuses a name already built', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', name: DUNGEON, origin: DUNGEON_ORIGIN }, expected: 'error|NAME_TAKEN' },
  // Only a build looks at the level: a layout solved without one is free to share the name (and the solve runs off the game thread either way).
  { scenario: 'GENERATE: generate_dungeon solves under a built name without building', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', name: DUNGEON, keys: 2, seed: 3, build: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout, not NAME_TAKEN' }] },
  { scenario: 'Cleanup: delete the dungeon', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `mcp.dungeon:${DUNGEON}` }, expected: 'success' },
  // Classes of the caller's own: a marker for each key and an actor with no collision for each door, which the proof reads as standing nowhere.
  { scenario: 'GENERATE: generate_dungeon builds with key and door classes', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', seed: 5, name: `${DUNGEON}_Classes`, origin: DUNGEON_ORIGIN, keyClass: '/Script/Engine.TargetPoint', doorClass: '/Script/Engine.StaticMeshActor', pawnClass: '/Script/Engine.Character', material: '/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.proof.locks.0.status', equals: 'nowhere', label: 'a door with no collision stands nowhere' },
  ] },
  { scenario: 'Cleanup: delete the second dungeon', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `mcp.dungeon:${DUNGEON}_Classes` }, expected: 'success' },
  { scenario: 'ERROR: generate_dungeon refuses a width under 5', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', width: 3, build: false }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: generate_dungeon refuses a material that does not load', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', material: '/Game/MCPTest/NoSuchMaterial.NoSuchMaterial', build: false }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: generate_dungeon refuses a key class that is no actor', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', keyClass: '/Script/Engine.StaticMesh', build: false }, expected: 'error|CLASS_NOT_FOUND' },
);

// generate_scenario: seeded fixtures placed by the answer set solver on a floor of their own, kept as a file and placed
// again; a tight arrangement random draws would almost never meet is placed, and an impossible one names its conflict.
const SCENARIO = `McpScenario_${ts}`;
const SCENARIO_FILE = `McpScenarioFile_${ts}`;
const SCENE = {
  name: SCENARIO,
  region: { min: { x: 30000, y: -30000, z: 2400 }, max: { x: 32000, y: -28000, z: 3500 } },
  objects: [
    { id: 'crate', mesh: '/Engine/BasicShapes/Cube', count: [3, 5], yaw: [0, 90], scale: [0.8, 1.2], tags: [`McpScenarioCrate_${ts}`] },
    { id: 'goal', class: '/Script/Engine.TargetPoint' },
  ],
  require: [{ between: ['crate', 'goal'], min: 300 }, { between: ['crate', 'crate'], min: 200 }],
};
testCases.push(
  { scenario: 'Setup: a floor under both scenario variants', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `McpScenarioFloor_${ts}`, location: { x: 32500, y: -29000, z: 2500 }, scale: [60, 25, 0.2], tags: [`McpScenarioFloor_${ts}`] }, expected: 'success' },
  { scenario: 'GENERATE: generate_scenario draws two variants that keep every rule and spawns them', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', scenario: SCENE, seed: 4, variants: 2, variantOffset: { x: 3000, y: 0, z: 0 }, saveAs: SCENARIO_FILE, budgetMs: 20000 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'spawned', label: 'both variants were placed' },
    { path: 'structuredContent.result.variants.1.outcome', equals: 'found', label: 'the second one too' },
    { path: 'structuredContent.result.latticeCm', equals: 100, label: 'on the default lattice, the region\'s 20 m over 20' },
    { path: 'structuredContent.result.variants', length: 2, label: 'two variants' },
    { path: 'structuredContent.result.spawned', gte: 8, label: 'three or more crates and a goal in each' },
    { path: 'structuredContent.result.variants.0.actors.0.location.2', approximately: 2560, tolerance: 10.5, label: 'a crate (half height 40 to 60) set down on the floor top at 2510' },
    { path: 'structuredContent.result.savedAs', equals: SCENARIO_FILE, label: 'the scenario kept as a file' },
  ] },
  { scenario: 'READ: the spawned crates carry their tag', toolName: 'control_actor', arguments: { action: 'find_by_tag', tag: `McpScenarioCrate_${ts}` }, expected: 'success' },
  { scenario: 'ERROR: generate_scenario refuses a name already in the level', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', scenario: SCENE }, expected: 'error|NAME_TAKEN' },
  { scenario: 'GENERATE: the kept file drawn again from the same seed, without spawning', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', scenarioFile: SCENARIO_FILE, seed: 4, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'sampled', label: 'a dry run' },
    { path: 'structuredContent.result.spawned', equals: 0, label: 'nothing spawned' },
  ] },
  { scenario: 'ERROR: saveAs refuses a name already kept', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', scenario: { ...SCENE, name: `${SCENARIO}_Again` }, saveAs: SCENARIO_FILE, dryRun: true }, expected: 'error|NAME_TAKEN' },
  { scenario: 'GENERATE: replaceSaved writes over the kept file', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', scenario: { ...SCENE, name: `${SCENARIO}_Again` }, saveAs: SCENARIO_FILE, replaceSaved: true, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'sampled', label: 'a dry run' },
    { path: 'structuredContent.result.savedAs', equals: SCENARIO_FILE, label: 'kept under the same name' },
  ] },
  { scenario: 'GENERATE: a rule no placement can meet is proved impossible, with the rules that conflict', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', dryRun: true, scenario: { ...SCENE, name: `${SCENARIO}_Far`, require: [{ between: ['crate', 'goal'], min: 50000 }] } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'impossible', label: 'no placement exists' },
    { path: 'structuredContent.result.variants.0.conflict', includes: 'distance(crate, goal) >= 50000', label: 'the distance rule is in the conflict' },
    { path: 'structuredContent.result.variants.0.conflict', includes: 'count(crate) >= 3', label: 'with the counts that make it bind' },
    { path: 'structuredContent.result.variants.0.minimal', equals: true, label: 'each rule of it needed' },
  ] },
  { scenario: 'GENERATE: nine crates six metres apart in a 20 m square, which random draws all but never meet, are placed', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', dryRun: true, seed: 2, scenario: { name: `${SCENARIO}_Tight`, region: SCENE.region, objects: [{ id: 'crate', mesh: '/Engine/BasicShapes/Cube', count: 9 }], require: [{ between: ['crate', 'crate'], min: 600 }] } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'sampled', label: 'placed' },
    { path: 'structuredContent.result.variants.0.actors', length: 9, label: 'all nine' },
  ] },
  { scenario: 'ERROR: generate_scenario refuses a field of the wrong type', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', dryRun: true, scenario: { objects: [{ id: 'a', mesh: '/Engine/BasicShapes/Cube', onGround: 'yes' }] } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: generate_scenario refuses a lattice too fine for its region', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', dryRun: true, scenario: { latticeCm: 1, objects: [{ id: 'a', mesh: '/Engine/BasicShapes/Cube' }] } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: generate_scenario refuses a mesh that does not load', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', dryRun: true, scenario: { objects: [{ id: 'a', mesh: '/Game/MCPTest/NoSuchMesh.NoSuchMesh' }] } }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: generate_scenario refuses a rule naming an unknown object', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', dryRun: true, scenario: { objects: [{ id: 'a', mesh: '/Engine/BasicShapes/Cube' }], require: [{ between: ['a', 'b'], min: 1 }] } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: generate_scenario refuses a file never saved', toolName: 'manage_level_structure', arguments: { action: 'generate_scenario', scenarioFile: `NoSuchScenario_${ts}` }, expected: 'error|NOT_FOUND' },
  { scenario: 'Cleanup: delete the scenario variants', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `mcp.scenario:${SCENARIO}` }, expected: 'success' },
  { scenario: 'Cleanup: delete the scenario floor', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `McpScenarioFloor_${ts}` }, expected: 'success' },
);

runToolTests('manage-level-structure', testCases, { folder: TEST_FOLDER });

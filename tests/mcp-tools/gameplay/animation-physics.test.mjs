#!/usr/bin/env node
/**
 * animation_physics Tool Integration Tests
 * Covers all 55 actions with proper setup/teardown sequencing.
 */

import { runToolTests } from '../../test-runner.mjs';

const TEST_FOLDER = '/Game/MCPTest/AuthoringAssets';
const ts = Date.now();

// The skeleton created in setup - used by all CREATE actions that need a skeleton
const TEST_SKELETON_PATH = `${TEST_FOLDER}/SK_AnimPhys_${ts}`;
const TEST_IK_RIG_PATH = `${TEST_FOLDER}/Testik_rig`;
const TEST_IK_RETARGETER_PATH = `${TEST_FOLDER}/Testik_retargeter`;
const TEST_ANIM_SEQUENCE_PATH = `${TEST_FOLDER}/Testanimation_sequence`;
// The bare test skeleton carries no preview mesh, so retargeting and skinning
// are pointed at an engine skeletal mesh instead of inferring one.
const TEST_SKELETAL_MESH_PATH = '/Engine/EngineMeshes/SkeletalCube';
// The engine's tutorial mannequin: a humanoid whose IK Rig auto-characterizes into retarget chains.
const TEST_HUMANOID_MESH_PATH = '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP';
const TEST_HUMANOID_SKELETON_PATH = '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_Skeleton';
const TEST_HUMANOID_PHYSICS_ASSET_PATH = '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_PhysicsAsset';
const TEST_CHAIN_IK_RIG_PATH = `${TEST_FOLDER}/Testik_rig_humanoid`;
const TEST_CHAIN_RETARGETER_PATH = `${TEST_FOLDER}/Testik_retargeter_humanoid`;

const testCases = [
// === SETUP ===
{ scenario: 'Setup: delete stale test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|ASSET_NOT_FOUND|not found' },
{ scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
{ scenario: 'Setup: create test skeleton', toolName: 'animation_physics', arguments: { action: 'create_skeleton', path: TEST_SKELETON_PATH, rootBoneName: 'Root', save: true }, expected: 'success|already exists' },

// === CREATE (Animation Blueprints - need skeletonPath) ===
{ scenario: 'CREATE: create_animation_blueprint', toolName: 'animation_physics', arguments: {"action": "create_animation_blueprint", "name": "Testanimation_blueprint", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "parentClass": "AnimInstance"}, expected: 'success|already exists' },
{ scenario: 'CREATE: create_animation_bp', toolName: 'animation_physics', arguments: {"action": "create_animation_bp", "name": "Testanimation_bp", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "parentClass": "AnimInstance"}, expected: 'success|already exists' },
{ scenario: 'CREATE: create_anim_blueprint', toolName: 'animation_physics', arguments: {"action": "create_anim_blueprint", "name": "Testanim_blueprint", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "parentClass": "AnimInstance"}, expected: 'success|already exists' },

// === CREATE (Blend Spaces - need skeletonPath) ===
{ scenario: 'CREATE: create_blend_space', toolName: 'animation_physics', arguments: {"action": "create_blend_space", "name": "Testblend_space", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH}, expected: 'success|already exists' },
{ scenario: 'CREATE: create_blend_space_1d', toolName: 'animation_physics', arguments: {"action": "create_blend_space_1d", "name": "Testblend_space_1d", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "axisName": "Speed", "axisMin": 0, "axisMax": 600, "save": true}, expected: 'success|already exists' },
{ scenario: 'CREATE: create_blend_space_2d', toolName: 'animation_physics', arguments: {"action": "create_blend_space_2d", "name": "Testblend_space_2d", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "horizontalAxisName": "Direction", "horizontalMin": -180, "horizontalMax": 180, "verticalAxisName": "Speed", "verticalMin": 0, "verticalMax": 600}, expected: 'success|already exists' },

  // === CREATE (Blend Tree - needs blueprintPath to existing AnimBP) ===
  // ANIMGRAPH_MODULE_UNAVAILABLE: primary intent since AnimGraph BlendTree headers may not be compiled in
  { scenario: 'CREATE: create_blend_tree', toolName: 'animation_physics', arguments: {"action": "create_blend_tree", "name": "Testblend_tree", "treeName": "Testblend_tree", "animations": [], "connectToOutput": false, "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`}, expected: 'success|ANIMGRAPH_MODULE_UNAVAILABLE|already exists' },

// === CREATE (Procedural Anim - needs skeletonPath) ===
{ scenario: 'CREATE: create_procedural_anim', toolName: 'animation_physics', arguments: {"action": "create_procedural_anim", "name": "Testprocedural_anim", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "boneTracks": [{"boneName": "Root", "frames": [{"frame": 0}]}], "numFrames": 30, "frameRate": 30, "save": true}, expected: 'success|already exists' },
{ scenario: 'ERROR: create_procedural_anim over the clip at a rate it cannot reach', toolName: 'animation_physics', arguments: { action: 'create_procedural_anim', name: 'Testprocedural_anim', path: TEST_FOLDER, skeletonPath: TEST_SKELETON_PATH, boneTracks: [{ boneName: 'Root', frames: [{ frame: 0 }] }], numFrames: 5, frameRate: 2147483647, save: true }, expected: { condition: 'error', errorPattern: 'INVALID_FRAME_RATE' } },
{ scenario: 'VERIFY: the refused rate left the clip as it was', toolName: 'animation_physics', arguments: { action: 'get_animation_info', assetPath: `${TEST_FOLDER}/Testprocedural_anim` }, expected: 'success', assertions: [{ path: 'structuredContent.result.frameRate', equals: 30, label: 'still 30 fps' }, { path: 'structuredContent.result.numBoneTracks', equals: 1, label: 'its Root track kept' }] },
{ scenario: 'ERROR: create_procedural_anim of a new clip at that rate', toolName: 'animation_physics', arguments: { action: 'create_procedural_anim', name: 'Testprocedural_anim_fast', path: TEST_FOLDER, skeletonPath: TEST_SKELETON_PATH, boneTracks: [{ boneName: 'Root', frames: [{ frame: 0 }] }], numFrames: 5, frameRate: 2147483647, save: true }, expected: { condition: 'error', errorPattern: 'INVALID_FRAME_RATE' } },
{ scenario: 'VERIFY: the refused new clip was not kept', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${TEST_FOLDER}/Testprocedural_anim_fast` }, expected: 'success', assertions: [{ path: 'structuredContent.result.exists', equals: false, label: 'no clip at Testprocedural_anim_fast' }] },

// === CREATE (Aim Offset - needs skeletonPath) ===
{ scenario: 'CREATE: create_aim_offset', toolName: 'animation_physics', arguments: {"action": "create_aim_offset", "name": "Testaim_offset", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH}, expected: 'success|already exists' },

// === ADD (Aim Offset Sample - needs assetPath to the aim offset) ===
{ scenario: 'Setup: the procedural clip made mesh-space additive, the kind an Aim Offset takes', toolName: 'animation_physics', arguments: { action: 'set_additive_settings', assetPath: `${TEST_FOLDER}/Testprocedural_anim`, additiveAnimType: 'MeshSpaceAdditive', basePoseType: 'RefPose', save: true }, expected: 'success' },
{ scenario: 'ADD: add_aim_offset_sample', toolName: 'animation_physics', arguments: {"action": "add_aim_offset_sample", "assetPath": `${TEST_FOLDER}/Testaim_offset`, "animationPath": `${TEST_FOLDER}/Testprocedural_anim`, "yaw": 0, "pitch": 0, "save": true}, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
{ scenario: 'ERROR: add_aim_offset_sample where a sample already is', toolName: 'animation_physics', arguments: { action: 'add_aim_offset_sample', assetPath: `${TEST_FOLDER}/Testaim_offset`, animationPath: `${TEST_FOLDER}/Testprocedural_anim`, yaw: 0, pitch: 0, save: false }, expected: 'error|SAMPLE_REJECTED' },

// === CREATE (State Machine - needs blueprintPath) ===
{ scenario: 'CREATE: create_state_machine', toolName: 'animation_physics', arguments: {"action": "create_state_machine", "machineName": "Teststate_machine", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`}, expected: 'success|already exists' },
{ scenario: 'CREATE: create_state_machine with states and transitions', toolName: 'animation_physics', arguments: {"action": "create_state_machine", "machineName": "Teststate_machine_seeded", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "states": [{"name": "SeededIdle"}, {"name": "SeededRun"}], "transitions": [{"sourceState": "SeededIdle", "targetState": "SeededRun"}]}, expected: 'success|already exists' },

// === ADD (State Machine - needs blueprintPath) ===
{ scenario: 'ADD: add_state_machine', toolName: 'animation_physics', arguments: {"action": "add_state_machine", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "stateMachineName": "Teststate_machine", "positionX": 200, "positionY": 0, "save": true}, expected: 'success|already exists' },

// === ADD (State - needs blueprintPath and stateMachineName) ===
{ scenario: 'ADD: add_state', toolName: 'animation_physics', arguments: {"action": "add_state", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "stateMachineName": "Teststate_machine", "stateName": "Teststate"}, expected: 'success|already exists' },

// === ADD (Transition - needs blueprintPath, stateMachineName, fromState, toState) ===
{ scenario: 'ADD: add_transition', toolName: 'animation_physics', arguments: {"action": "add_transition", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "stateMachineName": "Teststate_machine", "fromState": "Teststate", "toState": "Teststate", "crossfadeDuration": 0.25, "save": true}, expected: 'success|already exists' },

// === CONFIG (Transition Rules - needs blueprintPath) ===
{ scenario: 'CONFIG: set_transition_rules', toolName: 'animation_physics', arguments: {"action": "set_transition_rules", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "stateMachineName": "Teststate_machine", "fromState": "Teststate", "toState": "Teststate", "blendTime": 0.2}, expected: 'success' },
// Timing and flags: crossfadeDuration is the native spelling of blendTime, and
// automaticRule/bidirectional are only applied when actually passed.
{ scenario: 'CONFIG: set_transition_rules timing and flags', toolName: 'animation_physics', arguments: {"action": "set_transition_rules", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "stateMachineName": "Teststate_machine", "fromState": "Teststate", "toState": "Teststate", "crossfadeDuration": 0.35, "priorityOrder": 1, "automaticRule": false, "bidirectional": false}, expected: 'success' },
// The condition needs a variable on the test Animation Blueprint, which it may
// not carry; a missing one is reported, never silently ignored.
{ scenario: 'Setup: add Speed variable for the transition condition', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: `${TEST_FOLDER}/Testanimation_blueprint`, variableName: 'Speed', variableType: 'float' }, expected: 'success|already exists' },
{ scenario: 'CONFIG: set_transition_rules condition', toolName: 'animation_physics', arguments: {"action": "set_transition_rules", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "stateMachineName": "Teststate_machine", "fromState": "Teststate", "toState": "Teststate", "conditionVariable": "Speed", "conditionComparison": "greater", "conditionValue": 10}, expected: 'success|TRANSITION_RULE_FAILED' },

// === DELETE (Transition - runs after the rule cases above, which need it) ===
{ scenario: 'DELETE: delete_transition', toolName: 'animation_physics', arguments: {"action": "delete_transition", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "stateMachineName": "Teststate_machine", "fromState": "Teststate", "toState": "Teststate"}, expected: 'success|TRANSITION_NOT_FOUND' },

// === ADD (Blend Node - needs blueprintPath) ===
{ scenario: 'ADD: add_blend_node', toolName: 'animation_physics', arguments: {"action": "add_blend_node", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "blendType": "TwoWayBlend", "nodeName": "Testblend_node"}, expected: 'success|already exists' },
{ scenario: 'ADD: add_blend_node BlendListByBool', toolName: 'animation_physics', arguments: {"action": "add_blend_node", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "blendType": "BlendListByBool", "nodeName": "Testblend_bool", "positionX": 400, "positionY": 200, "save": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.nodeType', equals: 'BlendListByBool', label: 'BlendListByBool is created, not a TwoWayBlend' }] },

// === ADD (Cached Pose - needs blueprintPath) ===
{ scenario: 'ADD: add_cached_pose', toolName: 'animation_physics', arguments: {"action": "add_cached_pose", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "cacheName": "Testcached_pose", "positionX": 600, "positionY": 0}, expected: 'success|already exists' },
{ scenario: 'ERROR: add_cached_pose refuses a cache name the Blueprint has', toolName: 'animation_physics', arguments: {"action": "add_cached_pose", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "cacheName": "Testcached_pose", "positionX": 900, "positionY": 0}, expected: 'error|CACHE_NAME_TAKEN' },

// === ADD (Slot Node - needs blueprintPath) ===
{ scenario: 'ADD: add_slot_node', toolName: 'animation_physics', arguments: {"action": "add_slot_node", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "slotName": "Testslot_node", "groupName": "DefaultGroup", "positionX": 800, "positionY": 0}, expected: 'success|already exists', assertions: [
  { path: 'structuredContent.result.slotName', equals: 'Testslot_node', label: 'the node plays the bare slot name montages use' },
  { path: 'structuredContent.result.groupName', equals: 'DefaultGroup', label: 'the slot group is reported' },
] },
{ scenario: 'ADD: add_layered_blend_per_bone', toolName: 'animation_physics', arguments: {"action": "add_layered_blend_per_bone", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "layerSetup": [{"branchFilters": [{"boneName": "Root", "blendDepth": 1}]}]}, expected: 'success|ANIMGRAPH_MODULE_UNAVAILABLE', assertions: [{ path: 'structuredContent.result.layerCount', equals: 1, label: 'layerSetup is applied to the node' }] },
{ scenario: 'ADD: add_layered_blend_per_bone from boneName', toolName: 'animation_physics', arguments: {"action": "add_layered_blend_per_bone", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "boneName": "Root", "positionX": 1000, "positionY": 200, "save": true}, expected: 'success|ANIMGRAPH_MODULE_UNAVAILABLE' },
{ scenario: 'CONFIG: set_anim_graph_node_value', toolName: 'animation_physics', arguments: {"action": "set_anim_graph_node_value", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "nodeName": "Testblend_node", "propertyName": "NodeComment", "value": "MCPUpdatedBlendNode", "save": true}, expected: 'success|ANIMGRAPH_MODULE_UNAVAILABLE|NODE_NOT_FOUND|PROPERTY_NOT_FOUND' },

// === CREATE (Control Rig - needs skeletonPath) ===
{ scenario: 'CREATE: create_control_rig', toolName: 'animation_physics', arguments: {"action": "create_control_rig", "name": "Testcontrol_rig", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "modularRig": false, "save": true}, expected: 'success|already exists|NOT_AVAILABLE' },
{ scenario: 'INFO: list_rig_units finds Set Transform', toolName: 'animation_physics', arguments: { action: 'list_rig_units', query: 'set transform', limit: 5 }, expected: 'success', assertions: [{ path: 'structuredContent.result.matched', gte: 1, label: 'a Set Transform unit is listed' }] },
{ scenario: 'EDIT: edit_control_rig builds a graph and hierarchy in steps', toolName: 'animation_physics', arguments: { action: 'edit_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, steps: [{ edit: 'add_unit', unit: 'BeginExecution', name: 'ForwardsSolve', position: [0, 0] }, { edit: 'add_unit', unit: 'SetTransform', name: 'SetRoot' }, { edit: 'set_pin', pin: 'SetRoot.Weight', value: 0.5 }, { edit: 'connect', from: 'ForwardsSolve.ExecutePin', to: 'SetRoot.ExecutePin' }, { edit: 'import_bones', skeletonPath: TEST_SKELETON_PATH }, { edit: 'add_null', name: 'TestNull', location: [0, 0, 10], rotation: [0, 0, 0], scale: [1, 1, 1], global: false }, { edit: 'add_control', name: 'TestCtrl', parent: 'TestNull', controlType: 'float' }], save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.applied', equals: 7, label: 'every step applied' }] },
{ scenario: 'INFO: get_control_rig reads one node with its member pins', toolName: 'animation_physics', arguments: { action: 'get_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, node: 'SetRoot' }, expected: 'success' },
{ scenario: 'INFO: get_control_rig reads the main graph named by its model name', toolName: 'animation_physics', arguments: { action: 'get_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, graph: 'RigVMModel' }, expected: 'success', assertions: [
  { path: 'structuredContent.result.graph', equals: 'RigVMModel', label: 'the graph named' },
  { path: 'structuredContent.result.nodes', includesObject: { name: 'SetRoot' }, label: 'its nodes' }] },
{ scenario: 'ERROR: get_control_rig with a graph the rig does not have lists its graphs', toolName: 'animation_physics', arguments: { action: 'get_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, graph: 'NoSuchGraph' }, expected: 'error|GRAPH_NOT_FOUND' },
{ scenario: 'EDIT: edit_control_rig disconnects pins', toolName: 'animation_physics', arguments: { action: 'edit_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, edit: 'disconnect', from: 'ForwardsSolve.ExecutePin', to: 'SetRoot.ExecutePin' }, expected: 'success' },
{ scenario: 'EDIT: edit_control_rig sets one pin', toolName: 'animation_physics', arguments: { action: 'edit_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, edit: 'set_pin', pin: 'SetRoot.Weight', value: 1 }, expected: 'success' },
{ scenario: 'EDIT: edit_control_rig places a unit', toolName: 'animation_physics', arguments: { action: 'edit_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, edit: 'add_unit', unit: 'SetTransform', name: 'SetOther', position: [300, 200] }, expected: 'success' },
{ scenario: 'EDIT: edit_control_rig adds a bool control', toolName: 'animation_physics', arguments: { action: 'edit_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, edit: 'add_control', name: 'TestFlag', parent: 'TestNull', controlType: 'bool', global: false }, expected: 'success' },
{ scenario: 'EDIT: edit_control_rig adds a bone under the null', toolName: 'animation_physics', arguments: { action: 'edit_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, edit: 'add_bone', name: 'TestBone', parent: 'TestNull' }, expected: 'success' },
{ scenario: 'EDIT: edit_control_rig removes an element and a node', toolName: 'animation_physics', arguments: { action: 'edit_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, steps: [{ edit: 'remove_element', name: 'TestCtrl' }, { edit: 'remove_node', node: 'SetRoot' }] }, expected: 'success' },
{ scenario: 'ERROR: edit_control_rig refuses an unknown unit', toolName: 'animation_physics', arguments: { action: 'edit_control_rig', assetPath: `${TEST_FOLDER}/Testcontrol_rig`, edit: 'add_unit', unit: 'NoSuchRigUnit' }, expected: 'error|UNIT_NOT_FOUND' },

// === CREATE (IK Rig - explicit retargeter dependency; unavailable on some engine builds) ===
{ scenario: 'SETUP: create IK Rig for retargeter', toolName: 'animation_physics', arguments: {"action": "create_ik_rig", "name": "Testik_rig", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH}, expected: 'success|IKRIG_FACTORY_UNAVAILABLE|NOT_SUPPORTED|already exists' },
{ scenario: 'ERROR: create_ik_retargeter refuses a rig that does not load', toolName: 'animation_physics', arguments: { action: 'create_ik_retargeter', name: 'Testik_retargeter_missing_rig', path: TEST_FOLDER, sourceIKRigPath: `${TEST_FOLDER}/IKR_DoesNotExist` }, expected: 'error|IK Rig not found' },
{ scenario: 'CREATE: create_ik_retargeter', toolName: 'animation_physics', arguments: {"action": "create_ik_retargeter", "name": "Testik_retargeter", "path": TEST_FOLDER, "sourceIKRigPath": TEST_IK_RIG_PATH, "targetIKRigPath": TEST_IK_RIG_PATH, "save": true}, expected: 'success|IKRETARGET_FACTORY_UNAVAILABLE|NOT_SUPPORTED|already exists' },
// The test IK Rig carries no retarget chains, so auto-mapping succeeds with what exists and a named chain is refused.
// The rig above is built on a bare skeleton and has no retarget chains, so auto-mapping has nothing to map.
{ scenario: 'CONFIG: set_retarget_chain_mapping on rigs without chains is refused', toolName: 'animation_physics', arguments: { action: 'set_retarget_chain_mapping', assetPath: TEST_IK_RETARGETER_PATH, autoMap: true }, expected: 'error|NO_RETARGET_CHAINS' },
{ scenario: 'SETUP: IK Rig with retarget chains from a humanoid mesh', toolName: 'animation_physics', arguments: { action: 'create_ik_rig', name: 'Testik_rig_humanoid', path: TEST_FOLDER, skeletalMeshPath: TEST_HUMANOID_MESH_PATH, save: true }, expected: 'success|already exists' },
{ scenario: 'SETUP: retargeter between the humanoid rigs', toolName: 'animation_physics', arguments: { action: 'create_ik_retargeter', name: 'Testik_retargeter_humanoid', path: TEST_FOLDER, sourceIKRigPath: TEST_CHAIN_IK_RIG_PATH, targetIKRigPath: TEST_CHAIN_IK_RIG_PATH, save: true }, expected: 'success|already exists' },
{ scenario: 'CONFIG: set_retarget_chain_mapping auto-maps the chains', toolName: 'animation_physics', arguments: { action: 'set_retarget_chain_mapping', assetPath: TEST_CHAIN_RETARGETER_PATH, autoMap: true, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.mapping', includesObject: { targetChain: 'LeftArm', sourceChain: 'LeftArm' }, label: 'same-named chain mapped and read back' }] },
{ scenario: 'CONFIG: set_retarget_chain_mapping maps one chain', toolName: 'animation_physics', arguments: { action: 'set_retarget_chain_mapping', assetPath: TEST_CHAIN_RETARGETER_PATH, targetChain: 'LeftArm', sourceChain: 'RightArm', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.mapping', includesObject: { targetChain: 'LeftArm', sourceChain: 'RightArm' }, label: 'mapping reads back the set source chain' }] },
{ scenario: 'CONFIG: set_retarget_chain_mapping clears one chain', toolName: 'animation_physics', arguments: { action: 'set_retarget_chain_mapping', assetPath: TEST_CHAIN_RETARGETER_PATH, targetChain: 'LeftArm', sourceChain: 'None', save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.mapping', includesObject: { targetChain: 'LeftArm', sourceChain: 'None' }, label: 'chain reads back unmapped' }] },
{ scenario: 'CONFIG: set_retarget_chain_mapping to a chain the rig lacks is refused', toolName: 'animation_physics', arguments: { action: 'set_retarget_chain_mapping', assetPath: TEST_CHAIN_RETARGETER_PATH, targetChain: 'NoSuchChain', sourceChain: 'None' }, expected: 'error|CHAIN_NOT_FOUND' },
// Retargeting through an explicit retargeter, with both proportion meshes named
// rather than inferred from the skeletons' preview meshes.
{ scenario: 'ACTION: setup_retargeting', toolName: 'animation_physics', arguments: {"action": "setup_retargeting", "sourceSkeleton": TEST_SKELETON_PATH, "targetSkeleton": TEST_SKELETON_PATH, "assets": [TEST_ANIM_SEQUENCE_PATH], "savePath": TEST_FOLDER, "suffix": "_Retargeted", "overwrite": true, "sourceMesh": TEST_SKELETAL_MESH_PATH, "targetMesh": TEST_SKELETAL_MESH_PATH, "retargeterPath": TEST_IK_RETARGETER_PATH}, expected: 'success|NOT_SUPPORTED|ASSET_NOT_FOUND|not found' },

// === ACTION (Skin a static mesh onto a skeleton so it deforms with the body) ===
// A database that is not there is NOT_FOUND (the suite runs where the PoseSearch plugin is on).
{ scenario: 'ERROR: get_pose_search_database names a database that is not there', toolName: 'animation_physics', arguments: { action: 'get_pose_search_database', databasePath: '/Game/MCPTest/NoSuchDatabase_MCP' }, expected: 'error|NOT_FOUND' },
{ scenario: 'ERROR: add_pose_search_entry names a database that is not there', toolName: 'animation_physics', arguments: { action: 'add_pose_search_entry', databasePath: '/Game/MCPTest/NoSuchDatabase_MCP', animationPath: '/Game/MCPTest/NoSuchAnim_MCP' }, expected: 'error|NOT_FOUND' },
{ scenario: 'ERROR: create_pose_search_database needs a name', toolName: 'animation_physics', arguments: { action: 'create_pose_search_database', name: '', path: '/Game/MCPTest', schemaPath: '/Game/MCPTest/NoSuchSchema_MCP' }, expected: 'error|INVALID_ARGUMENT' },
{ scenario: 'ERROR: get_chooser_table names a table that is not there', toolName: 'animation_physics', arguments: { action: 'get_chooser_table', chooserPath: '/Game/MCPTest/NoSuchChooser_MCP', contextObject: '/Game/MCPTest/NoSuchChooser_MCP', objectClass: '/Script/Engine.AnimSequence' }, expected: 'error|NOT_FOUND' },
{ scenario: 'ACTION: skin_mesh_to_skeleton', toolName: 'animation_physics', arguments: {"action": "skin_mesh_to_skeleton", "staticMeshPath": "/Engine/BasicShapes/Cube", "skeletonPath": TEST_SKELETON_PATH, "outputPath": `${TEST_FOLDER}/SKM_SkinTest`, "sourceSkeletalMesh": TEST_SKELETAL_MESH_PATH, "save": true}, expected: 'success|already exists|ASSET_NOT_FOUND|not found' },

// === ACTION (Setup IK - needs name and skeletonPath) ===
{ scenario: 'ACTION: setup_ik', toolName: 'animation_physics', arguments: {"action": "setup_ik", "name": "TestIK", "skeletonPath": TEST_SKELETON_PATH}, expected: 'success|already exists' },
{ scenario: 'ACTION: setup_ik again keeps the rig and says so', toolName: 'animation_physics', arguments: {"action": "setup_ik", "name": "TestIK", "skeletonPath": TEST_SKELETON_PATH}, expected: 'success', assertions: [{ path: 'structuredContent.result.existingAsset', equals: true, label: 'the rig already there is reported as kept, not created' }] },

// === CREATE (Pose Library - needs skeletonPath) ===

// === CREATE (Animation Asset - needs skeletonPath) ===
{ scenario: 'CREATE: create_animation_asset', toolName: 'animation_physics', arguments: {"action": "create_animation_asset", "name": "Testanimation_asset", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "assetType": "sequence"}, expected: 'success|already exists' },
{ scenario: 'CREATE: create_animation_asset montage', toolName: 'animation_physics', arguments: {"action": "create_animation_asset", "name": "Testanimation_asset_montage", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "assetType": "montage"}, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.assetType', equals: 'Montage', label: 'assetType montage creates a montage' }] },

// === CREATE (Animation Sequence - needs skeletonPath) ===
{ scenario: 'CREATE: create_animation_sequence', toolName: 'animation_physics', arguments: {"action": "create_animation_sequence", "name": "Testanimation_sequence", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH}, expected: 'success|already exists' },

// === CONFIG (the animation an asset player plays: found by the nodeId add_state reported, written through the node's setter) ===
{ scenario: 'ADD: add_state with a Sequence Player in its graph', toolName: 'animation_physics', arguments: {"action": "add_state", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "stateMachineName": "Teststate_machine", "stateName": `MCPPlayerState_${ts}`, "animations": [TEST_ANIM_SEQUENCE_PATH]}, expected: 'success', captureResult: { key: 'sequencePlayerNodeId', fromField: 'result.animationsApplied.0.nodeId' } },
{ scenario: 'CONFIG: set_anim_graph_node_value Sequence by nodeId changes what a Sequence Player plays and reads it back', toolName: 'animation_physics', arguments: {"action": "set_anim_graph_node_value", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "nodeId": '${captured:sequencePlayerNodeId}', "propertyName": "Sequence", "value": `${TEST_FOLDER}/Testanimation_asset`, "save": false}, expected: 'success', assertions: [{ path: 'structuredContent.result.value', includes: 'Testanimation_asset', label: 'the node reads the new animation back' }, { path: 'structuredContent.result.nodeName', includes: 'AnimGraphNode_SequencePlayer', label: 'and answers the object name it found' }], captureResult: { key: 'sequencePlayerNodeName', fromField: 'result.nodeName' } },
{ scenario: 'CONFIG: set_anim_graph_node_value by the object name the last call answered, a setting of the node struct read back', toolName: 'animation_physics', arguments: {"action": "set_anim_graph_node_value", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "nodeName": '${captured:sequencePlayerNodeName}', "propertyName": "PlayRate", "value": 1.5, "save": false}, expected: 'success', assertions: [{ path: 'structuredContent.result.value', includes: '1.5', label: 'the Node struct holds the value the write was aimed at (it was aimed at the graph node object)' }] },
{ scenario: 'INFO: inspect_graph info=node on the Sequence Player shows the animation it plays and its settings', toolName: 'manage_blueprint', arguments: {"action": "inspect_graph", "info": "node", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "graphName": `MCPPlayerState_${ts}`, "nodeId": '${captured:sequencePlayerNodeId}'}, expected: 'success', assertions: [{ path: 'structuredContent.result.animationAsset', includes: 'Testanimation_asset', label: 'the animation the node plays' }, { path: 'structuredContent.result.settings.PlayRate', approximately: 1.5, tolerance: 0.001, label: 'its play rate' }, { path: 'structuredContent.result.settings.bLoopAnimation', equals: true, label: 'and its loop flag, which no pin shows' }] },
{ scenario: 'EDIT: create_node places an animation node by its short class name', toolName: 'manage_blueprint', arguments: { action: 'create_node', blueprintPath: `${TEST_FOLDER}/Testanimation_blueprint`, graphName: 'AnimGraph', nodeType: 'Two Bone IK', posX: -2400, posY: 1600 }, twinArguments: { posY: 1900 }, expected: 'success', assertions: [{ path: 'structuredContent.result.nodeClass', equals: 'AnimGraphNode_TwoBoneIK', label: 'the short name resolved to the animation node class' }] },
{ scenario: 'ERROR: create_node refuses an animation node in the EventGraph', toolName: 'manage_blueprint', arguments: { action: 'create_node', blueprintPath: `${TEST_FOLDER}/Testanimation_blueprint`, graphName: 'EventGraph', nodeType: 'SequencePlayer', posX: 0, posY: 2400 }, expected: 'error|NODE_NOT_ALLOWED_IN_GRAPH' },
{ scenario: 'ERROR: set_anim_graph_node_value of an unknown node lists the graph\'s nodes', toolName: 'animation_physics', arguments: {"action": "set_anim_graph_node_value", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "nodeName": `NoSuchNode_${ts}`, "propertyName": "Sequence", "value": `${TEST_FOLDER}/Testanimation_asset`}, expected: 'error|NODE_NOT_FOUND' },
{ scenario: 'ERROR: set_anim_graph_node_value refuses an asset the node cannot play', toolName: 'animation_physics', arguments: {"action": "set_anim_graph_node_value", "blueprintPath": `${TEST_FOLDER}/Testanimation_blueprint`, "nodeId": '${captured:sequencePlayerNodeId}', "propertyName": "Sequence", "value": TEST_SKELETON_PATH}, expected: 'error|ASSET_NOT_FOUND' },

// === CONFIG (Sequence Length - needs assetPath) ===
{ scenario: 'CONFIG: set_sequence_length', toolName: 'animation_physics', arguments: {"action": "set_sequence_length", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "numFrames": 60}, expected: 'success' },
{ scenario: 'CONFIG: set_sequence_length in seconds', toolName: 'animation_physics', arguments: {"action": "set_sequence_length", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "length": 2, "frameRate": 30, "save": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.numFrames', equals: 60, label: 'length in seconds converts to frames' }] },

// === ADD (Bone Track - needs assetPath and boneName) ===
{ scenario: 'ADD: add_bone_track', toolName: 'animation_physics', arguments: {"action": "add_bone_track", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "boneName": "Root"}, expected: 'success|already exists' },

// === CONFIG (Bone Key - needs assetPath) ===
{ scenario: 'CONFIG: set_bone_key', toolName: 'animation_physics', arguments: {"action": "set_bone_key", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "boneName": "Root", "frame": 0, "location": {"x": 0, "y": 0, "z": 0}, "rotation": [0, 10, 0], "scale": [1, 1, 1], "save": true}, expected: 'success' },

// === CONFIG (Curve Key - needs assetPath) ===
{ scenario: 'CONFIG: set_curve_key', toolName: 'animation_physics', arguments: {"action": "set_curve_key", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "curveName": "TestCurve", "frame": 0, "value": 1.0, "createIfMissing": true, "save": true}, expected: 'success' },
{ scenario: 'CONFIG: set_curve_key reads the key back', toolName: 'animation_physics', arguments: {"action": "set_curve_key", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "curveName": "TestCurve", "frame": 0, "value": 0.5, "save": false}, expected: 'success', assertions: [{ path: 'structuredContent.result.value', equals: 0.5, label: 'curve value read back' }] },
{ scenario: 'ERROR: set_curve_key refuses a missing curve without createIfMissing', toolName: 'animation_physics', arguments: {"action": "set_curve_key", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "curveName": "NoSuchCurve", "frame": 0, "value": 1.0, "createIfMissing": false, "save": false}, expected: 'error|CURVE_NOT_FOUND' },

// === CREATE (Montage - needs skeletonPath) ===
// A pose asset takes one pose per key frame of the keyed sequence above; the first two get names.
{ scenario: 'CREATE: create_pose_library from the keyed sequence', toolName: 'animation_physics', arguments: { action: 'create_pose_library', name: `TestPoseLibrary_${ts}`, path: TEST_FOLDER, sourceAnimationPath: TEST_ANIM_SEQUENCE_PATH, poseNames: ['Neutral', 'Raised'], additive: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.poseCount', gte: 2, label: 'one pose per key frame' }, { path: 'structuredContent.result.poseNames', includes: 'Raised', label: 'pose names applied' }, { path: 'structuredContent.result.saved', equals: true, label: 'pose asset saved' }] },
{ scenario: 'CREATE: create_pose_library from a missing sequence is refused', toolName: 'animation_physics', arguments: { action: 'create_pose_library', name: `TestPoseLibraryBad_${ts}`, path: TEST_FOLDER, sourceAnimationPath: `${TEST_FOLDER}/NoSuchSequence_${ts}` }, expected: 'error|ANIMATION_NOT_FOUND' },
{ scenario: 'CREATE: create_montage', toolName: 'animation_physics', arguments: {"action": "create_montage", "name": "Testmontage", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "animationPath": `${TEST_FOLDER}/Testanimation_sequence`, "slotName": "DefaultSlot", "save": true}, expected: 'success|already exists' },

// === ADD (Montage Section - needs assetPath) ===
{ scenario: 'ADD: add_montage_section', toolName: 'animation_physics', arguments: {"action": "add_montage_section", "assetPath": `${TEST_FOLDER}/Testmontage`, "sectionName": "Testmontage_section", "startTime": 0}, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },

// === ADD (Montage Slot - needs assetPath and animationPath) ===
{ scenario: 'ADD: add_montage_slot', toolName: 'animation_physics', arguments: {"action": "add_montage_slot", "assetPath": `${TEST_FOLDER}/Testmontage`, "animationPath": `${TEST_FOLDER}/Testanimation_sequence`, "slotName": "UpperBody", "startTime": 0}, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
// A segment laid over one already on the slot was accepted and broke the montage.
{ scenario: 'ERROR: add_montage_slot over a segment already on the slot', toolName: 'animation_physics', arguments: {"action": "add_montage_slot", "assetPath": `${TEST_FOLDER}/Testmontage`, "animationPath": `${TEST_FOLDER}/Testanimation_sequence`, "slotName": "DefaultSlot", "startTime": 0, "save": false}, expected: 'error|SEGMENT_OVERLAP' },

// === CONFIG (Section Timing - needs assetPath) ===
// add_montage_section placed the section at 0: moving it there again changes nothing and keeps no undo step.
{ scenario: 'CONFIG: set_section_timing', toolName: 'animation_physics', arguments: {"action": "set_section_timing", "assetPath": `${TEST_FOLDER}/Testmontage`, "sectionName": "Testmontage_section", "startTime": 0.5}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },

// === ADD (Montage Notify - needs assetPath; no notifyClass = simple notify event) ===
{ scenario: 'ADD: add_montage_notify', toolName: 'animation_physics', arguments: {"action": "add_montage_notify", "assetPath": `${TEST_FOLDER}/Testmontage`, "time": 0.5, "notifyName": "Testmontage_notify"}, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
{ scenario: 'ADD: add_montage_notify via notifyClass', toolName: 'animation_physics', arguments: {"action": "add_montage_notify", "assetPath": `${TEST_FOLDER}/Testmontage`, "time": 0.6, "notifyClass": "AnimNotify_PlaySound"}, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
{ scenario: 'ERROR: add_montage_notify refuses a class that is no notify', toolName: 'animation_physics', arguments: {"action": "add_montage_notify", "assetPath": `${TEST_FOLDER}/Testmontage`, "time": 0.6, "notifyClass": "AnimNotifyState_Trail"}, expected: 'error' },
// A notify past the end never fired.
{ scenario: 'ERROR: add_montage_notify past the montage end', toolName: 'animation_physics', arguments: {"action": "add_montage_notify", "assetPath": `${TEST_FOLDER}/Testmontage`, "time": 99, "notifyName": "Late", "save": false}, expected: 'error|INVALID_ARGUMENT' },

// === CONFIG (Blend In - needs assetPath) ===
{ scenario: 'CONFIG: set_blend_in', toolName: 'animation_physics', arguments: {"action": "set_blend_in", "assetPath": `${TEST_FOLDER}/Testmontage`, "blendTime": 0.25, "blendOption": "Cubic", "save": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },

// === CONFIG (Blend Out - needs assetPath) ===
// A new montage already blends out over 0.25 s, so the test asks for another time.
{ scenario: 'CONFIG: set_blend_out', toolName: 'animation_physics', arguments: {"action": "set_blend_out", "assetPath": `${TEST_FOLDER}/Testmontage`, "blendTime": 0.4}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
// A call naming neither saved the montage and answered "updated".
{ scenario: 'ERROR: set_blend_out with nothing to set', toolName: 'animation_physics', arguments: {"action": "set_blend_out", "assetPath": `${TEST_FOLDER}/Testmontage`, "save": false}, expected: 'error|INVALID_ARGUMENT' },

// === CONNECT (Link Sections - needs assetPath) ===
{ scenario: 'CONNECT: link_sections', toolName: 'animation_physics', arguments: {"action": "link_sections", "assetPath": `${TEST_FOLDER}/Testmontage`, "fromSection": "Testmontage_section", "toSection": "Testmontage_section"}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
// A section the montage lacks was skipped behind "Linked".
{ scenario: 'ERROR: link_sections to a section the montage lacks', toolName: 'animation_physics', arguments: {"action": "link_sections", "assetPath": `${TEST_FOLDER}/Testmontage`, "fromSection": "Testmontage_section", "toSection": "NoSuchSection", "save": false}, expected: 'error|SECTION_NOT_FOUND' },

// === ADD (Notify - needs assetPath and notifyName; no notifyClass = simple notify) ===
{ scenario: 'ADD: add_notify', toolName: 'animation_physics', arguments: {"action": "add_notify", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "notifyName": "Testnotify", "frame": 0, "trackIndex": 0, "save": true}, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
{ scenario: 'ADD: add_notify_state', toolName: 'animation_physics', arguments: {"action": "add_notify_state", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "notifyName": "Testnotify_state", "startFrame": 1, "endFrame": 10, "trackIndex": 0, "save": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
{ scenario: 'INFO: analyze_animation reads the sequence motion', toolName: 'animation_physics', arguments: { action: 'analyze_animation', assetPath: TEST_ANIM_SEQUENCE_PATH, feet: ['Root'], contactHeight: 5, maxSamples: 30 }, expected: 'success', assertions: [{ path: 'structuredContent.result.frames', gte: 2, label: 'the frames were read' }] },
{ scenario: 'ERROR: analyze_animation refuses a montage', toolName: 'animation_physics', arguments: { action: 'analyze_animation', assetPath: `${TEST_FOLDER}/Testmontage` }, expected: 'error|NOT_A_SEQUENCE' },
{ scenario: 'ADD: add_sync_marker', toolName: 'animation_physics', arguments: {"action": "add_sync_marker", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "markerName": "Testsync_marker", "frame": 5, "save": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
{ scenario: 'ERROR: add_sync_marker past the last frame', toolName: 'animation_physics', arguments: { action: 'add_sync_marker', assetPath: `${TEST_FOLDER}/Testanimation_sequence`, markerName: 'TooLate', frame: 99999, save: false }, expected: 'error|INVALID_ARGUMENT' },
{ scenario: 'CONFIG: set_root_motion_settings', toolName: 'animation_physics', arguments: {"action": "set_root_motion_settings", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "enableRootMotion": true, "rootMotionRootLock": "RefPose", "forceRootLock": false, "save": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
{ scenario: 'CONFIG: set_additive_settings', toolName: 'animation_physics', arguments: {"action": "set_additive_settings", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`, "additiveAnimType": "NoAdditive", "basePoseType": "RefPose", "basePoseFrame": 0, "basePoseAnimation": `${TEST_FOLDER}/Testprocedural_anim`, "save": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
{ scenario: 'CONFIG: set_play_rate plays the clip half as fast', toolName: 'animation_physics', arguments: { action: 'set_play_rate', assetPath: `${TEST_FOLDER}/Testanimation_sequence`, rateScale: 0.5, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.rateScale', equals: 0.5, label: 'the rate read back' }] },
{ scenario: 'ERROR: set_play_rate refuses 0', toolName: 'animation_physics', arguments: { action: 'set_play_rate', assetPath: `${TEST_FOLDER}/Testanimation_sequence`, rateScale: 0 }, expected: 'error|INVALID_ARGUMENT' },
{ scenario: 'INFO: get_animation_info', toolName: 'animation_physics', arguments: {"action": "get_animation_info", "assetPath": `${TEST_FOLDER}/Testanimation_sequence`}, expected: 'success' },
{ scenario: 'INFO: get_animation_info through params envelope', toolName: 'animation_physics', arguments: {"action": "get_animation_info", "params": {"assetPath": `${TEST_FOLDER}/Testanimation_sequence`}}, expected: 'success', assertions: [{ path: 'structuredContent.result.frameRate', equals: 30, label: 'params envelope merged into the action arguments' }] },

// === SETUP: a placed humanoid for playback/ragdoll tests ===
// The mannequin carries a physics asset, and the montage below uses its skeleton, so the playback and ragdoll cases
// act on a real character instead of a mesh-less actor.
{ scenario: 'Setup: spawn SkeletalMeshActor', toolName: 'control_actor', arguments: {"action": "spawn", "actorName": "SkelTestActor", "actorClass": "SkeletalMeshActor", "meshPath": TEST_HUMANOID_MESH_PATH}, expected: 'success|already exists' },
// A crate handed to setup_physics_simulation was refused for having no skeletal mesh; its mesh simulates now.
{ scenario: 'Setup: spawn a prop', toolName: 'control_actor', arguments: { action: 'spawn', actorName: 'PhysPropTest', classPath: '/Engine/BasicShapes/Cube', location: { x: 0, y: 900, z: 300 } }, expected: 'success|already exists' },
{ scenario: 'ACTION: setup_physics_simulation makes a placed prop simulate', toolName: 'animation_physics', arguments: { action: 'setup_physics_simulation', actorName: 'PhysPropTest' }, expected: 'success', assertions: [{ path: 'structuredContent.result.componentName', equals: 'StaticMeshComponent0', label: 'its mesh simulates' }, { path: 'structuredContent.result.massKg', gte: 1, label: 'and the reply weighs it' }] },
{ scenario: 'ACTION: setup_physics_simulation weighs a placed prop', toolName: 'animation_physics', arguments: { action: 'setup_physics_simulation', actorName: 'PhysPropTest', massKg: 50 }, expected: 'success', assertions: [{ path: 'structuredContent.result.massKg', equals: 50, label: 'it weighs the 50 kg asked' }] },
{ scenario: 'ERROR: massKg is refused for a skeletal mesh actor', toolName: 'animation_physics', arguments: { action: 'setup_physics_simulation', actorName: 'SkelTestActor', massKg: 50 }, expected: 'error|INVALID_ARGUMENT' },
{ scenario: 'ERROR: massKg is refused with a skeleton', toolName: 'animation_physics', arguments: { action: 'setup_physics_simulation', skeletonPath: TEST_SKELETON_PATH, massKg: 5 }, expected: 'error|INVALID_ARGUMENT' },

// === PLAYBACK and RAGDOLL: these act on the running game, so Play In Editor runs around them ===
{ scenario: 'Setup: a clip on the humanoid skeleton', toolName: 'animation_physics', arguments: { action: 'create_procedural_anim', name: 'Testhumanoid_anim', path: TEST_FOLDER, skeletonPath: TEST_HUMANOID_SKELETON_PATH, boneTracks: [{ boneName: 'pelvis', frames: [{ frame: 0 }] }], numFrames: 30, frameRate: 30, save: true }, expected: 'success' },
{ scenario: 'Setup: a montage of that clip', toolName: 'animation_physics', arguments: { action: 'create_montage', name: 'Testhumanoid_montage', path: TEST_FOLDER, skeletonPath: TEST_HUMANOID_SKELETON_PATH, animationPath: `${TEST_FOLDER}/Testhumanoid_anim`, slotName: 'DefaultSlot', save: true }, expected: 'success' },
{ scenario: 'Setup: start Play In Editor', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
{ scenario: 'PLAYBACK: play_montage', toolName: 'animation_physics', arguments: {"action": "play_montage", "actorName": "SkelTestActor", "montagePath": `${TEST_FOLDER}/Testhumanoid_montage`, "playRate": 1.25}, expected: 'success', assertions: [{ path: 'structuredContent.result.playing', equals: true, label: 'plays on the running actor' }] },
{ scenario: 'PLAYBACK: play_anim_montage', toolName: 'animation_physics', arguments: {"action": "play_anim_montage", "actorName": "SkelTestActor", "montagePath": `${TEST_FOLDER}/Testhumanoid_montage`}, expected: 'success' },
{ scenario: 'ACTION: setup_ragdoll', toolName: 'animation_physics', arguments: {"action": "setup_ragdoll", "actorName": "SkelTestActor"}, expected: 'success', assertions: [{ path: 'structuredContent.result.ragdollActive', equals: true, label: 'the body goes limp' }] },
{ scenario: 'ACTION: setup_ragdoll with explicit physics asset', toolName: 'animation_physics', arguments: {"action": "setup_ragdoll", "actorName": "SkelTestActor", "physicsAssetPath": TEST_HUMANOID_PHYSICS_ASSET_PATH}, expected: 'success', assertions: [{ path: 'structuredContent.result.hasPhysicsAsset', equals: true, label: 'the named physics asset is used' }] },
{ scenario: 'ERROR: setup_ragdoll with a physics asset that does not exist', toolName: 'animation_physics', arguments: {"action": "setup_ragdoll", "actorName": "SkelTestActor", "physicsAssetPath": `${TEST_FOLDER}/NoSuchPhysicsAsset`}, expected: 'error|ASSET_NOT_FOUND' },
{ scenario: 'ACTION: activate_ragdoll toggles simulation on', toolName: 'animation_physics', arguments: {"action": "activate_ragdoll", "actorName": "SkelTestActor", "activate": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.ragdollActive', equals: true, label: 'simulating' }] },
{ scenario: 'ACTION: activate_ragdoll toggles simulation off', toolName: 'animation_physics', arguments: {"action": "activate_ragdoll", "actorName": "SkelTestActor", "activate": false}, expected: 'success', assertions: [{ path: 'structuredContent.result.ragdollActive', equals: false, label: 'no longer simulating' }] },
{ scenario: 'Cleanup: stop Play In Editor', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success', timeoutMs: 30000 },

// === CONFIG (Vehicle - needs actorName) ===
{ scenario: 'ERROR: configure_vehicle puts no wheel on a bone the mesh has not (the humanoid has a root bone; vehicle.test.mjs builds one that drives)', toolName: 'animation_physics', arguments: {"action": "configure_vehicle", "actorName": "SkelTestActor", "vehicleType": "WheeledVehicle4W", "dragCoefficient": 0.32, "wheels": [{"boneName": "NoSuchWheelBone", "offset": {"x": 0, "y": 0, "z": 0}, "radius": 35, "width": 20, "friction": 1}], "engine": {"maxRPM": 6000, "maxTorque": 500, "gears": 5}, "transmission": {"finalDrive": 3.5, "gearRatios": [3.1, 2.0, 1.4, 1.0, 0.8]}}, expected: 'error|INVALID_ARGUMENT' },

  // === ACTION (Physics Simulation - needs skeletonPath; may fail if no preview mesh) ===
  { scenario: 'ACTION: setup_physics_simulation', toolName: 'animation_physics', arguments: {"action": "setup_physics_simulation", "skeletonPath": TEST_SKELETON_PATH}, expected: 'error|ASSET_NOT_FOUND|SKELETON_MISSING_PREVIEW' },

// === CREATE (Anim Blueprint repeat - needs skeletonPath) ===
{ scenario: 'CREATE: create_anim_blueprint', toolName: 'animation_physics', arguments: {"action": "create_anim_blueprint", "name": "Testanim_blueprint", "path": TEST_FOLDER, "skeletonPath": TEST_SKELETON_PATH, "parentClass": "AnimInstance"}, expected: 'success|already exists' },

// === CREATE (Anim Blueprint from meshPath - skeleton inferred from the mesh, no skeletonPath) ===
{ scenario: 'CREATE: create_anim_blueprint infers skeleton from skeletalMeshPath', toolName: 'animation_physics', arguments: {"action": "create_anim_blueprint", "name": "Testanim_blueprint_from_mesh", "path": TEST_FOLDER, "skeletalMeshPath": "/Engine/EngineMeshes/SkeletalCube", "save": true}, expected: 'success|already exists' },

// === ADD (Blend Sample - needs assetPath and animationPath) ===
{ scenario: 'ADD: add_blend_sample', toolName: 'animation_physics', arguments: {"action": "add_blend_sample", "assetPath": `${TEST_FOLDER}/Testblend_space_1d`, "animationPath": `${TEST_FOLDER}/Testanimation_sequence`, "sampleValue": 100, "save": true}, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },

// === CONFIG (Axis Settings - needs assetPath) ===
{ scenario: 'CONFIG: set_axis_settings', toolName: 'animation_physics', arguments: {"action": "set_axis_settings", "assetPath": `${TEST_FOLDER}/Testblend_space_1d`, "axis": "X", "axisName": "Speed", "minValue": 0, "maxValue": 600, "gridDivisions": 4, "save": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },

{ scenario: 'ACTION: force_rebuild_blend_space', toolName: 'animation_physics', arguments: {"action": "force_rebuild_blend_space", "assetPath": `${TEST_FOLDER}/Testblend_space_1d`, "rebuildBlendParameters": true, "compileReferencers": false, "save": false}, expected: 'success' },

// === CONFIG (Interpolation Settings - needs assetPath) ===
{ scenario: 'CONFIG: set_interpolation_settings', toolName: 'animation_physics', arguments: {"action": "set_interpolation_settings", "assetPath": `${TEST_FOLDER}/Testblend_space_1d`, "interpolationType": "SpringDamper", "interpolationTime": 0.2, "targetWeightInterpolationSpeed": 5, "save": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
{ scenario: 'ACTION: force_rebuild_blend_space', toolName: 'animation_physics', arguments: {"action": "force_rebuild_blend_space", "assetPath": `${TEST_FOLDER}/Testblend_space_1d`, "rebuildBlendParameters": true, "compileReferencers": false, "save": true}, expected: 'success|ASSET_NOT_FOUND|not found' },

// === ACTION (Retargeting - needs sourceSkeleton and targetSkeleton) ===
{ scenario: 'ERROR: setup_retargeting refuses a one-bone target', toolName: 'animation_physics', arguments: {"action": "setup_retargeting", "sourceSkeleton": TEST_SKELETON_PATH, "targetSkeleton": TEST_SKELETON_PATH, "assets": [`${TEST_FOLDER}/Testanimation_sequence`], "savePath": TEST_FOLDER, "suffix": "_Retargeted", "overwrite": true}, expected: 'error|TARGET_MESH_TOO_SIMPLE|NOT_SUPPORTED' },

// === ACTION (Cleanup - needs artifacts array) ===
{ scenario: 'ACTION: cleanup', toolName: 'animation_physics', arguments: {"action": "cleanup", "artifacts": [
  `${TEST_FOLDER}/Testanimation_blueprint`,
  `${TEST_FOLDER}/Testanimation_bp`,
  `${TEST_FOLDER}/Testanim_blueprint`,
  `${TEST_FOLDER}/Testanim_blueprint_from_mesh`,
  `${TEST_FOLDER}/Testblend_space`,
  `${TEST_FOLDER}/Testblend_space_1d`,
  `${TEST_FOLDER}/Testblend_space_2d`,
  `${TEST_FOLDER}/Testprocedural_anim`,
  `${TEST_FOLDER}/Testaim_offset`,
  `${TEST_FOLDER}/Testcontrol_rig`,
  TEST_IK_RIG_PATH,
  TEST_IK_RETARGETER_PATH,
  `${TEST_FOLDER}/Testpose_library`,
  `${TEST_FOLDER}/Testanimation_asset`,
  `${TEST_FOLDER}/Testanimation_asset_montage`,
  `${TEST_FOLDER}/Testanimation_sequence`,
  `${TEST_FOLDER}/Testmontage`,
  TEST_SKELETON_PATH,
  '/Game/MCPTest/AuthoringAssets_CtrlRig',
  '/Game/Animations/TestIK',
  '/Game/Animations/PoseLibraries/Testpose_library'
]}, expected: 'success|not found' },

// === CLEANUP ===
{ scenario: 'Cleanup: delete SkelTestActor', toolName: 'control_actor', arguments: { action: 'delete', actorName: 'SkelTestActor' }, expected: 'success|not found' },
{ scenario: 'Cleanup: delete PhysPropTest', toolName: 'control_actor', arguments: { action: 'delete', actorName: 'PhysPropTest' }, expected: 'success|not found' },
{ scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
];

// === SKELETON ACTIONS ===
{
  /**
   * animation_physics skeleton action integration tests
   * Exercises real skeleton, socket, skin-weight, physics-asset, cloth, morph, and info actions.
   */

  const TEST_FOLDER = '/Game/MCPTest/AuthoringAssets';
  const SKELETAL_MESH_PATH = '/Engine/EngineMeshes/SkeletalCube';
  const ts = Date.now();

  const SKELETON_PATH = `${TEST_FOLDER}/SK_Test_${ts}`;
  const PHYSICS_ASSET_PATH = `${TEST_FOLDER}/PHYS_Test_${ts}`;
  const PHYSICS_SIM_NAME = `PHYS_Sim_${ts}`;
  const ROOT_BONE = 'Root';
  const MESH_BONE_A = 'Bone01';
  const MESH_BONE_B = 'Bone02';
  const CHILD_BONE = `McpChild_${ts}`;
  const TEMP_BONE = `McpTemp_${ts}`;
  // The engine names virtual bones "VB <name>"; a name without that prefix gets it.
  const VIRTUAL_BONE = `VB Mcp_${ts}`;
  const RENAMED_VIRTUAL_BONE = `VB McpRenamed_${ts}`;
  const SOCKET_NAME = `McpSocket_${ts}`;
  const MORPH_TARGET_NAME = `McpMorph_${ts}`;
  const HUMANOID_MESH_PATH = '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP';
  const MIRROR_MESH_PATH = `${TEST_FOLDER}/SK_MirrorEdit_${ts}`;
  const PROFILE_NAME = `McpWeights_${ts}`;
  const WEIGHT_MESH_PATH = `${TEST_FOLDER}/SK_WeightEdit_${ts}`;
  const MORPH_MESH_PATH = `${TEST_FOLDER}/SK_MorphEdit_${ts}`;

  testCases.push(
    // === SETUP ===
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'Setup: create test skeleton', toolName: 'animation_physics', arguments: { action: 'create_skeleton', path: SKELETON_PATH, rootBoneName: ROOT_BONE, save: true }, expected: 'success|already exists' },
    // Copies of the engine cube: the cases below edit them, never the engine mesh's own source data.
    { scenario: 'Setup: copy the skeletal cube to edit its weights', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: SKELETAL_MESH_PATH, destinationPath: WEIGHT_MESH_PATH }, expected: 'success|already exists' },
    { scenario: 'Setup: copy the skeletal cube to give it morph targets', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: SKELETAL_MESH_PATH, destinationPath: MORPH_MESH_PATH }, expected: 'success|already exists' },

    // === SKELETON STRUCTURE ===
    { scenario: 'ADD: add child bone', toolName: 'animation_physics', arguments: { action: 'add_bone', skeletonPath: SKELETON_PATH, boneName: CHILD_BONE, parentBoneName: ROOT_BONE, location: [10, 0, 0], rotation: [0, 0, 0], scale: 1, save: true }, expected: 'success|already exists' },
    { scenario: 'CREATE: create virtual bone', toolName: 'animation_physics', arguments: { action: 'create_virtual_bone', skeletonPath: SKELETON_PATH, sourceBoneName: ROOT_BONE, targetBoneName: CHILD_BONE, boneName: VIRTUAL_BONE, save: true }, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    { scenario: 'ACTION: rename virtual bone', toolName: 'animation_physics', arguments: { action: 'rename_bone', skeletonPath: SKELETON_PATH, boneName: VIRTUAL_BONE, newBoneName: RENAMED_VIRTUAL_BONE, save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    { scenario: 'ERROR: add_bone refuses a virtual bone as its parent', toolName: 'animation_physics', arguments: { action: 'add_bone', skeletonPath: SKELETON_PATH, boneName: `${TEMP_BONE}_UnderVirtual`, parentBoneName: RENAMED_VIRTUAL_BONE, save: false }, expected: 'error' },
    { scenario: 'ERROR: set_bone_transform refuses a virtual bone', toolName: 'animation_physics', arguments: { action: 'set_bone_transform', skeletonPath: SKELETON_PATH, boneName: RENAMED_VIRTUAL_BONE, location: [0, 0, 1], save: false }, expected: 'error' },
    { scenario: 'DELETE: delete virtual bone', toolName: 'animation_physics', arguments: { action: 'delete_virtual_bone', skeletonPath: SKELETON_PATH, virtualBoneName: RENAMED_VIRTUAL_BONE, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    { scenario: 'ERROR: delete_virtual_bone refuses a name with no virtual bone', toolName: 'animation_physics', arguments: { action: 'delete_virtual_bone', skeletonPath: SKELETON_PATH, virtualBoneName: RENAMED_VIRTUAL_BONE }, expected: 'error|VIRTUAL_BONE_NOT_FOUND' },
    { scenario: 'CONFIG: set mesh bone transform', toolName: 'animation_physics', arguments: { action: 'set_bone_transform', skeletalMeshPath: MORPH_MESH_PATH, boneName: MESH_BONE_A, location: [0, 0, 5], rotation: [0, 0, 0], scale: [1, 1, 1], save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    // scale is a number or exactly three numbers: [2, 2] gave the bone scale 1 and "a" read as 0, answered as set.
    { scenario: 'ERROR: add_bone refuses a scale of two numbers', toolName: 'animation_physics', arguments: { action: 'add_bone', skeletonPath: SKELETON_PATH, boneName: `${TEMP_BONE}_BadScale`, parentBoneName: ROOT_BONE, scale: [2, 2], save: false }, expected: 'error|OUT_OF_RANGE' },
    { scenario: 'ERROR: set_bone_transform refuses a scale that is not numbers', toolName: 'animation_physics', arguments: { action: 'set_bone_transform', skeletalMeshPath: MORPH_MESH_PATH, boneName: MESH_BONE_A, scale: ['a', 'b', 'c'], save: false }, expected: 'error|INVALID_PARAMETER_TYPE' },
    { scenario: 'ADD: add temp bone', toolName: 'animation_physics', arguments: { action: 'add_bone', skeletonPath: SKELETON_PATH, boneName: TEMP_BONE, parentBoneName: ROOT_BONE, location: [0, 10, 0], save: true }, expected: 'success|already exists' },
    { scenario: 'CONFIG: set temp bone parent', toolName: 'animation_physics', arguments: { action: 'set_bone_parent', skeletonPath: SKELETON_PATH, boneName: TEMP_BONE, parentBoneName: CHILD_BONE, save: true }, expected: 'success' },
    { scenario: 'CONFIG: set_bone_parent to the parent it has changes nothing', toolName: 'animation_physics', arguments: { action: 'set_bone_parent', skeletonPath: SKELETON_PATH, boneName: TEMP_BONE, parentBoneName: CHILD_BONE, save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.changed', equals: false, label: 'same parent leaves the skeleton alone' }] },
    { scenario: 'CONFIG: set_bone_parent refuses a descendant as parent', toolName: 'animation_physics', arguments: { action: 'set_bone_parent', skeletonPath: SKELETON_PATH, boneName: CHILD_BONE, parentBoneName: TEMP_BONE, save: true }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'DELETE: remove temp bone', toolName: 'animation_physics', arguments: { action: 'remove_bone', skeletonPath: SKELETON_PATH, boneName: TEMP_BONE, removeChildren: true, save: true }, expected: 'success|not found' },

    // === SOCKETS ===
    { scenario: 'CREATE: create socket', toolName: 'animation_physics', arguments: { action: 'create_socket', skeletonPath: SKELETON_PATH, socketName: SOCKET_NAME, attachBoneName: CHILD_BONE, relativeLocation: [1, 2, 3], relativeRotation: [0, 45, 0], relativeScale: [1, 1, 1], save: true }, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    { scenario: 'CONFIG: configure socket', toolName: 'animation_physics', arguments: { action: 'configure_socket', skeletonPath: SKELETON_PATH, socketName: SOCKET_NAME, attachBoneName: CHILD_BONE, relativeLocation: [4, 5, 6], relativeRotation: [0, 90, 0], relativeScale: [1.25, 1.25, 1.25], save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    { scenario: 'INFO: list sockets', toolName: 'animation_physics', arguments: { action: 'list_sockets', skeletonPath: SKELETON_PATH }, expected: 'success' },

    // === SKELETON INFO ===
    { scenario: 'INFO: get skeleton info', toolName: 'animation_physics', arguments: { action: 'get_skeleton_info', skeletonPath: SKELETON_PATH }, expected: 'success' },
    { scenario: 'INFO: list bones', toolName: 'animation_physics', arguments: { action: 'list_bones', skeletonPath: SKELETON_PATH }, expected: 'success' },

    // === PHYSICS ASSET ===
    { scenario: 'CREATE: create physics asset', toolName: 'animation_physics', arguments: { action: 'create_physics_asset', skeletalMeshPath: SKELETAL_MESH_PATH, outputPath: PHYSICS_ASSET_PATH, save: true }, expected: 'success|already exists' },
    { scenario: 'CREATE: create physics asset with generation options', toolName: 'animation_physics', arguments: { action: 'create_physics_asset', skeletalMeshPath: SKELETAL_MESH_PATH, name: 'PA_McpGenerated', path: '/Game/MCPTest/Physics', geomType: 'Sphyl', minBoneSize: 5, createConstraints: true, bodyForAll: false, assignToMesh: false }, expected: 'success|already exists' },
    { scenario: 'ERROR: create physics asset refuses an unknown geomType', toolName: 'animation_physics', arguments: { action: 'create_physics_asset', skeletalMeshPath: SKELETAL_MESH_PATH, name: 'PA_McpBadShape', path: '/Game/MCPTest/Physics', geomType: 'Cylinder' }, expected: 'error|not a body shape' },
    { scenario: 'ACTION: setup physics simulation from skeletal mesh', toolName: 'animation_physics', arguments: { action: 'setup_physics_simulation', skeletalMeshPath: SKELETAL_MESH_PATH, savePath: TEST_FOLDER, physicsAssetName: PHYSICS_SIM_NAME, assignToMesh: false }, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.existingAsset', equals: false, label: 'new physics simulation asset created from skeletalMeshPath' }, { path: 'structuredContent.result.bodyCount', gte: 1, label: 'with bodies made for its bones' }] },
    { scenario: 'INFO: list physics bodies', toolName: 'animation_physics', arguments: { action: 'list_physics_bodies', physicsAssetPath: PHYSICS_ASSET_PATH }, expected: 'success' },
    { scenario: 'ADD: add physics body A', toolName: 'animation_physics', arguments: { action: 'add_physics_body', physicsAssetPath: PHYSICS_ASSET_PATH, boneName: MESH_BONE_A, bodyType: 'Sphere', radius: 12, center: [0, 0, 0], save: true }, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    { scenario: 'ADD: add physics body B', toolName: 'animation_physics', arguments: { action: 'add_physics_body', physicsAssetPath: PHYSICS_ASSET_PATH, boneName: MESH_BONE_B, bodyType: 'Sphere', radius: 10, center: [0, 0, 0], save: true }, expected: 'success|already exists' },
    { scenario: 'ADD: add box physics body', toolName: 'animation_physics', arguments: { action: 'add_physics_body', physicsAssetPath: PHYSICS_ASSET_PATH, boneName: MESH_BONE_A, bodyType: 'Box', width: 8, depth: 6, height: 4, rotation: [0, 45, 0], save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    { scenario: 'ADD: add capsule physics body', toolName: 'animation_physics', arguments: { action: 'add_physics_body', physicsAssetPath: PHYSICS_ASSET_PATH, boneName: MESH_BONE_B, bodyType: 'Capsule', radius: 5, length: 12, save: false }, expected: 'success' },
    { scenario: 'ERROR: add physics body refuses an unknown bodyType', toolName: 'animation_physics', arguments: { action: 'add_physics_body', physicsAssetPath: PHYSICS_ASSET_PATH, boneName: MESH_BONE_B, bodyType: 'Cylinder', save: false }, expected: 'error|not a body shape' },
    { scenario: 'CONFIG: configure physics body', toolName: 'animation_physics', arguments: { action: 'configure_physics_body', physicsAssetPath: PHYSICS_ASSET_PATH, boneName: MESH_BONE_A, mass: 5, linearDamping: 0.25, angularDamping: 0.5, collisionEnabled: true, simulatePhysics: false, save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.mass', equals: 5, label: 'the mass override holds the mass sent' }, { path: 'structuredContent.result.physicsType', equals: 'Kinematic', label: 'simulatePhysics false makes the body kinematic' }, { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    { scenario: 'ERROR: configure physics body refuses a call that sets nothing', toolName: 'animation_physics', arguments: { action: 'configure_physics_body', physicsAssetPath: PHYSICS_ASSET_PATH, boneName: MESH_BONE_A }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: configure physics body refuses a mass of 0', toolName: 'animation_physics', arguments: { action: 'configure_physics_body', physicsAssetPath: PHYSICS_ASSET_PATH, boneName: MESH_BONE_A, mass: 0 }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ADD: add physics constraint', toolName: 'animation_physics', arguments: { action: 'add_physics_constraint', physicsAssetPath: PHYSICS_ASSET_PATH, bodyA: MESH_BONE_A, bodyB: MESH_BONE_B, constraintName: `McpConstraint_${ts}`, limits: { swing1LimitAngle: 40 }, save: true }, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
    { scenario: 'CONFIG: configure constraint limits', toolName: 'animation_physics', arguments: { action: 'configure_constraint_limits', physicsAssetPath: PHYSICS_ASSET_PATH, bodyA: MESH_BONE_A, bodyB: MESH_BONE_B, limits: { swing1LimitAngle: 30, swing2LimitAngle: 35, twistLimitAngle: 20, swing1Motion: 'Limited', swing2Motion: 'Limited', twistMotion: 'Limited' }, save: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },

    // === SKIN WEIGHTS ===
    // The engine refuses to rewrite its own meshes, so the smooth binding is run on the project copy.
    { scenario: 'ACTION: auto skin weights', toolName: 'animation_physics', arguments: { action: 'auto_skin_weights', skeletalMeshPath: WEIGHT_MESH_PATH, dropRenderOnlyMorphs: false, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.weights', equals: 'smooth', label: 'recomputed by smooth binding' }] },
    { scenario: 'ACTION: auto skin weights by straight-line distance, stiffer, four bones a vertex', toolName: 'animation_physics', arguments: { action: 'auto_skin_weights', skeletalMeshPath: WEIGHT_MESH_PATH, binding: { method: 'direct', stiffness: 0.5, maxInfluences: 4 }, dropRenderOnlyMorphs: false, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.binding', equals: 'smooth_direct', label: 'the direct binding ran, not the geodesic default' }] },
    { scenario: 'ERROR: auto skin weights refuses a stiffness past 1', toolName: 'animation_physics', arguments: { action: 'auto_skin_weights', skeletalMeshPath: WEIGHT_MESH_PATH, binding: { stiffness: 2 }, save: false }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: auto skin weights refuses engine content', toolName: 'animation_physics', arguments: { action: 'auto_skin_weights', skeletalMeshPath: SKELETAL_MESH_PATH, save: false }, expected: 'error|ENGINE_CONTENT' },
    // The profile is written into the source data of a copy (the rebuild made it from there), and read back.
    { scenario: 'CONFIG: set vertex weights', toolName: 'animation_physics', arguments: { action: 'set_vertex_weights', skeletalMeshPath: WEIGHT_MESH_PATH, profileName: PROFILE_NAME, lodIndex: 0, weights: [{ vertexIndex: 0, influences: [{ boneIndex: 0, weight: 1 }] }], dropRenderOnlyMorphs: false, save: false }, expected: 'success', timeoutMs: 60000, assertions: [{ path: 'structuredContent.result.verticesModified', equals: 1, label: 'one vertex given' }, { path: 'structuredContent.result.sourceVerticesSet', gte: 1, label: 'written into the source data' }] },
    { scenario: 'CONFIG: set vertex weights again keeps the profile', toolName: 'animation_physics', arguments: { action: 'set_vertex_weights', skeletalMeshPath: WEIGHT_MESH_PATH, profileName: PROFILE_NAME, weights: [{ vertexIndex: 1, influences: [{ boneIndex: 0, weight: 0.5 }, { boneIndex: 1, weight: 0.5 }] }], save: false }, expected: 'success', timeoutMs: 60000, assertions: [{ path: 'structuredContent.result.profileName', equals: PROFILE_NAME, label: 'same profile' }] },
    { scenario: 'ERROR: set vertex weights refuses a bone the mesh lacks', toolName: 'animation_physics', arguments: { action: 'set_vertex_weights', skeletalMeshPath: WEIGHT_MESH_PATH, profileName: PROFILE_NAME, weights: [{ vertexIndex: 0, influences: [{ boneIndex: 999, weight: 1 }] }], save: false }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: set vertex weights refuses the name of the mesh\'s own weights', toolName: 'animation_physics', arguments: { action: 'set_vertex_weights', skeletalMeshPath: WEIGHT_MESH_PATH, profileName: 'Default', weights: [{ vertexIndex: 0, influences: [{ boneIndex: 0, weight: 1 }] }], save: false }, expected: 'error|INVALID_ARGUMENT' },

    // === CLOTH AND MORPHS ===
    // The skeletal cube carries no clothing data, so with no clothing asset named there is nothing to bind.
    { scenario: 'ERROR: bind cloth to a skeletal mesh with no clothing asset', toolName: 'animation_physics', arguments: { action: 'bind_cloth_to_skeletal_mesh', skeletalMeshPath: SKELETAL_MESH_PATH, save: false }, expected: 'error|CLOTH_ASSET_REQUIRED' },
    { scenario: 'CONNECT: bind cloth with an explicit clothing asset', toolName: 'animation_physics', arguments: { action: 'bind_cloth_to_skeletal_mesh', skeletalMeshPath: SKELETAL_MESH_PATH, clothAssetName: 'ClothAsset', clothAssetPath: '/Game/MCPTest/Cloth/CA_Test', meshLodIndex: 0, sectionIndex: 0, assetLodIndex: 0 }, expected: 'success|not found' },
    { scenario: 'CONNECT: assign cloth asset to mesh', toolName: 'animation_physics', arguments: { action: 'assign_cloth_asset_to_mesh', skeletalMeshPath: SKELETAL_MESH_PATH, save: false }, expected: 'error|manual intervention|required' },
    // A morph made from deltas is written into the source data, so it exists after the rebuild that follows.
    { scenario: 'CREATE: create morph target', toolName: 'animation_physics', arguments: { action: 'create_morph_target', skeletalMeshPath: MORPH_MESH_PATH, morphTargetName: MORPH_TARGET_NAME, deltas: [{ vertexIndex: 0, positionDelta: { x: 0, y: 0, z: 1 } }], lodIndex: 0, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.created', equals: true, label: 'made' }, { path: 'structuredContent.result.morphTargetCount', gte: 1, label: 'the mesh keeps it after its rebuild' }] },
    { scenario: 'INFO: the created morph target is on the mesh', toolName: 'animation_physics', arguments: { action: 'list_morph_targets', skeletalMeshPath: MORPH_MESH_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.morphTargets', includesObject: { name: MORPH_TARGET_NAME }, label: 'listed' }] },
    { scenario: 'CREATE: create morph target answers a name the mesh has', toolName: 'animation_physics', arguments: { action: 'create_morph_target', skeletalMeshPath: MORPH_MESH_PATH, morphTargetName: MORPH_TARGET_NAME, deltas: [{ vertexIndex: 0, positionDelta: { x: 0, y: 0, z: 5 } }], save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.alreadyExists', equals: true, label: 'left alone' }] },
    { scenario: 'ERROR: create morph target refuses a vertex the LOD lacks', toolName: 'animation_physics', arguments: { action: 'create_morph_target', skeletalMeshPath: MORPH_MESH_PATH, morphTargetName: `${MORPH_TARGET_NAME}_Far`, deltas: [{ vertexIndex: 999999, positionDelta: { x: 0, y: 0, z: 1 } }], save: false }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ERROR: create morph target refuses deltas that move nothing', toolName: 'animation_physics', arguments: { action: 'create_morph_target', skeletalMeshPath: MORPH_MESH_PATH, morphTargetName: `${MORPH_TARGET_NAME}_Flat`, deltas: [{ vertexIndex: 0, positionDelta: { x: 0, y: 0, z: 0 } }], save: false }, expected: 'error|INVALID_MORPH_DATA' },
    { scenario: 'CONFIG: set morph target deltas', toolName: 'animation_physics', arguments: { action: 'set_morph_target_deltas', skeletalMeshPath: MORPH_MESH_PATH, morphTargetName: MORPH_TARGET_NAME, deltas: [{ vertexIndex: 0, positionDelta: { x: 0, y: 0, z: 2 } }], lodIndex: 0, dropRenderOnlyMorphs: false, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.created', equals: false, label: 'replaced, not made' }] },

    // === SOURCE-DATA SKIN WEIGHTS AND MORPHS (edited on a copy, never on the engine mesh) ===
    { scenario: 'ACTION: copy_weights from the cube onto its copy', toolName: 'animation_physics', arguments: { action: 'copy_weights', sourceMeshPath: SKELETAL_MESH_PATH, targetMeshPath: WEIGHT_MESH_PATH, lodIndex: 0, save: false }, expected: 'success', timeoutMs: 60000, assertions: [{ path: 'structuredContent.result.verticesWritten', gte: 1, label: 'every vertex took weights' }, { path: 'structuredContent.result.verticesFarFromSource', equals: 0, label: 'same shape: every vertex had a partner' }, { path: 'structuredContent.result.morphTargetsDropped', length: 0, label: 'nothing to drop' }] },
    { scenario: 'ACTION: copy_weights onto the same mesh is refused', toolName: 'animation_physics', arguments: { action: 'copy_weights', sourceMeshPath: WEIGHT_MESH_PATH, targetMeshPath: WEIGHT_MESH_PATH }, expected: 'error|SAME_MESH' },
    { scenario: 'ACTION: copy_weights from a humanoid maps its bones onto the cube bones', toolName: 'animation_physics', arguments: { action: 'copy_weights', sourceMeshPath: HUMANOID_MESH_PATH, targetMeshPath: WEIGHT_MESH_PATH, dropRenderOnlyMorphs: true, save: false }, expected: 'success', timeoutMs: 120000, assertions: [{ path: 'structuredContent.result.unmappedBones', minLength: 1, label: 'humanoid bones the cube lacks were remapped' }, { path: 'structuredContent.result.morphTargetsDropped', length: 0, label: 'no morph lived in render data alone' }] },
    { scenario: 'ACTION: mirror_weights on a mesh with no left and right bones is refused', toolName: 'animation_physics', arguments: { action: 'mirror_weights', skeletalMeshPath: WEIGHT_MESH_PATH, axis: 'X', direction: 'positive_to_negative', lodIndex: 0, dropRenderOnlyMorphs: false, save: false }, expected: 'error|NO_SIDE_BONES' },
    { scenario: 'ACTION: mirror_weights with an unknown axis is refused', toolName: 'animation_physics', arguments: { action: 'mirror_weights', skeletalMeshPath: WEIGHT_MESH_PATH, axis: 'W' }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'Setup: copy the humanoid to mirror its weights', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: HUMANOID_MESH_PATH, destinationPath: MIRROR_MESH_PATH }, expected: 'success|already exists' },
    { scenario: 'ACTION: mirror_weights mirrors a humanoid across X', toolName: 'animation_physics', arguments: { action: 'mirror_weights', skeletalMeshPath: MIRROR_MESH_PATH, axis: 'X', direction: 'positive_to_negative', save: false }, expected: 'success', timeoutMs: 120000, assertions: [{ path: 'structuredContent.result.verticesMirrored', gte: 1, label: 'vertices took mirrored weights' }, { path: 'structuredContent.result.bonePairs', includesObject: { from: 'thigh_l', to: 'thigh_r' }, label: 'left and right bones paired' }] },
    { scenario: 'ACTION: prune_weights removes small influences', toolName: 'animation_physics', arguments: { action: 'prune_weights', skeletalMeshPath: WEIGHT_MESH_PATH, threshold: 0.2, lodIndex: 0, dropRenderOnlyMorphs: true, save: false }, expected: 'success', timeoutMs: 60000 },
    { scenario: 'ACTION: prune_weights again finds nothing left to remove', toolName: 'animation_physics', arguments: { action: 'prune_weights', skeletalMeshPath: WEIGHT_MESH_PATH, threshold: 0.2, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.influencesRemoved', equals: 0, label: 'idempotent' }] },
    { scenario: 'ACTION: prune_weights with a threshold of 0.5 or more is refused', toolName: 'animation_physics', arguments: { action: 'prune_weights', skeletalMeshPath: WEIGHT_MESH_PATH, threshold: 0.7 }, expected: 'error|INVALID_ARGUMENT' },
    // The morph made from deltas lives in the source data, so another copy of the cube can take it.
    { scenario: 'ACTION: import_morph_targets takes a morph made from deltas', toolName: 'animation_physics', arguments: { action: 'import_morph_targets', skeletalMeshPath: WEIGHT_MESH_PATH, sourceMeshPath: MORPH_MESH_PATH, morphTargets: [MORPH_TARGET_NAME], lodIndex: 0, dropRenderOnlyMorphs: false, save: false }, expected: 'success', timeoutMs: 60000, assertions: [{ path: 'structuredContent.result.builtMorphTargets', includes: MORPH_TARGET_NAME, label: 'built on the target' }] },
    // delete_morph_target takes the morph out of the source data, so the rebuild after it does not make it again.
    { scenario: 'DELETE: delete morph target', toolName: 'animation_physics', arguments: { action: 'delete_morph_target', skeletalMeshPath: MORPH_MESH_PATH, morphTargetName: MORPH_TARGET_NAME, dropRenderOnlyMorphs: false, save: false }, expected: 'success', timeoutMs: 60000 },
    { scenario: 'INFO: the deleted morph target is gone after the rebuild', toolName: 'animation_physics', arguments: { action: 'list_morph_targets', skeletalMeshPath: MORPH_MESH_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.count', equals: 0, label: 'no morph left' }] },
    { scenario: 'ERROR: delete_morph_target refuses a name the mesh lacks', toolName: 'animation_physics', arguments: { action: 'delete_morph_target', skeletalMeshPath: MORPH_MESH_PATH, morphTargetName: MORPH_TARGET_NAME }, expected: 'error|MORPH_NOT_FOUND' },

    // === CLEANUP ===
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
  );
}

runToolTests('animation-physics', testCases);

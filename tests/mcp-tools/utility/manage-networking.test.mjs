#!/usr/bin/env node
/**
 * manage_networking Tool Integration Tests
 * Exercises all networking actions against real Blueprint/actor targets.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TEST_FOLDER = `/Game/MCPTest/GameplayNetworking_${ts}`;
const ACTOR_BP_NAME = `BP_NetworkActor_${ts}`;
const CHARACTER_BP_NAME = `BP_NetworkCharacter_${ts}`;
const ACTOR_BP_PATH = `${TEST_FOLDER}/${ACTOR_BP_NAME}`;
const CHARACTER_BP_PATH = `${TEST_FOLDER}/${CHARACTER_BP_NAME}`;
const EXPECTED_ACTOR_BP_ASSET_PATH = ACTOR_BP_PATH;
const EXPECTED_CHARACTER_BP_ASSET_PATH = CHARACTER_BP_PATH;
const TARGET_ACTOR = `MCP_NetworkTarget_${ts}`;
const OWNER_ACTOR = `MCP_NetworkOwner_${ts}`;
const PAWN_ACTOR = `MCP_NetworkPawn_${ts}`;
const RPC_FUNCTION = `Server_DoThing_${ts}`;
const REP_NOTIFY_FUNCTION = `OnRep_NetworkValue_${ts}`;

const blueprintAssertion = (expectedPath, label) => [
  { path: 'structuredContent.result.success', equals: true, label: `${label} native success flag` },
  { path: 'structuredContent.result.existsAfter', equals: true, label: `${label} asset still exists` },
  { path: 'structuredContent.receipt.changes', includes: expectedPath, label: `${label} target package verified` }
];

const testCases = [
  // === SETUP ===
  {
    scenario: 'Setup: create replicated actor blueprint',
    toolName: 'manage_blueprint',
    arguments: { action: 'create_blueprint', name: ACTOR_BP_NAME, savePath: TEST_FOLDER, parentClass: 'Actor' },
    expected: 'success|already exists',
    assertions: [{ path: 'structuredContent.result.blueprintPath', equals: EXPECTED_ACTOR_BP_ASSET_PATH, label: 'network actor blueprint created' }]
  },
  { scenario: 'Setup: add replicated flag variable', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: ACTOR_BP_PATH, variableName: 'ReplicatedFlag', variableType: 'Boolean' }, expected: 'success|already exists' },
  { scenario: 'Setup: add rep notify variable', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: ACTOR_BP_PATH, variableName: 'RepNotifyValue', variableType: 'Float' }, expected: 'success|already exists' },
  { scenario: 'Setup: compile network actor blueprint', toolName: 'manage_blueprint', arguments: { action: 'compile', blueprintPath: ACTOR_BP_PATH }, expected: 'success' },
  {
    scenario: 'Setup: create network character blueprint',
    toolName: 'manage_blueprint',
    arguments: { action: 'create_blueprint', name: CHARACTER_BP_NAME, savePath: TEST_FOLDER, parentClass: 'Character' },
    expected: 'success|already exists',
    assertions: [{ path: 'structuredContent.result.blueprintPath', equals: EXPECTED_CHARACTER_BP_ASSET_PATH, label: 'network character blueprint created' }]
  },
  { scenario: 'Setup: spawn target actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: TARGET_ACTOR, location: { x: 0, y: 0, z: 100 } }, expected: 'success', assertions: [{ path: 'structuredContent.result.actorName', equals: TARGET_ACTOR, label: 'network target actor spawned' }] },
  { scenario: 'Setup: spawn owner actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: OWNER_ACTOR, location: { x: 160, y: 0, z: 100 } }, expected: 'success', assertions: [{ path: 'structuredContent.result.actorName', equals: OWNER_ACTOR, label: 'network owner actor spawned' }] },
  { scenario: 'Setup: spawn pawn actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.DefaultPawn', actorName: PAWN_ACTOR, location: { x: 320, y: 0, z: 140 } }, expected: 'success', assertions: [{ path: 'structuredContent.result.actorName', equals: PAWN_ACTOR, label: 'network pawn actor spawned' }] },

  // === REPLICATION ===
  { scenario: 'CONFIG: set_property_replicated', toolName: 'manage_networking', arguments: { action: 'set_property_replicated', blueprintPath: ACTOR_BP_PATH, propertyName: 'ReplicatedFlag', replicated: true }, expected: 'success', assertions: blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'set_property_replicated') },
  { scenario: 'CONFIG: set_replication_condition', toolName: 'manage_networking', arguments: { action: 'set_replication_condition', blueprintPath: ACTOR_BP_PATH, propertyName: 'ReplicatedFlag', condition: 'COND_OwnerOnly' }, expected: 'success', assertions: blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'set_replication_condition') },
  { scenario: 'CONFIG: configure_net_update_frequency', toolName: 'manage_networking', arguments: { action: 'configure_net_update_frequency', blueprintPath: ACTOR_BP_PATH, netUpdateFrequency: 33, minNetUpdateFrequency: 7 }, expected: 'success', assertions: blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'configure_net_update_frequency') },
  { scenario: 'CONFIG: configure_net_priority', toolName: 'manage_networking', arguments: { action: 'configure_net_priority', blueprintPath: ACTOR_BP_PATH, netPriority: 2.75 }, expected: 'success', assertions: blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'configure_net_priority') },
  { scenario: 'CONFIG: set_replication_condition refuses an unknown condition', toolName: 'manage_networking', arguments: { action: 'set_replication_condition', blueprintPath: ACTOR_BP_PATH, propertyName: 'ReplicatedFlag', condition: 'COND_NoSuchCondition' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CONFIG: set_net_dormancy', toolName: 'manage_networking', arguments: { action: 'set_net_dormancy', blueprintPath: ACTOR_BP_PATH, dormancy: 'DORM_Awake' }, expected: 'success', assertions: blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'set_net_dormancy') },
  {
    scenario: 'CONFIG: configure_replication_graph',
    toolName: 'manage_networking',
    arguments: { action: 'configure_replication_graph', blueprintPath: ACTOR_BP_PATH, spatiallyLoaded: true, netLoadOnClient: false },
    expected: 'success',
    assertions: [
      ...blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'configure_replication_graph'),
      { path: 'structuredContent.result.spatiallyLoaded', equals: true, label: 'replication graph spatial flag returned' },
      { path: 'structuredContent.result.netLoadOnClient', equals: false, label: 'replication graph client load flag returned' }
    ]
  },

  // === RPCS ===
  { scenario: 'CREATE: create_rpc_function refuses an unknown rpcType', toolName: 'manage_networking', arguments: { action: 'create_rpc_function', blueprintPath: ACTOR_BP_PATH, functionName: `Bad_RPC_${ts}`, rpcType: 'Sideways' }, expected: 'error|INVALID_ARGUMENT' },
  {
    scenario: 'CREATE: create_rpc_function',
    toolName: 'manage_networking',
    arguments: { action: 'create_rpc_function', blueprintPath: ACTOR_BP_PATH, functionName: RPC_FUNCTION, rpcType: 'server', reliable: true, inputs: [{ name: 'Amount', type: 'Float' }] },
    expected: 'success',
    assertions: [
      ...blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'create_rpc_function'),
      { path: 'structuredContent.result.functionName', equals: RPC_FUNCTION, label: 'RPC function name returned' },
      { path: 'structuredContent.result.rpcType', equals: 'Server', label: 'RPC type returned in its canonical spelling' },
      { path: 'structuredContent.result.reliable', equals: true, label: 'RPC reliability returned at creation' },
      { path: 'structuredContent.result.compiled', equals: true, label: 'RPC with an input compiles' }
    ]
  },
  { scenario: 'CREATE: create_rpc_function refuses a name already taken', toolName: 'manage_networking', arguments: { action: 'create_rpc_function', blueprintPath: ACTOR_BP_PATH, functionName: RPC_FUNCTION, rpcType: 'Client' }, expected: 'error|NAME_TAKEN' },
  { scenario: 'CREATE: create_rpc_function refuses a nameless input', toolName: 'manage_networking', arguments: { action: 'create_rpc_function', blueprintPath: ACTOR_BP_PATH, functionName: `Bad_Input_RPC_${ts}`, rpcType: 'Server', inputs: [{ type: 'Float' }] }, expected: 'error|TYPE_RESOLUTION_FAILED' },
  { scenario: 'CONFIG: configure_rpc_validation refuses validation a Blueprint RPC cannot run', toolName: 'manage_networking', arguments: { action: 'configure_rpc_validation', blueprintPath: ACTOR_BP_PATH, functionName: RPC_FUNCTION, withValidation: true }, expected: 'error|NOT_SUPPORTED' },
  {
    scenario: 'CONFIG: configure_rpc_validation off on an RPC without it changes nothing',
    toolName: 'manage_networking',
    arguments: { action: 'configure_rpc_validation', blueprintPath: ACTOR_BP_PATH, functionName: RPC_FUNCTION, withValidation: false },
    expected: 'success',
    assertions: [
      { path: 'structuredContent.result.withValidation', equals: false, label: 'RPC validation flag returned' },
      { path: 'structuredContent.result.changed', equals: false, label: 'no validation flag was there to clear' }
    ]
  },
  {
    scenario: 'CONFIG: set_rpc_reliability',
    toolName: 'manage_networking',
    arguments: { action: 'set_rpc_reliability', blueprintPath: ACTOR_BP_PATH, functionName: RPC_FUNCTION, reliable: false },
    expected: 'success',
    assertions: [
      ...blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'set_rpc_reliability'),
      { path: 'structuredContent.result.reliable', equals: false, label: 'RPC reliability updated' },
      { path: 'structuredContent.result.changed', equals: true, label: 'RPC reliability changed' }
    ]
  },
  {
    scenario: 'CONFIG: set_rpc_reliability to the value it has changes nothing',
    toolName: 'manage_networking',
    arguments: { action: 'set_rpc_reliability', blueprintPath: ACTOR_BP_PATH, functionName: RPC_FUNCTION, reliable: false },
    expected: 'success',
    assertions: [{ path: 'structuredContent.result.changed', equals: false, label: 'RPC already unreliable' }]
  },

  // === AUTHORITY / OWNERSHIP ===
  {
    scenario: 'CONFIG: set_autonomous_proxy',
    toolName: 'manage_networking',
    arguments: { action: 'set_autonomous_proxy', blueprintPath: ACTOR_BP_PATH, isAutonomousProxy: true },
    expected: 'success',
    assertions: [
      ...blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'set_autonomous_proxy'),
      { path: 'structuredContent.result.isAutonomousProxy', equals: true, label: 'autonomous proxy flag returned' }
    ]
  },

  // Ownership, authority and local control are states of a running world: read and set on the Play copies of the
  // actors placed above.
  { scenario: 'PLAYBACK: start PIE for ownership and authority', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'CONFIG: set_owner refuses an unknown owner', toolName: 'manage_networking', arguments: { action: 'set_owner', actorName: TARGET_ACTOR, ownerActorName: `MCP_NoSuchOwner_${ts}` }, expected: 'error|NOT_FOUND' },
  { scenario: 'CONFIG: set_owner', toolName: 'manage_networking', arguments: { action: 'set_owner', actorName: TARGET_ACTOR, ownerActorName: OWNER_ACTOR }, expected: 'success', assertions: [{ path: 'structuredContent.result.success', equals: true, label: 'set_owner native success flag' }, { path: 'structuredContent.receipt.changes', includes: TARGET_ACTOR, label: 'set_owner target actor verified' }, { path: 'structuredContent.result.existsAfter', equals: true, label: 'set_owner target actor still exists' }] },
  { scenario: 'INFO: check_has_authority', toolName: 'manage_networking', arguments: { action: 'check_has_authority', actorName: TARGET_ACTOR }, expected: 'success', assertions: [{ path: 'structuredContent.result.success', equals: true, label: 'authority check native success flag' }, { path: 'structuredContent.result.hasAuthority', equals: true, label: 'the Play copy of a placed actor has authority' }, { path: 'structuredContent.result.role', equals: 'ROLE_Authority', label: 'its role returned' }] },
  { scenario: 'INFO: check_is_locally_controlled', toolName: 'manage_networking', arguments: { action: 'check_is_locally_controlled', actorName: PAWN_ACTOR }, expected: 'success', assertions: [{ path: 'structuredContent.result.success', equals: true, label: 'local-control check native success flag' }, { path: 'structuredContent.result.isLocallyControlled', equals: true, label: 'a placed DefaultPawn is possessed by its AI controller in Play, which is local to the server' }, { path: 'structuredContent.result.isLocalController', equals: false, label: 'no local player controller drives it' }] },
  { scenario: 'PLAYBACK: stop PIE after ownership and authority', toolName: 'control_editor', arguments: { action: 'stop_pie' }, expected: 'success' },

  // === RELEVANCY / SERIALIZATION ===
  { scenario: 'CONFIG: configure_net_cull_distance', toolName: 'manage_networking', arguments: { action: 'configure_net_cull_distance', blueprintPath: ACTOR_BP_PATH, netCullDistanceSquared: 640000, useOwnerNetRelevancy: true }, expected: 'success', assertions: blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'configure_net_cull_distance') },
  { scenario: 'CONFIG: set_always_relevant', toolName: 'manage_networking', arguments: { action: 'set_always_relevant', blueprintPath: ACTOR_BP_PATH, alwaysRelevant: true }, expected: 'success', assertions: blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'set_always_relevant') },
  { scenario: 'CONFIG: set_only_relevant_to_owner', toolName: 'manage_networking', arguments: { action: 'set_only_relevant_to_owner', blueprintPath: ACTOR_BP_PATH, onlyRelevantToOwner: false }, expected: 'success', assertions: blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'set_only_relevant_to_owner') },
  {
    scenario: 'CONFIG: set_replicated_using',
    toolName: 'manage_networking',
    arguments: { action: 'set_replicated_using', blueprintPath: ACTOR_BP_PATH, propertyName: 'RepNotifyValue', repNotifyFunc: REP_NOTIFY_FUNCTION },
    expected: 'success',
    assertions: [
      ...blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'set_replicated_using'),
      { path: 'structuredContent.result.functionCreated', equals: true, label: 'missing RepNotify function created' }
    ]
  },
  { scenario: 'CONFIG: set_rpc_reliability refuses a function that is not an RPC', toolName: 'manage_networking', arguments: { action: 'set_rpc_reliability', blueprintPath: ACTOR_BP_PATH, functionName: REP_NOTIFY_FUNCTION, reliable: true }, expected: 'error|NOT_AN_RPC' },
  { scenario: 'CONFIG: configure_push_model refuses a per-variable switch no engine code reads', toolName: 'manage_networking', arguments: { action: 'configure_push_model', blueprintPath: ACTOR_BP_PATH, usePushModel: true }, expected: 'error|NOT_SUPPORTED' },
  {
    scenario: 'CONFIG: configure_push_model false clears the entries',
    toolName: 'manage_networking',
    arguments: { action: 'configure_push_model', blueprintPath: ACTOR_BP_PATH, usePushModel: false },
    expected: 'success',
    assertions: [
      ...blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'configure_push_model'),
      { path: 'structuredContent.result.usePushModel', equals: false, label: 'push model flag returned' }
    ]
  },

  // === NETWORK PREDICTION ===
  {
    scenario: 'CONFIG: configure_client_prediction',
    toolName: 'manage_networking',
    arguments: { action: 'configure_client_prediction', blueprintPath: CHARACTER_BP_PATH, enablePrediction: true },
    expected: 'success',
    assertions: [
      ...blueprintAssertion(EXPECTED_CHARACTER_BP_ASSET_PATH, 'configure_client_prediction'),
      { path: 'structuredContent.result.enablePrediction', equals: true, label: 'client prediction flag returned' }
    ]
  },
  {
    scenario: 'CONFIG: configure_server_correction',
    toolName: 'manage_networking',
    arguments: { action: 'configure_server_correction', blueprintPath: CHARACTER_BP_PATH, smoothingRate: 0.35 },
    expected: 'success',
    assertions: [
      ...blueprintAssertion(EXPECTED_CHARACTER_BP_ASSET_PATH, 'configure_server_correction'),
      { path: 'structuredContent.result.smoothingRate', equals: 0.35, label: 'server correction smoothing rate returned' }
    ]
  },
  { scenario: 'CONFIG: configure_movement_prediction', toolName: 'manage_networking', arguments: { action: 'configure_movement_prediction', blueprintPath: CHARACTER_BP_PATH, networkSmoothingMode: 'Exponential', networkMaxSmoothUpdateDistance: 512, networkNoSmoothUpdateDistance: 768 }, expected: 'success', assertions: blueprintAssertion(EXPECTED_CHARACTER_BP_ASSET_PATH, 'configure_movement_prediction') },
  {
    scenario: 'CREATE: add_network_prediction_data adds an owner-only variable',
    toolName: 'manage_networking',
    arguments: { action: 'add_network_prediction_data', blueprintPath: CHARACTER_BP_PATH, dataType: 'Vector', variableName: 'PredictedLocation' },
    expected: 'success',
    assertions: [
      { path: 'structuredContent.result.variableName', equals: 'PredictedLocation', label: 'prediction variable named' },
      { path: 'structuredContent.result.created', equals: true, label: 'prediction variable created' },
      { path: 'structuredContent.result.saved', equals: true, label: 'blueprint saved with the variable' }
    ]
  },
  {
    scenario: 'CONFIG: configure_prediction add_data on the same variable changes nothing',
    toolName: 'manage_networking',
    arguments: { action: 'configure_prediction', setting: 'add_data', blueprintPath: CHARACTER_BP_PATH, dataType: 'Vector', variableName: 'PredictedLocation' },
    expected: 'success',
    assertions: [
      { path: 'structuredContent.result.created', equals: false, label: 'no second variable' },
      { path: 'structuredContent.result.updated', equals: false, label: 'already owner-only, nothing converted' }
    ]
  },
  { scenario: 'CREATE: add_network_prediction_data default name', toolName: 'manage_networking', arguments: { action: 'add_network_prediction_data', blueprintPath: CHARACTER_BP_PATH, dataType: 'Rotator' }, expected: 'success', assertions: [{ path: 'structuredContent.result.variableName', equals: 'PredictionData_Rotator', label: 'default prediction variable name' }] },
  { scenario: 'Setup: add a double-precision speed variable', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: CHARACTER_BP_PATH, variableName: 'PredictedSpeed', variableType: 'Double' }, expected: 'success|already exists' },
  {
    scenario: 'CONFIG: add_network_prediction_data Float converts a double variable',
    toolName: 'manage_networking',
    arguments: { action: 'add_network_prediction_data', blueprintPath: CHARACTER_BP_PATH, dataType: 'Float', variableName: 'PredictedSpeed' },
    expected: 'success',
    assertions: [
      { path: 'structuredContent.result.created', equals: false, label: 'existing real variable reused' },
      { path: 'structuredContent.result.updated', equals: true, label: 'real variable converted despite float or double precision' }
    ]
  },
  { scenario: 'CREATE: add_network_prediction_data refuses a type clash', toolName: 'manage_networking', arguments: { action: 'add_network_prediction_data', blueprintPath: CHARACTER_BP_PATH, dataType: 'Rotator', variableName: 'PredictedLocation' }, expected: 'error|VARIABLE_TYPE_CONFLICT' },
  { scenario: 'CREATE: add_network_prediction_data refuses a plain Actor Blueprint', toolName: 'manage_networking', arguments: { action: 'add_network_prediction_data', blueprintPath: ACTOR_BP_PATH, dataType: 'Vector', variableName: 'PredictedLocation' }, expected: 'error|NOT_SUPPORTED' },
  { scenario: 'CREATE: add_network_prediction_data refuses an unknown type', toolName: 'manage_networking', arguments: { action: 'add_network_prediction_data', blueprintPath: CHARACTER_BP_PATH, dataType: 'NoSuchType' }, expected: 'error|TYPE_RESOLUTION_FAILED' },

  // === CONNECTION / ROLE / INFO ===
  {
    scenario: 'CONFIG: configure_net_driver',
    toolName: 'manage_networking',
    arguments: { action: 'configure_net_driver', maxClientRate: 15000, maxInternetClientRate: 10000, netServerMaxTickRate: 30 },
    expected: 'success',
    assertions: [
      { path: 'structuredContent.result.success', equals: true, label: 'net driver native success flag' },
      { path: 'structuredContent.result.maxClientRate', equals: 15000, label: 'net driver max client rate returned' },
      { path: 'structuredContent.result.maxInternetClientRate', equals: 10000, label: 'net driver internet client rate returned' },
      { path: 'structuredContent.result.netServerMaxTickRate', equals: 30, label: 'net driver max tick rate returned' }
    ]
  },
  {
    scenario: 'CONFIG: set_net_role',
    toolName: 'manage_networking',
    arguments: { action: 'set_net_role', blueprintPath: ACTOR_BP_PATH, role: 'ROLE_AutonomousProxy' },
    expected: 'success',
    assertions: [
      ...blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'set_net_role'),
      { path: 'structuredContent.result.role', equals: 'ROLE_AutonomousProxy', label: 'net role returned' },
      { path: 'structuredContent.result.replicates', equals: true, label: 'proxy role enables replication' }
    ]
  },
  { scenario: 'CONFIG: configure_replicated_movement', toolName: 'manage_networking', arguments: { action: 'configure_replicated_movement', blueprintPath: ACTOR_BP_PATH, replicateMovement: true }, expected: 'success', assertions: blueprintAssertion(EXPECTED_ACTOR_BP_ASSET_PATH, 'configure_replicated_movement') },
  {
    scenario: 'INFO: get_networking_info',
    toolName: 'manage_networking',
    arguments: { action: 'get_networking_info', blueprintPath: ACTOR_BP_PATH },
    expected: 'success',
    assertions: [
      { path: 'structuredContent.result.success', equals: true, label: 'networking info native success flag' },
      { path: 'structuredContent.result.networkingInfo.bReplicates', equals: true, label: 'networking info reads replicated actor CDO' },
      { path: 'structuredContent.result.networkingInfo.bAlwaysRelevant', equals: true, label: 'networking info reads always relevant flag' },
      { path: 'structuredContent.result.networkingInfo.bOnlyRelevantToOwner', equals: false, label: 'networking info reads owner-only relevancy flag' },
      { path: 'structuredContent.result.networkingInfo.netUpdateFrequency', equals: 33, label: 'networking info reads net update frequency' },
      { path: 'structuredContent.result.networkingInfo.minNetUpdateFrequency', equals: 7, label: 'networking info reads min net update frequency' },
      { path: 'structuredContent.result.networkingInfo.netCullDistanceSquared', equals: 640000, label: 'networking info reads cull distance' },
      { path: 'structuredContent.result.networkingInfo.netPriority', equals: 2.75, label: 'networking info reads net priority' },
      { path: 'structuredContent.result.networkingInfo.netDormancy', equals: 'DORM_Awake', label: 'networking info reads dormancy' }
    ]
  },
  { scenario: 'AUDIT: audit_replication reads the replicated Blueprint', toolName: 'manage_networking', arguments: { action: 'audit_replication', blueprintPath: ACTOR_BP_PATH, maxFindings: 10 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.replicates', equals: true, label: 'the Blueprint replicates' },
    { path: 'structuredContent.result.findingCount', gte: 0, label: 'findings are counted' },
  ] },
  // params envelope: clients that cannot send arbitrary top-level fields nest them
  // under `params`, which is merged with top-level arguments before routing.
  {
    scenario: 'INFO: get_networking_info via params envelope',
    toolName: 'manage_networking',
    arguments: { action: 'get_networking_info', params: { blueprintPath: ACTOR_BP_PATH } },
    expected: 'success',
    assertions: [
      { path: 'structuredContent.result.networkingInfo.bReplicates', equals: true, label: 'nested params resolved the same replicated actor CDO' },
      { path: 'structuredContent.result.networkingInfo.netUpdateFrequency', equals: 33, label: 'nested params read the configured net update frequency' }
    ]
  },

  // === CLEANUP ===
  { scenario: 'Cleanup: delete spawned actors', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [TARGET_ACTOR, OWNER_ACTOR, PAWN_ACTOR] }, expected: 'success|not found' },
];

// === SESSION AND LOCAL MULTIPLAYER ACTIONS ===
{
  /**
   * manage_networking session action integration tests
   * Exercises all session/local-multiplayer/LAN/voice actions against the live bridge.
   */

  const TEST_FOLDER = '/Game/MCPTest/GameplayAssets';
  const ts = Date.now();

  const PLAYER_NAME = `MCP_Player_${ts}`;
  const TARGET_PLAYER_ID = `MCP_TargetId_${ts}`;
  const MAP_PATH = '/Game/MCPTest/MainLevel';
  const HOST_OPTIONS = 'MCPTest=1';
  const HOST_TRAVEL_URL = `${MAP_PATH}?listen?bIsLanMatch=1?MaxPlayers=4?${HOST_OPTIONS}`;

  testCases.push(
    // === SETUP ===
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },

    // === SESSION CONFIGURATION ===

    // === SPLIT-SCREEN CONFIGURATION ===
    {
      scenario: 'CONFIG: configure_split_screen',
      toolName: 'manage_networking',
      arguments: { action: 'configure_split_screen', enabled: true, splitScreenType: 'TwoPlayer_Vertical' },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.enabled', equals: true, label: 'split-screen enabled flag applied' },
        { path: 'structuredContent.result.splitScreenType', equals: 'TwoPlayer_Vertical', label: 'split-screen type applied' },
        { path: 'structuredContent.result.layoutsWritten', equals: 'TwoPlayerSplitscreenLayout', label: 'only the two-player layout written' },
        { path: 'structuredContent.result.success', equals: true, label: 'split-screen native configuration succeeded' }
      ]
    },
    {
      scenario: 'CONFIG: set_split_screen_type writes only the three-player layout',
      toolName: 'manage_networking',
      arguments: { action: 'set_split_screen_type', splitScreenType: 'ThreePlayer_FavorBottom', enabled: true },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.splitScreenType', equals: 'ThreePlayer_FavorBottom', label: 'three-player layout applied' },
        { path: 'structuredContent.result.layoutsWritten', equals: 'ThreePlayerSplitscreenLayout', label: 'only the three-player layout written' },
        { path: 'structuredContent.result.settingsSaved', equals: true, label: 'GameMapsSettings saved' }
      ]
    },
    { scenario: 'CONFIG: configure_session split_screen refuses an unknown layout', toolName: 'manage_networking', arguments: { action: 'configure_session', setting: 'split_screen', splitScreenType: 'Diagonal' }, expected: 'error|INVALID_ARGUMENT' },

    // === PROJECT NETWORK CONFIG (DefaultEngine.ini, read back from disk) ===
    {
      scenario: 'CONFIG: configure_session lan_play writes the default game port',
      toolName: 'manage_networking',
      arguments: { action: 'configure_session', setting: 'lan_play', serverPort: 7777 },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.serverPort', equals: 7777, label: 'default game port applied' },
        { path: 'structuredContent.result.persisted', equals: true, label: 'port read back from DefaultEngine.ini' }
      ]
    },
    { scenario: 'CONFIG: configure_lan_play refuses a privileged port', toolName: 'manage_networking', arguments: { action: 'configure_lan_play', serverPort: 80 }, expected: 'error|INVALID_ARGUMENT' },
    {
      scenario: 'CONFIG: configure_session interface selects the Null subsystem',
      toolName: 'manage_networking',
      arguments: { action: 'configure_session', setting: 'interface', interfaceType: 'Null' },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.interfaceType', equals: 'Null', label: 'DefaultPlatformService written' },
        { path: 'structuredContent.result.written.0', equals: '[OnlineSubsystem] DefaultPlatformService=Null', label: 'only the choice written: Null is enabled by config' },
        { path: 'structuredContent.result.requiresRestart', equals: true, label: 'subsystem choice applies on next launch' }
      ]
    },
    { scenario: 'CONFIG: configure_session_interface refuses LAN', toolName: 'manage_networking', arguments: { action: 'configure_session_interface', interfaceType: 'LAN' }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'CONFIG: configure_session_interface refuses Utils, which is no subsystem', toolName: 'manage_networking', arguments: { action: 'configure_session_interface', interfaceType: 'Utils' }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'CONFIG: configure_session_interface refuses a subsystem whose plugin is off', toolName: 'manage_networking', arguments: { action: 'configure_session_interface', interfaceType: 'Tencent' }, expected: 'error|PLUGIN_NOT_ENABLED' },
    {
      scenario: 'CONFIG: configure_voice settings writes the voice console variables',
      toolName: 'manage_networking',
      arguments: { action: 'configure_voice', setting: 'settings', micInputGain: 1, noiseGateThreshold: 0.08, silenceDetectionThreshold: 0.08, sampleRate: 16000 },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.written.3', equals: '[/Script/Engine.AudioSettings] VoiPSampleRate=Low16000Hz', label: 'sample rate entry written last' },
        { path: 'structuredContent.result.liveApplied.2', equals: 'voice.SilenceDetectionThreshold', label: 'all three voice console variables live' },
        { path: 'structuredContent.result.requiresRestart', equals: true, label: 'sample rate applies on next launch' }
      ]
    },
    { scenario: 'CONFIG: configure_voice_settings refuses an unsupported sample rate', toolName: 'manage_networking', arguments: { action: 'configure_voice_settings', voiceEnabled: true, sampleRate: 44100 }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ACTION: join_lan_server outside PIE is refused', toolName: 'manage_networking', arguments: { action: 'host_lan_server', serverOp: 'join', serverAddress: '127.0.0.1', serverPort: 7777, travelOptions: 'Name=McpJoin' }, expected: 'error|PIE_NOT_RUNNING' },
    { scenario: 'ACTION: join_lan_server refuses an address carrying a port', toolName: 'manage_networking', arguments: { action: 'join_lan_server', serverAddress: '127.0.0.1:7777' }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ACTION: join_lan_server refuses an address the engine reads as a map name', toolName: 'manage_networking', arguments: { action: 'join_lan_server', serverAddress: 'L_Arena#x' }, expected: 'error|INVALID_ARGUMENT' },

    // === PIE-ONLY LOCAL MULTIPLAYER ===
    { scenario: 'PLAYBACK: start PIE for local players', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
    {
      scenario: 'INFO: get_sessions_info before adding local player',
      toolName: 'manage_networking',
      arguments: { action: 'get_sessions_info' },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.sessionsInfo.inPlaySession', equals: true, label: 'PIE session active before local-player mutation' },
        { path: 'structuredContent.result.sessionsInfo.localPlayerCount', equals: 1, label: 'primary local player present before add' }
      ]
    },
    {
      scenario: 'ADD: add_local_player',
      toolName: 'manage_networking',
      arguments: { action: 'add_local_player', controllerId: 1 },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.playerIndex', equals: 1, label: 'secondary local player index returned' },
        { path: 'structuredContent.result.controllerId', equals: 1, label: 'secondary local player controller returned' },
        { path: 'structuredContent.result.totalLocalPlayers', equals: 2, label: 'local player count incremented' }
      ]
    },
    {
      scenario: 'INFO: get_sessions_info after adding local player',
      toolName: 'manage_networking',
      arguments: { action: 'get_sessions_info' },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.sessionsInfo.localPlayerCount', equals: 2, label: 'local player count read back after add' },
        { path: 'structuredContent.result.sessionsInfo.splitScreenActive', equals: true, label: 'split-screen active with two local players' }
      ]
    },
    {
      scenario: 'DELETE: remove_local_player',
      toolName: 'manage_networking',
      arguments: { action: 'remove_local_player', playerIndex: 1 },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.removedPlayerIndex', equals: 1, label: 'secondary local player removed' },
        { path: 'structuredContent.result.remainingPlayers', equals: 1, label: 'local player count decremented' }
      ]
    },
    {
      scenario: 'INFO: get_sessions_info after removing local player',
      toolName: 'manage_networking',
      arguments: { action: 'get_sessions_info' },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.sessionsInfo.localPlayerCount', equals: 1, label: 'local player count read back after remove' },
        { path: 'structuredContent.result.sessionsInfo.splitScreenActive', equals: false, label: 'split-screen inactive after removing secondary player' }
      ]
    },

    // === LAN CONFIGURATION ===
    {
      scenario: 'ACTION: host_lan_server',
      toolName: 'manage_networking',
      arguments: { action: 'host_lan_server', mapName: MAP_PATH, maxPlayers: 4, travelOptions: HOST_OPTIONS, executeTravel: false },
      expected: 'success',
      assertions: [
        { path: 'structuredContent.result.mapPath', equals: MAP_PATH, label: 'LAN host map path returned' },
        { path: 'structuredContent.result.travelURL', equals: HOST_TRAVEL_URL, label: 'LAN host travel URL constructed' },
        { path: 'structuredContent.result.travelExecuted', equals: false, label: 'LAN host test avoids disruptive travel' }
      ]
    },

    // === VOICE CHAT CONFIGURATION ===
    {
      scenario: 'ERROR: enable_voice_chat answers NOT_SUPPORTED',
      toolName: 'manage_networking',
      arguments: { action: 'enable_voice_chat', voiceEnabled: false },
      expected: 'error|NOT_SUPPORTED'
    },
    {
      scenario: 'ACTION: mute_player',
      toolName: 'manage_networking',
      arguments: { action: 'mute_player', playerName: PLAYER_NAME, muted: true, localPlayerNum: 0, systemWide: false },
      // The test project configures no voice chat and no online voice interface (bHasVoiceEnabled is off, and the
      // subsystem choice above applies only after a restart), so the mute cannot be applied and is refused, naming
      // what it was asked to do.
      expected: 'error|NOT_SUPPORTED',
      assertions: [
        { path: 'structuredContent.typedError.unrealDetail.target', equals: PLAYER_NAME, label: 'mute player target returned' },
        { path: 'structuredContent.typedError.unrealDetail.muted', equals: true, label: 'mute state returned' },
        { path: 'structuredContent.typedError.unrealDetail.appliedToVoiceInterface', equals: false, label: 'no voice interface applied it' }
      ]
    },
    {
      scenario: 'ACTION: mute_player via targetPlayerId',
      toolName: 'manage_networking',
      arguments: { action: 'mute_player', targetPlayerId: TARGET_PLAYER_ID, muted: false, localPlayerNum: 0, systemWide: true },
      expected: 'error|NOT_SUPPORTED',
      assertions: [
        { path: 'structuredContent.typedError.unrealDetail.target', equals: TARGET_PLAYER_ID, label: 'target player id returned' },
        { path: 'structuredContent.typedError.unrealDetail.muted', equals: false, label: 'unmute state returned' },
        { path: 'structuredContent.typedError.unrealDetail.localPlayerNum', equals: 0, label: 'local player number returned' },
        { path: 'structuredContent.typedError.unrealDetail.systemWide', equals: true, label: 'system-wide mute flag returned' }
      ]
    },

    // === CLEANUP ===
    { scenario: 'PLAYBACK: stop PIE after session tests', toolName: 'control_editor', arguments: { action: 'stop_pie' }, expected: 'success' },
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' },
  );
}

// === GAME FRAMEWORK ACTIONS ===
{
  /**
   * manage_networking game framework action integration tests
   * Covers all 20 actions with live Blueprint mutations and readbacks.
   */

  const ts = Date.now();
  const TEST_FOLDER = `/Game/MCPTest/GameplayFramework_${ts}`;

  const GAME_MODE_NAME = `BP_FrameworkGameMode_${ts}`;
  const GAME_STATE_NAME = `BP_FrameworkGameState_${ts}`;
  const PLAYER_CONTROLLER_NAME = `BP_FrameworkPlayerController_${ts}`;
  const PLAYER_STATE_NAME = `BP_FrameworkPlayerState_${ts}`;
  const GAME_INSTANCE_NAME = `BP_FrameworkGameInstance_${ts}`;
  const HUD_NAME = `BP_FrameworkHUD_${ts}`;
  const PLAYER_START_NAME = `MCP_PlayerStart_${ts}`;

  const GAME_MODE_ASSET_PATH = `${TEST_FOLDER}/${GAME_MODE_NAME}`;
  const GAME_MODE_OBJECT_PATH = `${GAME_MODE_ASSET_PATH}.${GAME_MODE_NAME}`;
  const BASE_GAME_MODE_NAME = `GM_Base_${ts}`;
  const BASE_GAME_MODE_OBJECT_PATH = `${TEST_FOLDER}/${BASE_GAME_MODE_NAME}.${BASE_GAME_MODE_NAME}`;
  const GAME_STATE_ASSET_PATH = `${TEST_FOLDER}/${GAME_STATE_NAME}`;
  const GAME_STATE_OBJECT_PATH = `${GAME_STATE_ASSET_PATH}.${GAME_STATE_NAME}`;
  const PLAYER_CONTROLLER_ASSET_PATH = `${TEST_FOLDER}/${PLAYER_CONTROLLER_NAME}`;
  const PLAYER_CONTROLLER_OBJECT_PATH = `${PLAYER_CONTROLLER_ASSET_PATH}.${PLAYER_CONTROLLER_NAME}`;
  const PLAYER_STATE_ASSET_PATH = `${TEST_FOLDER}/${PLAYER_STATE_NAME}`;
  const PLAYER_STATE_OBJECT_PATH = `${PLAYER_STATE_ASSET_PATH}.${PLAYER_STATE_NAME}`;
  const GAME_INSTANCE_ASSET_PATH = `${TEST_FOLDER}/${GAME_INSTANCE_NAME}`;
  const GAME_INSTANCE_OBJECT_PATH = `${GAME_INSTANCE_ASSET_PATH}.${GAME_INSTANCE_NAME}`;
  const HUD_ASSET_PATH = `${TEST_FOLDER}/${HUD_NAME}`;
  const HUD_OBJECT_PATH = `${HUD_ASSET_PATH}.${HUD_NAME}`;

  const DEFAULT_PAWN_CLASS = '/Script/Engine.DefaultPawn';
  const PLAYER_CONTROLLER_CLASS = '/Script/Engine.PlayerController';
  const GAME_STATE_CLASS = '/Script/Engine.GameState';
  const PLAYER_STATE_CLASS = '/Script/Engine.PlayerState';
  const SPECTATOR_CLASS = '/Script/Engine.SpectatorPawn';

  const createBlueprintAssertions = (assetPath, objectPath, label) => [
    { path: 'structuredContent.result.success', equals: true, label: `${label} native success flag` },
    { path: 'structuredContent.result.blueprintPath', equals: objectPath, label: `${label} object path returned` },
    { path: 'structuredContent.result.assetPath', equals: assetPath, label: `${label} package path verified` },
    { path: 'structuredContent.result.existsAfter', equals: true, label: `${label} exists after creation` },
    { path: 'structuredContent.result.assetClass', equals: 'Blueprint', label: `${label} asset class verified` }
  ];

  const gameModePathAssertion = (label) => [
    { path: 'structuredContent.result.success', equals: true, label: `${label} native success flag` },
    { path: 'structuredContent.result.blueprintPath', equals: GAME_MODE_OBJECT_PATH, label: `${label} target game mode returned` }
  ];

  testCases.push(
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },

    { scenario: 'CREATE: create_hud_class', toolName: 'manage_networking', arguments: { action: 'create_hud_class', name: HUD_NAME, path: TEST_FOLDER, parentClass: '/Script/Engine.HUD' }, expected: 'success', timeoutMs: 120000, assertions: createBlueprintAssertions(HUD_ASSET_PATH, HUD_OBJECT_PATH, 'hud blueprint') },
    { scenario: 'CREATE: create_game_mode', toolName: 'manage_networking', arguments: { action: 'create_game_mode', name: GAME_MODE_NAME, path: TEST_FOLDER, parentClass: '/Script/Engine.GameMode', defaultPawnClass: DEFAULT_PAWN_CLASS, hudClass: HUD_OBJECT_PATH, save: true }, expected: 'success', assertions: createBlueprintAssertions(GAME_MODE_ASSET_PATH, GAME_MODE_OBJECT_PATH, 'game mode blueprint') },
    { scenario: 'CREATE: create_game_state', toolName: 'manage_networking', arguments: { action: 'create_game_state', name: GAME_STATE_NAME, path: TEST_FOLDER, parentClass: '/Script/Engine.GameState' }, expected: 'success', assertions: createBlueprintAssertions(GAME_STATE_ASSET_PATH, GAME_STATE_OBJECT_PATH, 'game state blueprint') },
    { scenario: 'CREATE: create_player_controller', toolName: 'manage_networking', arguments: { action: 'create_player_controller', name: PLAYER_CONTROLLER_NAME, path: TEST_FOLDER, parentClass: '/Script/Engine.PlayerController' }, expected: 'success', assertions: createBlueprintAssertions(PLAYER_CONTROLLER_ASSET_PATH, PLAYER_CONTROLLER_OBJECT_PATH, 'player controller blueprint') },
    { scenario: 'CREATE: create_player_state', toolName: 'manage_networking', arguments: { action: 'create_player_state', name: PLAYER_STATE_NAME, path: TEST_FOLDER, parentClass: '/Script/Engine.PlayerState' }, expected: 'success', assertions: createBlueprintAssertions(PLAYER_STATE_ASSET_PATH, PLAYER_STATE_OBJECT_PATH, 'player state blueprint') },
    { scenario: 'CREATE: create_game_instance', toolName: 'manage_networking', arguments: { action: 'create_game_instance', name: GAME_INSTANCE_NAME, path: TEST_FOLDER, parentClass: '/Script/Engine.GameInstance' }, expected: 'success', assertions: createBlueprintAssertions(GAME_INSTANCE_ASSET_PATH, GAME_INSTANCE_OBJECT_PATH, 'game instance blueprint') },
    { scenario: 'CREATE: create_game_mode on GameModeBase', toolName: 'manage_networking', arguments: { action: 'create_game_mode', name: BASE_GAME_MODE_NAME, path: TEST_FOLDER, parentClass: '/Script/Engine.GameModeBase' }, expected: 'success' },
    { scenario: 'CREATE: create_game_state refuses an unloadable parentClass', toolName: 'manage_networking', arguments: { action: 'create_game_state', name: `GS_Missing_${ts}`, path: TEST_FOLDER, parentClass: '/Script/Engine.NoSuchGameState' }, expected: 'error|NOT_FOUND' },

    { scenario: 'CONFIG: set_default_pawn_class', toolName: 'manage_networking', arguments: { action: 'set_default_pawn_class', gameModeBlueprint: GAME_MODE_OBJECT_PATH, pawnClass: DEFAULT_PAWN_CLASS, makeDefault: false }, expected: 'success', assertions: [...gameModePathAssertion('default pawn class'), { path: 'structuredContent.result.madeDefault', equals: false, label: 'project default left alone without makeDefault' }] },
    { scenario: 'CONFIG: set_hud_class', toolName: 'manage_networking', arguments: { action: 'set_hud_class', gameModeBlueprint: GAME_MODE_OBJECT_PATH, hudClass: HUD_OBJECT_PATH, save: true }, expected: 'success', assertions: gameModePathAssertion('hud class') },
    { scenario: 'INFO: read back default pawn class', toolName: 'manage_networking', arguments: { action: 'get_game_framework_info', gameModeBlueprint: GAME_MODE_OBJECT_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.gameFrameworkInfo.defaultPawnClass', equals: DEFAULT_PAWN_CLASS, label: 'default pawn class read back from CDO' }] },
    { scenario: 'CONFIG: set_player_controller_class', toolName: 'manage_networking', arguments: { action: 'set_player_controller_class', gameModeBlueprint: GAME_MODE_OBJECT_PATH, playerControllerClass: PLAYER_CONTROLLER_CLASS }, expected: 'success', assertions: gameModePathAssertion('player controller class') },
    { scenario: 'INFO: read back player controller class', toolName: 'manage_networking', arguments: { action: 'get_game_framework_info', gameModeBlueprint: GAME_MODE_OBJECT_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.gameFrameworkInfo.playerControllerClass', equals: PLAYER_CONTROLLER_CLASS, label: 'player controller class read back from CDO' }] },
    { scenario: 'CONFIG: set_game_state_class', toolName: 'manage_networking', arguments: { action: 'set_game_state_class', gameModeBlueprint: GAME_MODE_OBJECT_PATH, gameStateClass: GAME_STATE_CLASS }, expected: 'success', assertions: gameModePathAssertion('game state class') },
    { scenario: 'INFO: read back game state class', toolName: 'manage_networking', arguments: { action: 'get_game_framework_info', gameModeBlueprint: GAME_MODE_OBJECT_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.gameFrameworkInfo.gameStateClass', equals: GAME_STATE_CLASS, label: 'game state class read back from CDO' }] },
    { scenario: 'CONFIG: set_player_state_class', toolName: 'manage_networking', arguments: { action: 'set_player_state_class', gameModeBlueprint: GAME_MODE_OBJECT_PATH, playerStateClass: PLAYER_STATE_CLASS }, expected: 'success', assertions: gameModePathAssertion('player state class') },
    { scenario: 'INFO: read back player state class', toolName: 'manage_networking', arguments: { action: 'get_game_framework_info', gameModeBlueprint: GAME_MODE_OBJECT_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.gameFrameworkInfo.playerStateClass', equals: PLAYER_STATE_CLASS, label: 'player state class read back from CDO' }] },
    { scenario: 'CONFIG: configure_game_rules', toolName: 'manage_networking', arguments: { action: 'configure_game_rules', gameModeBlueprint: GAME_MODE_OBJECT_PATH, bDelayedStart: true, save: true }, expected: 'success', assertions: gameModePathAssertion('game rules') },
    { scenario: 'CONFIG: configure_game_rules refuses a GameModeBase child', toolName: 'manage_networking', arguments: { action: 'configure_game_rules', gameModeBlueprint: BASE_GAME_MODE_OBJECT_PATH, bDelayedStart: true }, expected: 'error|NOT_SUPPORTED' },
    { scenario: 'CONFIG: set_respawn_rules refuses a GameModeBase child', toolName: 'manage_networking', arguments: { action: 'set_respawn_rules', gameModeBlueprint: BASE_GAME_MODE_OBJECT_PATH, respawnDelay: 3 }, expected: 'error|NOT_SUPPORTED' },


    { scenario: 'CONFIG: set_respawn_rules', toolName: 'manage_networking', arguments: { action: 'set_respawn_rules', gameModeBlueprint: GAME_MODE_OBJECT_PATH, respawnDelay: 9.25 }, expected: 'success', assertions: [...gameModePathAssertion('respawn rules'), { path: 'structuredContent.result.configuration.respawnDelay', equals: 9.25, label: 'respawn delay configured' }] },
    { scenario: 'CONFIG: configure_spectating', toolName: 'manage_networking', arguments: { action: 'configure_spectating', gameModeBlueprint: GAME_MODE_OBJECT_PATH, spectatorClass: SPECTATOR_CLASS, save: true }, expected: 'success', assertions: gameModePathAssertion('spectating') },
    { scenario: 'Setup: spawn a PlayerStart', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: PLAYER_START_NAME, location: { x: 0, y: 400, z: 120 } }, expected: 'success' },
    { scenario: 'CONFIG: configure_player_start teamIndex sets TeamN', toolName: 'manage_networking', arguments: { action: 'configure_player_start', playerStartName: PLAYER_START_NAME, teamIndex: 1 }, expected: 'success', assertions: [{ path: 'structuredContent.result.playerStartTag', equals: 'Team1', label: 'team tag set' }] },
    { scenario: 'CONFIG: configure_player_start explicit tag reports the previous one', toolName: 'manage_networking', arguments: { action: 'configure_player_start', playerStartName: PLAYER_START_NAME, playerStartTag: 'RedBase' }, expected: 'success', assertions: [{ path: 'structuredContent.result.playerStartTag', equals: 'RedBase', label: 'explicit tag set' }, { path: 'structuredContent.result.previousTag', equals: 'Team1', label: 'previous tag reported' }] },
    { scenario: 'CONFIG: configure_player_start refuses teamIndex 0', toolName: 'manage_networking', arguments: { action: 'configure_player_start', playerStartName: PLAYER_START_NAME, teamIndex: 0 }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'CONFIG: configure_player_start refuses an unknown PlayerStart', toolName: 'manage_networking', arguments: { action: 'configure_player_start', playerStartName: `NoSuchStart_${ts}`, playerStartTag: 'RedBase' }, expected: 'error|NOT_FOUND' },
    { scenario: 'Cleanup: delete the PlayerStart', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [PLAYER_START_NAME] }, expected: 'success|not found' },

    { scenario: 'INFO: get_game_framework_info final readback', toolName: 'manage_networking', arguments: { action: 'get_game_framework_info', gameModeBlueprint: GAME_MODE_OBJECT_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.success', equals: true, label: 'game framework info native success flag' }, { path: 'structuredContent.result.gameFrameworkInfo.gameModeClass', equals: `${GAME_MODE_OBJECT_PATH}_C`, label: 'game mode generated class read back' }, { path: 'structuredContent.result.gameFrameworkInfo.defaultPawnClass', equals: DEFAULT_PAWN_CLASS, label: 'final default pawn readback' }, { path: 'structuredContent.result.gameFrameworkInfo.playerControllerClass', equals: PLAYER_CONTROLLER_CLASS, label: 'final player controller readback' }, { path: 'structuredContent.result.gameFrameworkInfo.gameStateClass', equals: GAME_STATE_CLASS, label: 'final game state readback' }, { path: 'structuredContent.result.gameFrameworkInfo.playerStateClass', equals: PLAYER_STATE_CLASS, label: 'final player state readback' }, { path: 'structuredContent.result.gameFrameworkInfo.hudClass', equals: `${HUD_OBJECT_PATH}_C`, label: 'final HUD class readback' }] },

    // A game mode may have no default pawn: "None" (or an empty pawnClass) clears it, while a class that does not load is refused.
    { scenario: 'CONFIG: set_default_pawn_class refuses a class that does not load', toolName: 'manage_networking', arguments: { action: 'set_default_pawn_class', gameModeBlueprint: GAME_MODE_OBJECT_PATH, pawnClass: '/Script/Engine.NoSuchPawnClass' }, expected: 'error|NOT_FOUND' },
    { scenario: 'CONFIG: set_default_pawn_class None clears the default pawn', toolName: 'manage_networking', arguments: { action: 'set_default_pawn_class', gameModeBlueprint: GAME_MODE_OBJECT_PATH, pawnClass: 'None' }, expected: 'success', assertions: [...gameModePathAssertion('default pawn cleared'), { path: 'structuredContent.result.message', includes: 'DefaultPawnClass to None', label: 'the reply says the default pawn is now None' }] },
    { scenario: 'INFO: the cleared default pawn reads back as none', toolName: 'manage_networking', arguments: { action: 'get_game_framework_info', gameModeBlueprint: GAME_MODE_OBJECT_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.gameFrameworkInfo.defaultPawnClass', equals: 'None', label: 'no default pawn on the CDO, said as None' }] },
    { scenario: 'CONFIG: set_default_pawn_class with an empty pawnClass clears it too', toolName: 'manage_networking', arguments: { action: 'set_default_pawn_class', gameModeBlueprint: GAME_MODE_OBJECT_PATH, pawnClass: '' }, expected: 'success', assertions: [{ path: 'structuredContent.result.message', includes: 'DefaultPawnClass to None', label: 'an empty pawnClass is no default pawn, not a missing parameter' }] },

    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found' }
  );
}

// === INPUT ACTIONS ===
{
  /**
   * manage_networking input action integration tests
   * Covers all 10 actions with proper setup/teardown sequencing.
   */

  const TEST_FOLDER = '/Game/MCPTest/AuthoringAssets';
  const INPUT_FOLDER_ALIAS = 'Game/MCPTest';
  const ts = Date.now();
  const INPUT_ACTION = '/Game/MCPTest/Testinput_action';
  const INPUT_CONTEXT = '/Game/MCPTest/Testinput_mapping_context';
  const LEGACY_ACTION_NAME = `MCP_LegacyAction_${ts}`;
  const LEGACY_AXIS_NAME = `MCP_LegacyAxis_${ts}`;

  testCases.push(
    // === SETUP ===
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
    { scenario: 'Setup: create test blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: `BP_Test_${ts}`, savePath: TEST_FOLDER, parentClass: 'Actor' }, expected: 'success|already exists' },

    // === CREATE ===
    { scenario: 'CREATE: create_input_action', toolName: 'manage_networking', arguments: {"action": "create_input_action", "name": "Testinput_action", "path": INPUT_FOLDER_ALIAS}, expected: 'success|already exists' },
    { scenario: 'CREATE: create_input_action axis2d', toolName: 'manage_networking', arguments: { action: 'create_input_action', name: `Testmove_${ts}`, path: INPUT_FOLDER_ALIAS, valueType: 'axis2d' }, expected: 'success|already exists' },
    { scenario: 'CREATE: create_input_mapping_context', toolName: 'manage_networking', arguments: {"action": "create_input_mapping_context", "name": "Testinput_mapping_context", "path": INPUT_FOLDER_ALIAS}, expected: 'success|already exists' },
    // === ADD ===
    { scenario: 'ADD: add_mapping', toolName: 'manage_networking', arguments: { action: 'add_mapping', contextPath: INPUT_CONTEXT, actionPath: INPUT_ACTION, key: 'SpaceBar' }, expected: 'success|already exists' },
    // === ACTION ===
    { scenario: 'ACTION: map_input_action', toolName: 'manage_networking', arguments: { action: 'map_input_action', contextPath: INPUT_CONTEXT, actionPath: INPUT_ACTION, key: 'LeftMouseButton' }, expected: 'success' },
    { scenario: 'ACTION: map_input_action with a trigger and modifier', toolName: 'manage_networking', arguments: { action: 'map_input_action', contextPath: INPUT_CONTEXT, actionPath: INPUT_ACTION, key: 'RightMouseButton', triggerType: 'Released', modifierType: 'Negate' }, expected: 'success' },
    // === CONFIG ===
    { scenario: 'CONFIG: set_input_trigger', toolName: 'manage_networking', arguments: { action: 'set_input_trigger', actionPath: INPUT_ACTION, triggerType: 'Pressed' }, expected: 'success' },
    { scenario: 'CONFIG: set_input_trigger again keeps one trigger', toolName: 'manage_networking', arguments: { action: 'set_input_trigger', actionPath: INPUT_ACTION, triggerType: 'Pressed' }, expected: 'success', assertions: [{ path: 'structuredContent.result.success', equals: true, label: 'repeated set_input_trigger succeeds without stacking' }] },
    { scenario: 'CONFIG: set_input_modifier', toolName: 'manage_networking', arguments: { action: 'set_input_modifier', contextPath: INPUT_CONTEXT, actionPath: INPUT_ACTION, key: 'SpaceBar', modifierType: 'Negate' }, expected: 'success' },
    // A remap moves the mapping whole: a remove-then-add lost the Negate set on SpaceBar just above.
    { scenario: 'ACTION: map_input_action replaceKey moves a mapping to another key with its modifier', toolName: 'manage_networking', arguments: { action: 'map_input_action', contextPath: INPUT_CONTEXT, actionPath: INPUT_ACTION, key: 'E', replaceKey: 'SpaceBar' }, expected: 'success', assertions: [{ path: 'structuredContent.result.replacedKey', equals: 'SpaceBar', label: 'SpaceBar no longer fires the action' }, { path: 'structuredContent.result.modifierCount', equals: 1, label: 'the Negate on SpaceBar moved to E' }] },
    { scenario: 'ERROR: map_input_action replaceKey names a key the action is not mapped to', toolName: 'manage_networking', arguments: { action: 'map_input_action', contextPath: INPUT_CONTEXT, actionPath: INPUT_ACTION, key: 'Q', replaceKey: 'SpaceBar' }, expected: 'error|NOT_FOUND' },
    // === DELETE ===
    { scenario: 'DELETE: remove_mapping', toolName: 'manage_networking', arguments: { action: 'remove_mapping', contextPath: INPUT_CONTEXT, actionPath: INPUT_ACTION, key: 'E' }, expected: 'success|not found' },
    // === TOGGLE ===
    // A context is enabled on a running local player, so outside PIE the call is refused.
    { scenario: 'TOGGLE: enable_input_mapping outside PIE is refused', toolName: 'manage_networking', arguments: { action: 'enable_input_mapping', contextPath: INPUT_CONTEXT }, expected: 'error|PIE_NOT_RUNNING' },
    { scenario: 'PLAYBACK: start PIE for enable_input_mapping', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
    { scenario: 'TOGGLE: enable_input_mapping', toolName: 'manage_networking', arguments: { action: 'enable_input_mapping', contextPath: INPUT_CONTEXT, priority: 1 }, expected: 'success', assertions: [{ path: 'structuredContent.result.success', equals: true, label: 'context enabled on the PIE local player' }] },
    { scenario: 'PLAYBACK: stop PIE after enable_input_mapping', toolName: 'control_editor', arguments: { action: 'stop_pie' }, expected: 'success' },
    // === INFO ===
    { scenario: 'INFO: get_input_info', toolName: 'manage_networking', arguments: { action: 'get_input_info', assetPath: INPUT_CONTEXT }, expected: 'success' },
    { scenario: 'AUDIT: audit_input sweeps the test contexts for key conflicts', toolName: 'manage_networking', arguments: { action: 'audit_input', path: '/Game/MCPTest', activeSets: [[{ context: INPUT_CONTEXT, priority: 0 }]] }, expected: 'success', assertions: [{ path: 'structuredContent.result.contexts', gte: 1, label: 'the mapping contexts are read' }, { path: 'structuredContent.result.contextSets', equals: 1, label: 'the set given is judged' }] },
    { scenario: 'ERROR: audit_input with a set naming no context there', toolName: 'manage_networking', arguments: { action: 'audit_input', path: '/Game/MCPTest', activeSets: [[{ context: '/Game/MCPTest/IMC_NoSuchContext', priority: 1 }]] }, expected: 'error|INVALID_ARGUMENT' },
    { scenario: 'ADD: add_legacy_action_mapping', toolName: 'manage_networking', arguments: { action: 'add_legacy_action_mapping', actionName: LEGACY_ACTION_NAME, key: 'F', shift: true, ctrl: false, alt: false, cmd: false }, expected: 'success' },
    { scenario: 'DELETE: remove_legacy_action_mapping', toolName: 'manage_networking', arguments: { action: 'remove_legacy_action_mapping', actionName: LEGACY_ACTION_NAME, key: 'F', shift: true, ctrl: false, alt: false, cmd: false }, expected: 'success' },
    { scenario: 'ADD: add_legacy_axis_mapping', toolName: 'manage_networking', arguments: { action: 'add_legacy_axis_mapping', axisName: LEGACY_AXIS_NAME, key: 'MouseX', scale: 1 }, expected: 'success' },
    { scenario: 'DELETE: remove_legacy_axis_mapping', toolName: 'manage_networking', arguments: { action: 'remove_legacy_axis_mapping', axisName: LEGACY_AXIS_NAME, key: 'MouseX', scale: 1 }, expected: 'success' },

    // === CLEANUP ===
    { scenario: 'Cleanup: delete test blueprint', toolName: 'manage_asset', arguments: { action: 'delete', path: `${TEST_FOLDER}/BP_Test_${ts}`, force: true }, expected: 'success|not found' },
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found|DELETE_FAILED' },
  );
}

runToolTests('manage-networking', testCases, { folder: TEST_FOLDER });

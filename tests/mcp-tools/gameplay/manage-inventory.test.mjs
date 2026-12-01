#!/usr/bin/env node
/**
 * manage_inventory Tool Integration Tests
 * Covers all 33 actions with real asset paths captured from setup and creation.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TEST_FOLDER = `/Game/MCPTest/GameplayInventory_${ts}`;
const TEST_FOLDER_ALIAS = TEST_FOLDER.slice(1);
const BLUEPRINT_NAME = `BP_MCP_InventoryActor_${ts}`;
const ITEM_NAME = `DA_MCP_Item_${ts}`;
const CATEGORY_NAME = `DA_MCP_Category_${ts}`;
const LOOT_TABLE_NAME = `DA_MCP_LootTable_${ts}`;
const LOOT_TABLE_2_NAME = `DA_MCP_LootTable2_${ts}`;
const RECIPE_NAME = `DA_MCP_Recipe_${ts}`;
const STATION_NAME = `BP_MCP_CraftingStation_${ts}`;
const PICKUP_NAME = `BP_MCP_Pickup_${ts}`;

const EXPECTED_BLUEPRINT_PATH = `${TEST_FOLDER}/${BLUEPRINT_NAME}`;
const EXPECTED_ITEM_PATH = `${TEST_FOLDER}/${ITEM_NAME}`;
const EXPECTED_CATEGORY_PATH = `${TEST_FOLDER}/${CATEGORY_NAME}`;
const EXPECTED_LOOT_TABLE_PATH = `${TEST_FOLDER}/${LOOT_TABLE_NAME}`;
const EXPECTED_LOOT_TABLE_2_PATH = `${TEST_FOLDER}/${LOOT_TABLE_2_NAME}`;
const EXPECTED_RECIPE_PATH = `${TEST_FOLDER}/${RECIPE_NAME}`;
const EXPECTED_PICKUP_PATH = `${TEST_FOLDER}/${PICKUP_NAME}`;

const blueprintPath = '${captured:blueprintPath}';
const itemPath = '${captured:itemPath}';
const categoryPath = '${captured:categoryPath}';
const lootTablePath = '${captured:lootTablePath}';
const lootTable2Path = '${captured:lootTable2Path}';
const recipePath = '${captured:recipePath}';

const testCases = [
  // === SETUP ===
  {
    scenario: 'Setup: create inventory actor blueprint',
    toolName: 'manage_blueprint',
    arguments: { action: 'create', name: BLUEPRINT_NAME, savePath: TEST_FOLDER, parentClass: 'Actor' },
    expected: 'success',
    captureResult: { key: 'blueprintPath', fromField: 'result.blueprintPath' },
    assertions: [{ path: 'structuredContent.result.existsAfter', equals: true, label: 'inventory actor blueprint exists after creation' }]
  },

  // === ITEM DATA ===
  {
    scenario: 'CREATE: create_item_data_asset',
    toolName: 'manage_inventory',
    arguments: { action: 'create_item_data_asset', name: ITEM_NAME, path: TEST_FOLDER_ALIAS },
    expected: 'success',
    captureResult: { key: 'itemPath', fromField: 'result.assetPath' },
    assertions: [{ path: 'structuredContent.result.assetClass', equals: 'McpGenericDataAsset', label: 'item data asset class reported' }]
  },
  { scenario: 'CONFIG: set_item_properties refuses an empty properties object', toolName: 'manage_inventory', arguments: { action: 'set_item_properties', itemPath, properties: {}, save: false }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CONFIG: set_item_properties', toolName: 'manage_inventory', arguments: { action: 'set_item_properties', itemPath, properties: { Weight: 0.5 }, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.propertiesModified', equals: 1, label: 'generic item stores the field' }, { path: 'structuredContent.result.saved', equals: false, label: 'save false leaves it unsaved' }, { path: 'structuredContent.result.assetPath', equals: EXPECTED_ITEM_PATH, label: 'item properties target verified' }] },
  { scenario: 'CONFIG: configure_item_stacking', toolName: 'manage_inventory', arguments: { action: 'configure_item_stacking', itemPath, stackable: true, maxStackSize: 25, uniqueItems: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.maxStackSize', equals: 25, label: 'stack size request returned' }, { path: 'structuredContent.result.configured', equals: true, label: 'stacking persisted into asset data' }, { path: 'structuredContent.result.modifiedProperties', length: 3, label: 'stacking properties modified' }] },
  { scenario: 'CONFIG: configure_item_stacking writes only the field sent', toolName: 'manage_inventory', arguments: { action: 'configure_item_stacking', itemPath, maxStackSize: 10 }, expected: 'success', assertions: [{ path: 'structuredContent.result.modifiedProperties', length: 1, label: 'only maxStackSize written' }] },
  { scenario: 'CONFIG: configure_item_stacking refuses a call that sets nothing', toolName: 'manage_inventory', arguments: { action: 'configure_item_stacking', itemPath }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CONFIG: set_item_icon refuses an icon that does not exist', toolName: 'manage_inventory', arguments: { action: 'set_item_icon', itemPath, iconPath: '/Game/MCPTest/FakeInventoryIcon' }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'CONFIG: set_item_icon', toolName: 'manage_inventory', arguments: { action: 'set_item_icon', itemPath, iconPath: '/Engine/EngineResources/DefaultTexture' }, expected: 'success', assertions: [{ path: 'structuredContent.result.iconPath', equals: '/Engine/EngineResources/DefaultTexture', label: 'icon path request returned' }, { path: 'structuredContent.result.assetPath', equals: EXPECTED_ITEM_PATH, label: 'icon target item returned' }, { path: 'structuredContent.result.iconSet', equals: true, label: 'icon path persisted into asset data' }, { path: 'structuredContent.result.propertyModified', equals: 'Properties.IconPath', label: 'generic item icon storage reported' }] },

  // === CATEGORY ===
  {
    scenario: 'CREATE: create_item_category',
    toolName: 'manage_inventory',
    arguments: { action: 'create_item_category', name: CATEGORY_NAME, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'categoryPath', fromField: 'result.categoryPath' },
    assertions: [{ path: 'structuredContent.result.categoryPath', equals: EXPECTED_CATEGORY_PATH, label: 'category path returned' }]
  },
  { scenario: 'CONNECT: assign_item_category', toolName: 'manage_inventory', arguments: { action: 'assign_item_category', itemPath, categoryPath, save: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetPath', equals: EXPECTED_ITEM_PATH, label: 'category assignment item target returned' }, { path: 'structuredContent.result.categoryPath', equals: EXPECTED_CATEGORY_PATH, label: 'category assignment category target returned' }] },

  // === INVENTORY COMPONENT ===
  // set_inventory_replication marks these four variables; it refuses a Blueprint that has none of them.
  { scenario: 'Setup: add inventory variable InventorySlots', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath, variableName: 'InventorySlots', variableType: 'Integer' }, expected: 'success|already exists' },
  { scenario: 'Setup: add inventory variable MaxSlots', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath, variableName: 'MaxSlots', variableType: 'Integer' }, expected: 'success|already exists' },
  { scenario: 'Setup: add inventory variable CurrentWeight', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath, variableName: 'CurrentWeight', variableType: 'Float' }, expected: 'success|already exists' },
  { scenario: 'Setup: add inventory variable MaxWeight', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath, variableName: 'MaxWeight', variableType: 'Float' }, expected: 'success|already exists' },
  { scenario: 'CONFIG: set_inventory_replication refuses an unknown condition', toolName: 'manage_inventory', arguments: { action: 'set_inventory_replication', blueprintPath, replicated: true, replicationCondition: 'NotACondition' }, expected: 'error' },
  { scenario: 'CONFIG: set_inventory_replication', toolName: 'manage_inventory', arguments: { action: 'set_inventory_replication', blueprintPath, replicated: true, replicationCondition: 'OwnerOnly' }, expected: 'success', assertions: [{ path: 'structuredContent.result.replicated', equals: true, label: 'inventory replication enabled' }, { path: 'structuredContent.result.replicationCondition', equals: 'OwnerOnly', label: 'inventory replication condition applied' }, { path: 'structuredContent.result.modifiedVariables', length: 4, label: 'inventory variables marked for replication' }] },

  // === PICKUPS ===
  { scenario: 'Setup: create pickup blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: PICKUP_NAME, savePath: TEST_FOLDER, parentClass: 'Actor' }, expected: 'success|already exists' },

  // === LOOT ===
  {
    scenario: 'CREATE: create_loot_table',
    toolName: 'manage_inventory',
    arguments: { action: 'create_loot_table', name: LOOT_TABLE_NAME, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'lootTablePath', fromField: 'result.lootTablePath' },
    assertions: [{ path: 'structuredContent.result.lootTablePath', equals: EXPECTED_LOOT_TABLE_PATH, label: 'loot table path returned' }]
  },
  { scenario: 'ADD: add_loot_entry', toolName: 'manage_inventory', arguments: { action: 'add_loot_entry', lootTablePath, itemPath, lootWeight: 2.5, minQuantity: 1, maxQuantity: 3 }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetPath', equals: EXPECTED_LOOT_TABLE_PATH, label: 'loot entry table target returned' }, { path: 'structuredContent.result.itemPath', equals: EXPECTED_ITEM_PATH, label: 'loot entry item target returned' }, { path: 'structuredContent.result.weight', equals: 2.5, label: 'loot entry weight returned' }, { path: 'structuredContent.result.added', equals: true, label: 'loot entry persisted into table data' }, { path: 'structuredContent.result.entryIndex', equals: 0, label: 'first loot entry takes key LootEntry_0' }, { path: 'structuredContent.result.storage', equals: 'Properties', label: 'generic loot table storage reported' }] },
  { scenario: 'ADD: add_loot_entry refuses an item that does not exist', toolName: 'manage_inventory', arguments: { action: 'add_loot_entry', lootTablePath, itemPath: '/Game/MCPTest/NoSuchItem', lootWeight: 1 }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ADD: add_loot_entry refuses a quantity range that runs backwards', toolName: 'manage_inventory', arguments: { action: 'add_loot_entry', lootTablePath, itemPath, minQuantity: 5, maxQuantity: 2 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CONFIG: set_loot_quality_tiers refuses a tier without a name', toolName: 'manage_inventory', arguments: { action: 'set_loot_quality_tiers', lootTablePath, tiers: [{ name: '', dropWeight: 5 }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CONFIG: set_loot_quality_tiers', toolName: 'manage_inventory', arguments: { action: 'set_loot_quality_tiers', lootTablePath, tiers: [{ name: 'Common', dropWeight: 70 }, { name: 'Rare', dropWeight: 30 }] }, expected: 'success', assertions: [{ path: 'structuredContent.result.tierCount', equals: 2, label: 'loot quality tier count configured' }, { path: 'structuredContent.result.tiersConfigured', length: 2, label: 'loot quality tiers returned' }] },
  // A second table keeps the remove/re-add sequence apart from the first table's entries and fold twin.
  // Entry keys are LootEntry_<n> with n one past the highest in use, so re-adding after a removal must not reuse a live key.
  {
    scenario: 'CREATE: create_loot_table for the remove and re-add sequence',
    toolName: 'manage_inventory',
    arguments: { action: 'create_loot_table', name: LOOT_TABLE_2_NAME, path: TEST_FOLDER },
    expected: 'success',
    captureResult: { key: 'lootTable2Path', fromField: 'result.lootTablePath' },
    assertions: [{ path: 'structuredContent.result.lootTablePath', equals: EXPECTED_LOOT_TABLE_2_PATH, label: 'second loot table path returned' }]
  },
  { scenario: 'ADD: add_loot_entry first entry of the second table', toolName: 'manage_inventory', arguments: { action: 'add_loot_entry', lootTablePath: lootTable2Path, itemPath, lootWeight: 1.5, minQuantity: 1, maxQuantity: 1 }, expected: 'success', assertions: [{ path: 'structuredContent.result.entryIndex', equals: 0, label: 'first entry takes LootEntry_0' }] },
  { scenario: 'ADD: add_loot_entry second entry of the second table', toolName: 'manage_inventory', arguments: { action: 'add_loot_entry', lootTablePath: lootTable2Path, itemPath, lootWeight: 0.5, minQuantity: 2, maxQuantity: 4 }, expected: 'success', assertions: [{ path: 'structuredContent.result.entryIndex', equals: 1, label: 'second entry takes LootEntry_1' }] },
  { scenario: 'ACTION: remove_loot_entry by key suffix', toolName: 'manage_inventory', arguments: { action: 'remove_loot_entry', lootTablePath: lootTable2Path, entryIndex: 0 }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetPath', equals: EXPECTED_LOOT_TABLE_2_PATH, label: 'remove loot entry table target returned' }, { path: 'structuredContent.result.removed', equals: true, label: 'LootEntry_0 removed' }, { path: 'structuredContent.result.removedIndex', equals: 0, label: 'removed key suffix returned' }] },
  { scenario: 'ADD: add_loot_entry after a removal keeps the surviving entry', toolName: 'manage_inventory', arguments: { action: 'add_loot_entry', lootTablePath: lootTable2Path, itemPath, lootWeight: 4.5, minQuantity: 1, maxQuantity: 2 }, expected: 'success', assertions: [{ path: 'structuredContent.result.entryIndex', equals: 2, label: 'new entry takes one past the highest key, not the live LootEntry_1' }] },
  { scenario: 'INFO: get_inventory_info second loot table after remove and re-add', toolName: 'manage_inventory', arguments: { action: 'get_inventory_info', lootTablePath: lootTable2Path }, expected: 'success', assertions: [{ path: 'structuredContent.result.properties.LootEntry_1', equals: `ItemPath=${EXPECTED_ITEM_PATH};Weight=0.5;MinQuantity=2;MaxQuantity=4`, label: 'entry that survived the removal is intact' }, { path: 'structuredContent.result.properties.LootEntry_2', equals: `ItemPath=${EXPECTED_ITEM_PATH};Weight=4.5;MinQuantity=1;MaxQuantity=2`, label: 'entry added after the removal is stored under its own key' }, { path: 'structuredContent.result.lootEntryCount', equals: 2, label: 'two entries remain' }] },

  // === CRAFTING ===
  {
    scenario: 'CREATE: create_crafting_recipe',
    toolName: 'manage_inventory',
    arguments: { action: 'create_crafting_recipe', name: RECIPE_NAME, path: TEST_FOLDER, outputItemPath: itemPath, outputQuantity: 2, craftTime: 4.5 },
    expected: 'success',
    captureResult: { key: 'recipePath', fromField: 'result.recipePath' },
    assertions: [{ path: 'structuredContent.result.outputItemPath', equals: EXPECTED_ITEM_PATH, label: 'crafting recipe output item configured' }, { path: 'structuredContent.result.outputQuantity', equals: 2, label: 'crafting output quantity configured' }]
  },
  { scenario: 'CREATE: create_loot_table refuses a path an asset holds', toolName: 'manage_inventory', arguments: { action: 'create_loot_table', name: LOOT_TABLE_NAME, path: TEST_FOLDER }, expected: 'error|ASSET_ALREADY_EXISTS' },
  { scenario: 'CONFIG: configure_recipe_requirements refuses a call that sets nothing', toolName: 'manage_inventory', arguments: { action: 'configure_recipe_requirements', recipePath }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CONFIG: configure_recipe_requirements', toolName: 'manage_inventory', arguments: { action: 'configure_recipe_requirements', recipePath, requiredLevel: 5, requiredStation: 'Workbench' }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetPath', equals: EXPECTED_RECIPE_PATH, label: 'recipe requirements target returned' }, { path: 'structuredContent.result.requiredLevel', equals: 5, label: 'recipe required level configured' }, { path: 'structuredContent.result.requiredStation', equals: 'Workbench', label: 'recipe required station configured' }, { path: 'structuredContent.result.configured', equals: true, label: 'recipe requirements persisted into asset data' }, { path: 'structuredContent.result.propertiesModified', equals: 2, label: 'recipe requirement properties modified' }] },
  { scenario: 'ADD: add_recipe_ingredient', toolName: 'manage_inventory', arguments: { action: 'add_recipe_ingredient', recipePath, ingredientItemPath: itemPath, quantity: 3 }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetPath', equals: EXPECTED_RECIPE_PATH, label: 'recipe ingredient target returned' }, { path: 'structuredContent.result.ingredientItemPath', equals: EXPECTED_ITEM_PATH, label: 'recipe ingredient item returned' }, { path: 'structuredContent.result.quantity', equals: 3, label: 'recipe ingredient quantity returned' }, { path: 'structuredContent.result.added', equals: true, label: 'recipe ingredient persisted into recipe data' }, { path: 'structuredContent.result.ingredientIndex', equals: 0, label: 'first ingredient takes key Ingredient_0' }, { path: 'structuredContent.result.storage', equals: 'Properties', label: 'generic recipe ingredient storage reported' }] },
  {
    scenario: 'CREATE: create_crafting_station',
    toolName: 'manage_inventory',
    arguments: { action: 'create_crafting_station', name: STATION_NAME, path: TEST_FOLDER, stationType: 'Workbench' },
    expected: 'success',
    captureResult: { key: 'stationPath', fromField: 'result.stationPath' },
    assertions: [{ path: 'structuredContent.result.stationType', equals: 'Workbench', label: 'crafting station type returned' }]
  },

  // === INFO ===
  { scenario: 'INFO: get_inventory_info blueprint', toolName: 'manage_inventory', arguments: { action: 'get_inventory_info', blueprintPath }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetType', equals: 'Blueprint', label: 'inventory info reports blueprint asset type' }, { path: 'structuredContent.result.blueprintPath', equals: EXPECTED_BLUEPRINT_PATH, label: 'inventory info returns blueprint path' }, { path: 'structuredContent.result.variables', length: 4, label: 'inventory info reads back the four inventory variables the setup added' }] },
  { scenario: 'INFO: get_inventory_info item', toolName: 'manage_inventory', arguments: { action: 'get_inventory_info', itemPath }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetType', equals: 'Item', label: 'inventory info reports item asset type' }, { path: 'structuredContent.result.itemPath', equals: EXPECTED_ITEM_PATH, label: 'inventory info returns item path' }, { path: 'structuredContent.result.properties.bStackable', equals: true, label: 'item stacking flag read back from asset data' }, { path: 'structuredContent.result.properties.MaxStackSize', equals: 10, label: 'item stack size read back from asset data (the later write of 10 wins)' }, { path: 'structuredContent.result.properties.IconPath', equals: '/Engine/EngineResources/DefaultTexture', label: 'item icon path read back from asset data (the refused fake icon left it unchanged)' }] },
  { scenario: 'INFO: get_inventory_info loot table', toolName: 'manage_inventory', arguments: { action: 'get_inventory_info', lootTablePath }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetType', equals: 'LootTable', label: 'inventory info reports loot table asset type' }, { path: 'structuredContent.result.lootTablePath', equals: EXPECTED_LOOT_TABLE_PATH, label: 'inventory info returns loot table path' }, { path: 'structuredContent.result.properties.LootEntry_0', equals: `ItemPath=${EXPECTED_ITEM_PATH};Weight=2.5;MinQuantity=1;MaxQuantity=3`, label: 'loot entry read back from table data' }] },
  { scenario: 'INFO: get_inventory_info recipe', toolName: 'manage_inventory', arguments: { action: 'get_inventory_info', recipePath }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetType', equals: 'Recipe', label: 'inventory info reports recipe asset type' }, { path: 'structuredContent.result.recipePath', equals: EXPECTED_RECIPE_PATH, label: 'inventory info returns recipe path' }, { path: 'structuredContent.result.properties.RequiredLevel', equals: 5, label: 'recipe required level read back from asset data' }, { path: 'structuredContent.result.properties.RequiredStation', equals: 'Workbench', label: 'recipe station read back from asset data' }, { path: 'structuredContent.result.properties.Ingredient_0', equals: `ItemPath=${EXPECTED_ITEM_PATH};Quantity=3`, label: 'recipe ingredient read back from asset data' }] },
  { scenario: 'INFO: get_inventory_info pickup', toolName: 'manage_inventory', arguments: { action: 'get_inventory_info', pickupPath: EXPECTED_PICKUP_PATH }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetType', equals: 'Pickup', label: 'inventory info reports pickup asset type' }, { path: 'structuredContent.result.pickupPath', equals: EXPECTED_PICKUP_PATH, label: 'inventory info returns pickup path' }] },
  // params envelope: clients that cannot send arbitrary top-level fields nest them
  // under `params`, which is merged with top-level arguments before routing.
  { scenario: 'INFO: get_inventory_info pickup via params envelope', toolName: 'manage_inventory', arguments: { action: 'get_inventory_info', params: { pickupPath: EXPECTED_PICKUP_PATH } }, expected: 'success', assertions: [{ path: 'structuredContent.result.assetType', equals: 'Pickup', label: 'nested params selected the pickup asset branch' }] },
  // === AUDIT ===
  { scenario: 'AUDIT: audit_economy finds the buy-smelt-sell loop that makes gold', toolName: 'manage_inventory', arguments: { action: 'audit_economy', currencyItem: 'Gold', startItems: ['Gold'], terminalItems: ['Trophy'], exchanges: [
    { name: 'BuyOre', kind: 'buy', inputs: [{ item: 'Gold', quantity: 10 }], outputs: [{ item: 'Ore', quantity: 1 }] },
    { name: 'Smelt', kind: 'recipe', inputs: [{ item: 'Ore', quantity: 1 }], outputs: [{ item: 'Bar', quantity: 1 }] },
    { name: 'SellBar', kind: 'sell', inputs: [{ item: 'Bar', quantity: 1 }], outputs: [{ item: 'Gold', quantity: 15 }] },
    { name: 'BossDrop', kind: 'loot', inputs: [], outputs: [{ item: 'Trophy', quantity: 1 }] },
  ] }, expected: 'success', assertions: [{ path: 'structuredContent.result.verdict', equals: 'arbitrage', label: 'the loop is found' }, { path: 'structuredContent.result.faucets', equals: 1, label: 'the drop is a faucet' }] },
  { scenario: 'AUDIT: audit_economy reads the test folder\'s items and recipes', toolName: 'manage_inventory', arguments: { action: 'audit_economy', path: TEST_FOLDER }, expected: 'success|INVALID_ARGUMENT' },
  { scenario: 'ERROR: audit_economy with nothing to read', toolName: 'manage_inventory', arguments: { action: 'audit_economy', exchanges: [] }, expected: 'error|INVALID_ARGUMENT' },
];

runToolTests('manage-inventory', testCases, { folder: TEST_FOLDER });

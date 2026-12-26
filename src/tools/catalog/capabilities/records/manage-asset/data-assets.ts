// Data asset records: a data asset made of any class that derives from UDataAsset (an engine, plugin or project class,
// or a Blueprint data asset class), as the Content Browser's Data Asset entry makes it (native
// Domains/AssetWorkflow/DataAssets). Its fields are set from JSON at creation, or later with inspect.set_property.

import type { CapabilityRecordSource } from '../../model.js';
import { arr, bool, ex, LOW, NON_IDEMPOTENT, r, str, WRITE_POLICY } from './builder.js';
import { schema } from '../shared/record-presets.js';

export const DATA_ASSET_RECORDS: readonly CapabilityRecordSource[] = [
  r('create_data_asset', 'asset', 'Make a data asset at assetPath of dataAssetClass, any class that derives from DataAsset (an engine or plugin class such as /Script/Engine.NetworkPhysicsSettingsDataAsset, a project class, or a Blueprint data asset class ending in _C), with its properties set by name from JSON (structs as objects, arrays as arrays, object and soft references as asset paths, enums by name) or the class defaults, and save it; the reply reads every editable property back. A Primary Asset Label made this way puts content in a chunk and sets its cook rule. The properties are checked on a scratch object first. Nothing is made on a refusal: INVALID_ARGUMENT (not a /Game asset path), CLASS_NOT_FOUND, NOT_A_DATA_ASSET_CLASS (not a DataAsset class, or abstract or deprecated), ASSET_EXISTS, PACKAGE_ERROR, INVALID_ARGUMENT for a property that is unknown, read-only or does not take its value; SAVE_FAILED when made but not saved.',
    schema({
      assetPath: str('The new asset (/Game/Data/DA_VehicleNetSettings).'),
      dataAssetClass: str('The class: a class path (/Script/Engine.NetworkPhysicsSettingsDataAsset), a class name, or a Blueprint class (/Game/Data/BP_MyData.BP_MyData_C).'),
      properties: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Editable properties by name to values, e.g. a Primary Asset Label: {"Rules": {"Priority": 1, "ChunkId": 2, "CookRule": "AlwaysCook"}, "bLabelAssetsInMyDirectory": true}. Optional.' },
    }, ['assetPath', 'dataAssetClass']),
    schema({
      success: bool('Operation succeeded.'),
      assetPath: str('The package made.'),
      objectPath: str('The asset object, for inspect.set_property and for properties that point at it.'),
      dataAssetClass: str('Its class path.'),
      set: arr('The properties written.'),
      properties: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Every editable property, read back from the saved asset.' },
      saved: bool('Saved to disk.'),
    }, ['success']),
    NON_IDEMPOTENT, WRITE_POLICY, LOW,
    { topics: ['create data asset', 'new data asset', 'make a data asset', 'primary data asset', 'settings data asset', 'primary asset label', 'chunk id', 'assign to chunk', 'cook rule', 'pak chunk'],
      whenToUse: ['A game or engine feature reads its settings from a data asset of a given class, and one must be made.', 'Content must be put in a chunk (pak) or given a cook rule: create a Primary Asset Label in its folder.'],
      whenNotToUse: ['A data table is made (use datatable.edit_data_table with edit create).', 'An inventory item is made (use manage_inventory).'],
      examples: [ex('Network physics settings for one vehicle', { assetPath: '/Game/Net/DA_CarNet', dataAssetClass: '/Script/Engine.NetworkPhysicsSettingsDataAsset' },
        { success: true, assetPath: '/Game/Net/DA_CarNet', objectPath: '/Game/Net/DA_CarNet.DA_CarNet', dataAssetClass: '/Script/Engine.NetworkPhysicsSettingsDataAsset', saved: true })] }
  ),
];

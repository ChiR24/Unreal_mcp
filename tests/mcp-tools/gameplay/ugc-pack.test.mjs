#!/usr/bin/env node
/**
 * UGC packs: a new content plugin is checked as a mod pack (empty, with the package_project arguments of its DLC cook); make_ugc_pack copies a game
 * Blueprint and the parent it hard-references into it, the copy's parent is the pack's copy, and the pack is ok;
 * a Niagara system in the pack needs Niagara listed (make_ugc_pack lists it); editor-only content in the pack and a
 * game Blueprint built on the pack are found; a copy without its dependencies keeps the game parent; a copy into a taken place and assets outside the game are refused.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const PACK = `UgcPack${ts}`;
const GAME = `/Game/UgcTest_${ts}`;
const IN_PACK = `/${PACK}/UgcTest_${ts}`;
const R = 'structuredContent.result';
const verify = (scenario, assertions) => ({ scenario, toolName: 'system_control', arguments: { action: 'verify_ugc_pack', pluginName: PACK }, expected: 'success', assertions });
const bp = (scenario, name, savePath, parentClass) => ({ scenario, toolName: 'manage_blueprint', arguments: { action: 'create_blueprint', name, savePath, parentClass }, expected: 'success' });

const testCases = [
  { scenario: 'Setup: the pack plugin', toolName: 'system_control', arguments: { action: 'create_plugin', pluginName: PACK }, expected: 'success' },
  bp('Setup: a game Blueprint', 'BP_Base', GAME, 'Actor'),
  bp('Setup: a game Blueprint built on it', 'BP_Child', GAME, `${GAME}/BP_Base.BP_Base_C`),
  verify('VERIFY: a new pack is empty and names its DLC cook', [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.problems`, includesObject: { check: 'empty_pack' }, label: 'empty' },
    { path: `${R}.mountedContentPath`, equals: `/${PACK}/`, label: 'its root' },
    { path: `${R}.packageWith.dlcName`, equals: PACK, label: 'a DLC cook' },
    { path: `${R}.packageWith.basedOnReleaseVersion`, exists: true, label: 'on a release (the newest in Releases/, else the pack\'s version)' }]),
  { scenario: 'CREATE: the child copied into the pack with its parent', toolName: 'system_control', arguments: { action: 'make_ugc_pack', pluginName: PACK, assets: [`${GAME}/BP_Child`] }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.copied`, length: 2, label: 'child and parent' },
    { path: `${R}.copied`, includesObject: { from: `${GAME}/BP_Base`, to: `${IN_PACK}/BP_Base` }, label: 'parent at its place' },
    { path: `${R}.packages`, equals: 2, label: 'two packages' }] },
  { scenario: 'VERIFY: the copy is built on the pack\'s parent', toolName: 'manage_blueprint', arguments: { action: 'get_blueprint', blueprintPath: `${IN_PACK}/BP_Child` }, expected: 'success', assertions: [
    { path: `${R}.parentClass`, includes: `${IN_PACK}/BP_Base`, label: 'pack parent' }] },
  { scenario: 'VERIFY: the game Blueprint is left as it was', toolName: 'manage_blueprint', arguments: { action: 'get_blueprint', blueprintPath: `${GAME}/BP_Child` }, expected: 'success', assertions: [
    { path: `${R}.parentClass`, includes: `${GAME}/BP_Base`, label: 'game parent' }] },
  { scenario: 'Setup: a Niagara system in the pack', toolName: 'manage_effect', arguments: { action: 'create_niagara_system', name: 'NS_Spark', path: IN_PACK, savePath: IN_PACK, save: true }, expected: 'success' },
  verify('VERIFY: the pack uses Niagara without listing it', [
    { path: `${R}.problems`, includesObject: { check: 'undeclared_dependency' }, label: 'undeclared' },
    { path: `${R}.pluginsUsed`, includes: 'Niagara', label: 'Niagara used' }]),
  { scenario: 'FIX: make_ugc_pack lists the plugins the pack uses', toolName: 'system_control', arguments: { action: 'make_ugc_pack', pluginName: PACK }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.copied`, length: 0, label: 'nothing copied' },
    { path: `${R}.dependenciesAdded`, includes: 'Niagara', label: 'Niagara added' },
    { path: `${R}.dependencies`, includes: 'Niagara', label: 'listed' }] },
  bp('Setup: a second child of the game parent', 'BP_Child2', GAME, `${GAME}/BP_Base.BP_Base_C`),
  { scenario: 'CREATE: the second child alone, its parent left to the game', toolName: 'system_control', arguments: { action: 'make_ugc_pack', pluginName: PACK, assets: [`${GAME}/BP_Child2`], includeDependencies: false, declareDependencies: false }, expected: 'success', assertions: [
    { path: `${R}.copied`, length: 1, label: 'one copy' },
    { path: `${R}.dependenciesAdded`, length: 0, label: 'descriptor untouched' },
    { path: `${R}.verdict`, equals: 'ok', label: 'ok: a pack may use game content' }] },
  { scenario: 'VERIFY: the lone copy is built on the game parent', toolName: 'manage_blueprint', arguments: { action: 'get_blueprint', blueprintPath: `${IN_PACK}/BP_Child2` }, expected: 'success', assertions: [
    { path: `${R}.parentClass`, includes: `${GAME}/BP_Base`, label: 'game parent' }] },
  bp('Setup: an editor utility in the pack', 'BP_Tool', IN_PACK, '/Script/Blutility.EditorUtilityActor'),
  verify('VERIFY: editor-only content is found', [
    { path: `${R}.problems`, includesObject: { check: 'editor_only_content' }, label: 'editor only' }]),
  { scenario: 'Setup: the editor utility out', toolName: 'manage_asset', arguments: { action: 'delete', path: `${IN_PACK}/BP_Tool`, force: true }, expected: 'success' },
  bp('Setup: a game Blueprint built on the pack', 'BP_UsesPack', GAME, `${IN_PACK}/BP_Base.BP_Base_C`),
  verify('VERIFY: the game needing the pack is found', [
    { path: `${R}.problems`, includesObject: { check: 'game_references_pack' }, label: 'game references pack' }]),
  { scenario: 'Setup: the game Blueprint out', toolName: 'manage_asset', arguments: { action: 'delete', path: `${GAME}/BP_UsesPack`, force: true }, expected: 'success' },
  verify('VERIFY: the pack is ok again', [{ path: `${R}.verdict`, equals: 'ok', label: 'ok' }]),
  { scenario: 'ERROR: a copy into a taken place', toolName: 'system_control', arguments: { action: 'make_ugc_pack', pluginName: PACK, assets: [`${GAME}/BP_Child`] }, expected: 'error|DESTINATION_EXISTS' },
  { scenario: 'ERROR: an asset outside the game', toolName: 'system_control', arguments: { action: 'make_ugc_pack', pluginName: PACK, assets: ['/Engine/BasicShapes/Cube'] }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: an engine plugin is no pack', toolName: 'system_control', arguments: { action: 'make_ugc_pack', pluginName: 'Niagara' }, expected: 'error|PLUGIN_NOT_FOUND' },
  { scenario: 'ERROR: no such plugin', toolName: 'system_control', arguments: { action: 'verify_ugc_pack', pluginName: `NoSuch${ts}` }, expected: 'error|PLUGIN_NOT_FOUND' },
  { scenario: 'Cleanup: the game folder', toolName: 'manage_asset', arguments: { action: 'delete', path: GAME, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the pack content', toolName: 'manage_asset', arguments: { action: 'delete', path: IN_PACK, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the pack off', toolName: 'system_control', arguments: { action: 'disable_plugin', pluginName: PACK }, expected: 'success' },
];

runToolTests('ugc-pack', testCases);

// Every package a handler makes and every asset it saves goes through the checked sinks: McpCreatePackageForNewAsset
// (or McpCreatePackageOrNull) in Foundation/BridgeHelpers/Assets/McpAssetCreation.h, McpCreateAssetChecked and
// McpDuplicateAssetChecked (an asset a factory makes, or a copy) in McpAssetToolsCreate.h beside it, and
// McpSafeAssetSave in Safety/McpSafeOperationsAssetSave.h. They refuse engine content, a name the engine stops the
// editor on, and a path outside a restricted caller's prefixes. The request gate checks only the paths a request names; a default folder
// (/Game/AI, /Game/Destruction) or an asset reached through a level is held to the same rule only by these sinks, and
// domain packs in EngineWire and in eight of its satellite plugins had bypassed them with the raw engine calls.

import { readdirSync, readFileSync } from 'node:fs';
import { join, sep } from 'node:path';

import { describe, expect, it } from 'vitest';

const PLUGINS = 'plugins';

/** Block and line comments removed, so prose naming a call neither trips nor satisfies a check. */
const strip = (text: string): string => text.replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');

const walk = (dir: string): string[] =>
  readdirSync(dir, { withFileTypes: true }).flatMap((entry) => {
    if (entry.isDirectory()) return entry.name === 'Generated' || entry.name === 'ThirdParty' ? [] : walk(join(dir, entry.name));
    return /\.(?:cpp|h)$/u.test(entry.name) && !/Tests?\.cpp$/u.test(entry.name) ? [join(dir, entry.name)] : [];
  });

// EngineWire and every satellite plugin (EngineWireCloth, EngineWireGroom, ...): they all reach the sinks.
const sources = readdirSync(PLUGINS, { withFileTypes: true })
  .filter((entry) => entry.isDirectory())
  .flatMap((entry) => walk(join(PLUGINS, entry.name, 'Source')))
  .map((file) => ({ file, body: strip(readFileSync(file, 'utf8')) }));

const SINKS = [
  join('EngineWire', 'Source', 'EngineWire', 'Private', 'Safety') + sep,
  join('EngineWire', 'Source', 'EngineWire', 'Private', 'Foundation', 'BridgeHelpers', 'Assets', 'McpAssetCreation.h'),
  join('EngineWire', 'Source', 'EngineWire', 'Private', 'Foundation', 'BridgeHelpers', 'Assets', 'McpAssetToolsCreate.h'),
];
const outsideSinks = (pattern: RegExp): string[] =>
  sources.filter(({ file, body }) => pattern.test(body) && !SINKS.some((sink) => file.includes(sink))).map(({ file }) => file);

describe('handlers create and save only through the checked sinks', () => {
  it('scans the plugin sources', () => {
    expect(sources.length).toBeGreaterThan(500);
  });

  it('makes no package with the raw engine call', () => {
    expect(outsideSinks(/(?<![\w:.>])CreatePackage\s*\(/u)).toEqual([]);
  });

  it('makes and copies no asset with the AssetTools or editor scripting calls', () => {
    expect(outsideSinks(/[.>]CreateAsset\s*\(/u)).toEqual([]);
    expect(outsideSinks(/(?<![\w])DuplicateAsset\s*\(/u)).toEqual([]);
  });

  it('saves no asset with the editor scripting or loading-and-saving calls', () => {
    expect(outsideSinks(/\bSaveLoadedAsset\s*\(/u)).toEqual([]);
    expect(outsideSinks(/UEditorLoadingAndSavingUtils::SavePackages\s*\(/u)).toEqual([]);
    expect(outsideSinks(/UPackage::SavePackage\s*\(/u)).toEqual([]);
  });

  it('keeps the caller and engine-content checks in the sinks', () => {
    const save = sources.find(({ file }) => file.endsWith('McpSafeOperationsAssetSave.h'))?.body ?? '';
    expect(save).toContain('IsEngineContentPackage(PackageName)');
    expect(save).toContain('ActiveRequestPermitsPath(PackageName)');
    const create = sources.find(({ file }) => file.endsWith('McpAssetCreation.h'))?.body ?? '';
    expect(create).toContain('ActiveRequestPermitsPath(PackagePath)');
    expect(create).toContain('IsEngineContentPackage(PackagePath)');
    const tools = sources.find(({ file }) => file.endsWith('McpAssetToolsCreate.h'))?.body ?? '';
    expect(tools).toContain('McpCheckNewAssetPath(Folder / Name, OutError, OutCode)');
  });
});

/**
 * Source contracts for deletes by a path-restricted caller: a delete is no step the write barrier can undo, so a caller
 * held to paths is refused before anything is deleted when content outside them still uses what it would delete, force
 * or not, and is told of those users only as one placeholder, never by name or count.
 *
 * EngineWire.PathGate.Unreferenced proves it (and that the unreferenced report counts only the caller's own
 * referencers); these fail if a piece stops being wired: the told users no longer judged, a delete wrapper or route
 * deleting before it asks, force overriding the refusal again, or the report counting another team's referencers.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '')
    .replace(/\/\/[^\n"]*$/gmu, '');
const USED_OUTSIDE = /McpUsedOutsideCaller\(McpOutsideReferencers\(/u;

describe('a path-restricted caller never deletes what content outside its paths uses', () => {
  const referencers = code('Foundation/BridgeHelpers/Assets/McpAssetReferencers.h');
  // The three that judge for the active caller are exported from the .cpp: domain modules that tell users link them.
  const told = code('Foundation/BridgeHelpers/Assets/McpAssetReferencers.cpp');

  it('tells the users of what it would delete as the caller may be told of them', () => {
    // Every user outside the caller's paths (an actor's own file by its level's map) becomes one placeholder.
    expect(sliceBetween(told, 'bool McpReferencerOutsideCaller(', '\n}\n'))
      .toContain('!McpCapabilityPrincipal::ActiveRequestPermitsPath(McpReplyJudge::AnswersTo(');
    const tell = sliceBetween(told, 'void McpTellUsers(', '\n}\n');
    expect(tell).toMatch(/\.RemoveAll\([\s\S]*?McpReferencerOutsideCaller\(/u);
    expect(tell).toContain('McpReplyScope::Placeholder');
    expect(sliceBetween(told, 'bool McpUsedOutsideCaller(', '\n}\n')).toContain('McpReplyScope::Placeholder');
    for (const name of ['McpReferencerOutsideCaller', 'McpTellUsers', 'McpUsedOutsideCaller']) {
      expect(referencers).toMatch(new RegExp(`ENGINEWIRE_API \\w+ ${name}\\(`, 'u'));
    }
    // Both finders hand back only told users.
    expect(sliceBetween(referencers, 'inline TArray<FString> McpOutsideReferencers(', '\n}\n')).toMatch(/McpTellUsers\((\w+)\);\s*return \1;\s*$/u);
    expect(sliceBetween(referencers, 'inline TMap<FString, TArray<FString>> McpOutsideReferencersOfFolder(', '\n}\n')).toContain('McpTellUsers(');
    // A forced delete still keeps what content outside the caller's paths uses; a folder holding such an asset is kept.
    expect(sliceBetween(referencers, 'void McpKeepOutsideReferenced(', '\n}\n')).toMatch(/\w+ \? McpUsedOutsideCaller\(\w+\) : \w+\.Num\(\) > 0/u);
    const folderUsed = sliceBetween(referencers, 'inline bool McpFolderUsedOutsideCaller(', '\n}\n');
    expect(folderUsed).toMatch(/if \(!McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\) return false;/u);
    expect(folderUsed).toMatch(/McpOutsideReferencersOfFolder\([\s\S]*?McpUsedOutsideCaller\(/u);
  });

  it('refuses in the delete wrappers before anything is deleted, whatever route called them', () => {
    const asset = sliceBetween(code('Safety/McpSafeOperationsAssetDelete.h'), 'inline bool McpDeleteAssetAndFile(', '\n}\n');
    const held = asset.search(USED_OUTSIDE);
    expect(held).toBeGreaterThan(-1);
    expect(asset.slice(held, held + 400)).toMatch(/return false;/u);
    for (const deletion of ['GEditor->NewMap(', 'UEditorAssetLibrary::LoadAsset(', 'McpQuiesceBeforeBatchDelete(', 'ObjectTools::ForceDeleteObjects(']) {
      expect(held, deletion).toBeLessThan(asset.indexOf(deletion));
    }
    const folder = sliceBetween(code('Safety/McpSafeOperationsFolderDelete.h'), 'inline bool McpSafeDeleteFolder(', '\n}\n');
    const heldFolder = folder.search(/if \(McpFolderUsedOutsideCaller\(\w+, \w+\)\)\s*\{[^}]*return false;/u);
    expect(heldFolder).toBeGreaterThan(-1);
    expect(heldFolder).toBeLessThan(folder.indexOf('FolderDeleteInternal::'));
    expect(heldFolder).toBeLessThan(folder.indexOf('DeleteWorldPackagesByPath('));
  });

  it('refuses a level delete and an import cleanup replace before they change anything', () => {
    const level = sliceBetween(code('Domains/Level/Lifecycle/McpLevelDeleteCore.cpp'), 'void McpDeleteLevelPackage(', '\n}\n');
    const heldLevel = level.search(USED_OUTSIDE);
    expect(heldLevel).toBeGreaterThan(-1);
    expect(level.slice(heldLevel, heldLevel + 200)).toMatch(/return;/u);
    expect(heldLevel).toBeLessThan(level.indexOf('DeleteLevelFiles('));
    expect(level).not.toContain('RemoveStreamingReferencesForLevelDelete(');
    expect(heldLevel).toBeLessThan(level.indexOf('TryUnloadLoadedLevelPackageForDelete('));
    expect(code('Domains/Level/Lifecycle/McpLevelDelete.cpp')).toMatch(/if \(\w+\.bUsedOutsideCaller\)\s*\{[\s\S]*?McpAuthorizationCodes::PathNotPermitted\);\s*return true;/u);

    const replace = sliceBetween(code('Domains/AssetWorkflow/ImportCleanup/McpImportClean.cpp'), 'bool Replace(', '\n}\n');
    // Cleanup now preserves every referenced duplicate, not just those used outside the caller's paths.
    const heldReplace = replace.search(/if \(!McpOutsideReferencers\(\w+, \{\w+\}\)\.IsEmpty\(\)\) return false;/u);
    expect(heldReplace).toBeGreaterThan(-1);
    expect(heldReplace).toBeLessThan(replace.indexOf('McpSafeOperations::McpDeleteAssetAndFile('));
    expect(replace).not.toMatch(/ObjectTools::Force(?:ReplaceReferences|DeleteObjects)\(/u);
  });

  it('keeps, force or not, what content outside the caller uses in every delete action', () => {
    const handler = sliceBetween(code('Domains/AssetWorkflow/Operations/Delete/McpAssetDelete.cpp'), 'bool UEngineWireSubsystem::HandleDeleteAssets(', '\n}\n');
    const force = handler.match(/const bool (\w+) = GetJsonBoolField\(Payload, TEXT\("force"\), false\);/u);
    expect(force).not.toBeNull();
    const keepOutside = handler.search(new RegExp(`McpKeepOutsideReferenced\\(\\w+, [\\s\\S]*?,\\s*${force?.[1] ?? '_'}\\);`, 'u'));
    const keepFolders = handler.indexOf('McpKeepFoldersUsedOutsideCaller(');
    expect(keepOutside).toBeGreaterThan(-1);
    expect(keepFolders).toBeGreaterThan(-1);
    const firstDelete = Math.min(handler.indexOf('McpSafeOperations::McpSafeDeleteFolder('), handler.indexOf('McpSafeOperations::McpDeleteAssetAndFile('));
    expect(keepOutside).toBeLessThan(firstDelete);
    expect(keepFolders).toBeLessThan(firstDelete);

    const enumDelete = code('Domains/AssetWorkflow/Enums/McpAssetEnumLifecycle.cpp');
    expect(enumDelete).toMatch(/\w+\.Num\(\) > 0 && \(!\w+ \|\| McpUsedOutsideCaller\(\w+\)\)/u);
    const structDelete = code('Domains/AssetWorkflow/Structs/McpAssetStructsAssetOpsDelete.cpp');
    expect(structDelete).toMatch(/\(!GetJsonBoolField\(Payload, TEXT\("force"\), false\) \|\| McpUsedOutsideCaller\(\w+\)\) && \w+\.Num\(\) > 0/u);
  });

  it('counts only the referencers the caller holds in the unreferenced report', () => {
    const reports = code('Domains/AssetWorkflow/Analysis/McpAssetReports.cpp');
    const unreferenced = sliceBetween(reports, '.GetReferencers(', '});');
    expect(unreferenced).toMatch(/McpHandlerUtils::HeldPackage\(McpReplyJudge::AnswersTo\(\w+\.ToString\(\)\)\)/u);
  });
});

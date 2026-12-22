// An edit that left a Blueprint not compiling answered a plain success unless its handler looked: some thirty handlers
// compile and never read the status, and the editor's save-time validation does not look at it. The game goes on with the
// class of the last good compile, so the edit seemed to do nothing. Every reply names the Blueprint and the compiler's
// first error now, from the one place that checks what a call changed.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = 'plugins/EngineWire/Source/EngineWire/Private';
const read = (file: string): string => readFileSync(`${source}/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('a reply after an edit that leaves a Blueprint broken', () => {
  const delta = read('Core/Journal/McpValidateDelta.cpp');

  it('names the Blueprint and the first error the compiler left on a node', () => {
    expect(delta).toMatch(/if \(Blueprint\.Status != BS_Error\)\s*\{\s*return FString\(\);/u);
    expect(delta).toContain('Node->bHasCompilerMessage && Node->ErrorType <= EMessageSeverity::Error');
    expect(delta).toContain("TEXT(\"'%s' does not compile: %s.\")");
  });

  it('is judged for every changed asset, with or without the Data Validation plugin', () => {
    const add = delta.slice(delta.indexOf('void AddWarnings('));
    const judged = add.indexOf('AddBrokenBlueprints(Packages, Result);');
    expect(judged).toBeGreaterThan(add.indexOf('McpChangeJournal::AssetsChangedBy(RequestId, Packages);'));
    expect(judged).toBeLessThan(add.indexOf('if (!Validator)'));
  });

  it('says nothing twice: a reply with the compile\'s own diagnostics has said it', () => {
    expect(delta).toContain('Result->HasField(TEXT("errorCount")) ? TArray<FString>() : Packages');
    expect(read('Domains/Blueprint/Variables/McpBPRetypeReparent.cpp')).not.toContain('does not compile');
  });

  it('a removed function is compiled away before the save, not only marked', () => {
    const remove = read('Domains/Blueprint/Functions/McpBPRemoveFunction.cpp');
    expect(remove).toMatch(/EGraphRemoveFlags::Recompile\);[^;]*?McpSafeCompileBlueprint\(Blueprint\);\s*const bool bSaved = McpSafeAssetSave\(Blueprint\);/u);
  });
});

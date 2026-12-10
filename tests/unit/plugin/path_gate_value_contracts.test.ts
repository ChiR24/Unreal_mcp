/**
 * Source contracts for path confinement by what a value is, not what its key is called.
 *
 * The automation tests (Private/Tests/PathGate/) prove each piece works; these fail if a piece stops being called:
 * the game-thread value stage before every handler and script step, the reference rule in the shared rooting and
 * name lookups, and the reference guard around both property writers.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '');
const RULE = 'McpCapabilityPrincipal::ActiveRequestPermitsReference';

describe('path confinement reads values as handlers read them', () => {
  it('the value stage runs before a dispatch is admitted and before a script step runs', () => {
    const dispatch = code('Core/Requests/McpProcessRequest.cpp');
    const stage = dispatch.indexOf('McpResolvedPaths::Refusal(Payload)');
    expect(stage).toBeGreaterThan(dispatch.indexOf('CallerScope('));
    expect(stage).toBeLessThan(dispatch.indexOf('McpContracts::Admit('));
    expect(stage).toBeLessThan(dispatch.indexOf('NoteDispatchStarted('));
    const inProcess = dispatch.slice(dispatch.indexOf('UEngineWireSubsystem::RunHandlerInProcess'));
    expect(inProcess.indexOf('McpResolvedPaths::Refusal(Payload)')).toBeGreaterThan(-1);
    expect(inProcess.indexOf('McpResolvedPaths::Refusal(Payload)')).toBeLessThan(inProcess.indexOf('(*Handler)('));
  });

  it('the socket-thread scan reads export text, paths inside values and JSON keys', () => {
    const scan = code('Foundation/McpCapabilityPathScan.cpp');
    expect(scan).toContain('McpContentReference::UnwrapExportText(');
    expect(scan).toContain('McpContentReference::EmbeddedRootedPaths(');
    expect(scan).toContain('CollectString(FString(*Pair.Key), FString(), State)');
    expect(code('Foundation/McpCapabilityAuthorization.cpp')).toContain('Scan.Targets > 0');
  });

  it('rooting and the shared name lookups resolve only what the caller may reach', () => {
    expect(code('Foundation/BridgeHelpers/Security/McpProjectPaths.h')).toContain(RULE);
    expect(code('Foundation/BridgeHelpers/Blueprints/McpBPPaths.h')).toContain(RULE);
    expect(code('Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h')).toContain(RULE);
    expect(code('Foundation/BridgeHelpers/Assets/McpAssetResolve.h')).toContain(RULE);
    const classes = code('Foundation/BridgeHelpers/Reflection/McpClassResolve.h');
    for (const lookup of ['ResolveUClass', 'McpFindTypeQuiet', 'McpSameNamedAssetPaths', 'ResolveClassByName', 'McpResolveStructByName', 'McpResolveEnumByName']) {
      const body = sliceBetween(classes, `${lookup}(const`, '\n}\n');
      expect(/ActiveRequestPermitsReference|McpHeldType|McpHeldPath/u.test(body), lookup).toBe(true);
    }
    expect(code('MCP/Execute/Guidance/McpAssetNotFoundGuidance.cpp')).toContain('ActiveRequestPermitsPath');
    expect(code('Foundation/HandlerUtils/McpHandlerUtilsObjectResolution.cpp')).toContain('ActiveRequestPermitsObject(World->PersistentLevel)');
  });

  it('both property writers hold the references a write adds', () => {
    for (const file of ['Foundation/BridgeHelpers/Properties/McpPropApply.h', 'Foundation/Reflection/McpPropertyReflectionUtilities.cpp']) {
      expect(code(file), file).toContain('McpPropRefGuard::FGuard Refs(TargetContainer, Property)');
      // Held after every write, a failed one too: the engine's struct converter keeps the fields it set first.
      expect(code(file), file).toMatch(/const bool bWritten = [^;]+;\s*return Refs\.Held\(OutError\) && bWritten;/u);
    }
    // A soft path written as a struct is read as its path, not walked as the names it is stored in.
    expect(code('Foundation/BridgeHelpers/Properties/McpPropRefGuard.h')).toContain('IsChildOf(TBaseStructure<FSoftObjectPath>::Get())');
    // A reference to a redirector is judged by where its chain leads, by the same walk as a request value.
    expect(code('Foundation/BridgeHelpers/Properties/McpPropRefGuard.h')).toContain('McpRedirectChain::Follow(Package');
    expect(code('Core/Security/McpResolvedPaths.cpp')).toContain('McpRedirectChain::Follow(Package');
  });
});

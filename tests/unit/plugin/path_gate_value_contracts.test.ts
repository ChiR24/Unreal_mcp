/**
 * Source contracts for path confinement by what a value is, not what its key is called.
 *
 * The automation tests (Private/Tests/PathGate/) prove each piece works; these fail if a piece stops being called:
 * the game-thread value stage before every handler and script step, the reference rule in the shared rooting and
 * name lookups, and the reference guard around both property writers.
 */

import { readFileSync } from 'node:fs';
import { basename, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { productSources, sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    // A CRLF checkout reads as LF, so each function ends at the same '\n}\n' either way.
    .replace(/\r\n?/gu, '\n')
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '');
const RULE = 'McpCapabilityPrincipal::ActiveRequestPermitsReference';

// Where, in Body, a refusal from the value stage ends the function: the result is tested, sent as the error with the
// stage's code, and returned on. The end of that block, so what follows it is shown to come only after a pass.
const refusalReturns = (body: string): number => {
  const tested = /const FString (\w+) = McpResolvedPaths::Refusal\(Payload\);\s*if \(!\1\.IsEmpty\(\)\) \{([^{}]*)\}/u.exec(body);
  expect(tested, 'the stage result decides the branch').not.toBeNull();
  if (!tested) {
    return -1;
  }
  const [whole, name, block] = tested;
  expect(block).toMatch(new RegExp(`SendAutomationError\\([^;]*\\b${name}\\b[^;]*McpResolvedPaths::RefusalCode\\(\\)`, 'u'));
  expect(block).toMatch(/\breturn\b/u);
  return tested.index + whole.length;
};

describe('path confinement reads values as handlers read them', () => {
  it('the value stage runs before a dispatch is admitted and before a script step runs, and a refusal ends it', () => {
    const dispatch = code('Core/Requests/McpProcessRequest.cpp');
    const handlerAt = dispatch.indexOf('UEngineWireSubsystem::RunHandlerInProcess');
    const direct = dispatch.slice(0, handlerAt);
    const stage = direct.indexOf('McpResolvedPaths::Refusal(Payload)');
    expect(stage).toBeGreaterThan(direct.indexOf('CallerScope('));
    const passed = refusalReturns(direct);
    expect(passed).toBeLessThan(direct.indexOf('McpContracts::Admit('));
    expect(passed).toBeLessThan(direct.indexOf('NoteDispatchStarted('));
    const inProcess = dispatch.slice(handlerAt);
    expect(refusalReturns(inProcess)).toBeLessThan(inProcess.indexOf('(*Handler)('));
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
    // The rooting every handler shares holds a relative value by the prefixes alone, whatever exists there.
    const rooting = sliceBetween(code('Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h'), 'inline FString McpRootedContentPath(', '\n}\n');
    expect(rooting).toContain(RULE);
    expect(rooting).not.toMatch(/DoesPackageExist|PathExists|McpAssetExists/u);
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
      // Held after every write, a failed one too: the engine's struct converter keeps the fields it set first. Then they are
      // put back.
      expect(code(file), file).toMatch(/const bool bWritten = [^;]+;\s*return Before\.Settle\(Refs\.Held\(OutError\) && bWritten\);/u);
    }
    // A soft path written as a struct is read as its path, not walked as the names it is stored in.
    expect(code('Foundation/BridgeHelpers/Properties/McpPropRefGuard.h')).toContain('IsChildOf(TBaseStructure<FSoftObjectPath>::Get())');
    // A reference to a redirector is judged by where its chain leads, by the same walk as a request value.
    expect(code('Foundation/BridgeHelpers/Properties/McpPropRefGuard.h')).toContain('McpRedirectChain::Follow(Package');
    expect(code('Core/Security/McpResolvedPaths.cpp')).toContain('McpRedirectChain::Follow(Package');
    // Nor does the stage turn on what exists outside the caller's paths: no reply is a test of it.
    expect(code('Core/Security/McpResolvedPaths.cpp')).not.toMatch(/DoesPackageExist|PathExists|DirectoryExists/u);
    // A package on disk the registry has not read is read before it is judged, never taken for the end of a chain.
    const chain = code('Foundation/BridgeHelpers/Security/McpRedirectChain.cpp');
    expect(chain).toMatch(/DoesPackageExist\(Package, &Filename\)[\s\S]*ScanFilesSynchronous\(\{Filename\}/u);
    expect(chain).toContain('EVerdict::Unread');
    // A reference is counted per slot: a second slot taking one the value already held is judged as new.
    const guard = code('Foundation/BridgeHelpers/Properties/McpPropRefGuard.h');
    expect(guard).toContain('++Ref.Slots;');
    expect(guard).toMatch(/Had && Had->Slots >= Each\.Value\.Slots/u);
  });

  it('text a request sends for a property goes through those writers, or under their guard', () => {
    // The engine's import finds an object by its bare name wherever it lies and leaves a struct half written. These may use it.
    const may: Record<string, string> = {
      'McpVersionCompatibility.h': 'names it for every engine',
      'McpPropImportText.h': 'the writers themselves',
      'McpGraphIrMaterialApply.cpp': 'under the guard',
      'McpPCGGraphIr.cpp': 'under the guard',
      'McpEditorPreferences.cpp': 'a setting no caller held to paths may write',
      'McpUiProjectSettings.cpp': 'a setting no caller held to paths may write',
      'EngineWireSettings.cpp': 'its own settings, read from its own file',
      'McpAIPerceptionTeam.cpp': 'a team number',
      'McpAssetStructsInstanced.cpp': 'a struct type with nothing in it',
      'McpTwinSnapshot.cpp': 'what it exported before',
      'McpSafeOperationsEnumUndo.h': 'what it exported before',
      'McpSCSPropagate.h': 'the template\'s own value, onto its placed copies',
      'McpTacticsProps.h': 'text the handler wrote',
      'McpAssetMeshExport.cpp': 'text the handler wrote',
      'McpPlacementGraph.cpp': 'text the handler wrote',
      'McpClothDataflowBuild.cpp': 'text the handler wrote',
      'McpMutableGraph.cpp': 'text the handler wrote, its asset paths judged at the gate',
      'McpSaveSystemAudit.cpp': 'a scratch value',
      'McpSaveSystemSample.cpp': 'a scratch value',
    };
    const text = (file: string): string => readFileSync(`plugins/${file}`, 'utf8').replace(/\/\/.*$/gmu, '');
    const raw = productSources().filter((file) => /MCP_PROPERTY_IMPORT_TEXT(?:_TO)?\(|\bImportText(?:_Direct|_InContainer)?\(/u.test(text(file)));
    expect(raw.map((file) => basename(file)).sort()).toEqual(Object.keys(may).sort());
    for (const file of raw.filter((each) => may[basename(each)] === 'under the guard')) {
      expect(text(file), file).toMatch(/McpPropRefGuard::FGuard Refs\(\w+, Property\)[\s\S]*Refs\.Held\(Result\.Error\)/u);
    }
  });

  it('the value stage reads a whole value as a file on disk before cutting it into pieces', () => {
    const stage = code('Core/Security/McpResolvedPaths.cpp');
    const read = sliceBetween(stage, 'FString CheckString(', '\n}\n');
    expect(read.indexOf('CheckFilePath(Value, Key)')).toBeGreaterThan(-1);
    expect(read.indexOf('CheckFilePath(Value, Key)')).toBeLessThan(read.indexOf('EmbeddedRootedPaths('));
    expect(read).toContain('CheckFilePath(Piece, Key)');
    // A file whose name makes no package is judged by the content folder it sits in.
    expect(sliceBetween(stage, 'FString CheckFile(', '\n}\n')).toMatch(/IsValidPath\(Path\)[\s\S]*ActiveRequestPermitsPath\(Path\)/u);
  });

  it('the value stage judges a relative content path as a reference, a full path or a file by the prefixes', () => {
    const stage = code('Core/Security/McpResolvedPaths.cpp');
    expect(sliceBetween(stage, 'FString CheckPackage(', '\n}\n')).toContain('ActiveRequestPermitsPath');
    expect(sliceBetween(stage, 'FString CheckReference(', '\n}\n')).toContain('ActiveRequestPermitsReference');
    expect(sliceBetween(stage, 'FString CheckRelative(', '\n}\n')).toContain('CheckReference(Piece, Key, Package)');
    expect(sliceBetween(stage, 'FString CheckFile(', '\n}\n')).not.toContain('CheckReference(');
    expect(sliceBetween(stage, 'FString CheckString(', '\n}\n')).not.toContain('CheckReference(');
  });
});

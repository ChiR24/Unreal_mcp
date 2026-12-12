/**
 * Source contracts for the numbers a path-restricted caller is told: a number names no content the reply judge can
 * read, so a count beside a list that lost entries is recomputed or withheld where the reply is confined, the
 * confinement warning counts nothing, and a count or total a handler makes of the project is held where it is made, by
 * enumerating only what the caller may see (McpHandlerUtils::GetHeldAssets / GetHeldSubPaths).
 *
 * EngineWire.PathGate.ReplyCounts proves the judgment and the held listings and audit; these fail if a piece stops
 * being wired: a listing or audit enumerating the registry around the held helper, the audit engine shared by callers
 * again, a cursor's folder adopted unjudged, or a number back in the warning.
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

describe('a path-restricted caller is told no number about content outside its paths', () => {
  it('recounts or withholds a count beside a list the judge cut', () => {
    const judge = code('Core/Security/McpReplyJudge.cpp');
    const object = sliceBetween(judge, 'FOut FJudge::Object(', '\n}\n');
    expect(object).toContain('Cuts.Add({Key, Field.Value->AsArray().Num(), Entry.Value->AsArray().Num()});');
    expect(object).toMatch(/if \(Cuts\.Num\(\) > 0\)\s*\{\s*Recount\(Rebuilt, Cuts\);/u);
    const counts = code('Core/Security/McpReplyCounts.cpp');
    expect(counts).toMatch(/if \(At >= 0 && Field\.Value->AsNumber\(\) == Cuts\[At\]\.Was\)/u);
    expect(counts).toMatch(/else if \(At != INDEX_NONE\)\s*\{\s*Withheld\.Add\(Key\);/u);
    // count or totalCount names the one cut list only when no other list beside it is as long.
    const counted = sliceBetween(counts, 'int32 CountedList(', '\n}\n');
    expect(counted).toMatch(/if \(Cuts\.Num\(\) != 1\)\s*\{\s*return CountsSeveral;/u);
    expect(counted).toMatch(/!= Cuts\[0\]\.Key &&[\s\S]*?AsArray\(\)\.Num\(\) == Value\)\s*\{\s*return CountsSeveral;/u);
  });

  it('drops a list entry emptied by what it lost, and decides an entry by its identifying path', () => {
    const judge = code('Core/Security/McpReplyJudge.cpp');
    expect(judge).toMatch(/IdentityKeys\[\] = \{TEXT\("path"\), TEXT\("objectPath"\), TEXT\("package"\), TEXT\("packagePath"\),\s*TEXT\("assetPath"\), TEXT\("levelPath"\), TEXT\("actorPath"\)\};/u);
    expect(judge).toContain('if (bOutside || (Each.IsValid() && !Entry.Value.IsValid()) || Emptied(Each, Entry.Value))');
    const owns = sliceBetween(judge, 'bool FJudge::Owns(', '\n}\n');
    expect(owns).toContain('return Reach == ReachInside;');
    expect(owns).toContain('McpCapabilityPrincipal::ActiveRequestPermitsReference(Owner)');
  });

  it('says a reply was held without counting what it left out', () => {
    const scope = code('Core/Security/McpReplyScope.cpp');
    const warning = sliceBetween(scope, 'McpHandlerUtils::AppendWarning(Result, FString::Printf(', ';');
    expect(warning).toContain('held to the paths this caller may use');
    expect(warning).not.toMatch(/%d/u);
    expect(warning).not.toMatch(/Out\.(?:Omitted|Replaced)/u);
  });

  it('enumerates the registry for a restricted caller through the held helper only', () => {
    const held = code('Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.cpp');
    expect(held).toMatch(/return McpCapabilityPrincipal::ActiveRequestPermitsReference\(Package\);/u);
    expect(held).toMatch(/Registry\.GetAssets\(Filter, OutAssets\);\s*if \(McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\)\s*\{\s*OutAssets\.RemoveAll/u);
    expect(held).toMatch(/Registry\.GetSubPaths\(Path, OutPaths, bRecurse\);\s*if \(McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\)\s*\{\s*OutPaths\.RemoveAll/u);

    // The handlers whose replies count or total the project: list_levels, asset.list and audit_project's facts.
    const levels = code('Domains/Level/Lifecycle/McpLevelList.cpp');
    expect(levels).toContain('McpHandlerUtils::GetHeldAssets(AssetRegistry, MapFilter, MapAssets);');
    expect(levels).not.toMatch(/AssetRegistry\.GetAssets(?:ByClass)?\(/u);
    const listing = code('Domains/AssetWorkflow/Operations/McpAssetListing.cpp');
    expect(listing).toContain('McpHandlerUtils::GetHeldAssets(AssetRegistry, Filter, AssetList);');
    expect(listing).toContain('McpHandlerUtils::GetHeldSubPaths(AssetRegistry, PathFilter, SubPathList,');
    expect(listing).not.toMatch(/AssetRegistry\.Get(?:Assets|SubPaths)\(/u);
    const facts = code('Domains/AssetWorkflow/Audit/McpAssetAuditFacts.cpp');
    expect(sliceBetween(facts, 'TSet<FName> ExportedPackages(', '\n}\n')).toContain('McpHandlerUtils::GetHeldAssets(Registry, Filter, Assets);');
    expect(sliceBetween(facts, 'bool UnderExportedRoots(', '\n}\n')).toMatch(/if \(!McpHandlerUtils::HeldPackage\(Package\)\)\s*\{\s*return false;/u);
    expect(sliceBetween(facts, 'void ConfigFacts(', '\n}\n')).toContain('if (McpHandlerUtils::HeldPackage(Named.Key))');
    // A level's facts name only the open world's actors the caller may reach.
    expect(sliceBetween(facts, 'void LevelFacts(', '\n}\n')).toMatch(/if \(!McpCapabilityPrincipal::ActiveRequestPermitsObject\(\*It\)\) continue;/u);
    expect(facts).not.toMatch(/Registry\.GetAssets\(/u);
  });

  it("holds a pagination cursor's folder before the listing adopts it", () => {
    const listing = code('Domains/AssetWorkflow/Operations/McpAssetListing.cpp');
    const held = listing.indexOf('if (!McpHandlerUtils::HeldFolder(NormCursorPath.Path))');
    expect(held).toBeGreaterThan(-1);
    expect(listing.slice(held, held + 300)).toContain('TEXT("PATH_NOT_PERMITTED")');
    expect(held).toBeLessThan(listing.indexOf('CURSOR_CONTEXT_MISMATCH'));
    expect(held).toBeLessThan(listing.indexOf('PathFilter = NormCursorPath.Path;'));
  });

  it("keeps a held caller's audit engine its own, so what came and went is its own", () => {
    const live = code('Domains/AssetWorkflow/Audit/McpAssetAuditLive.cpp');
    expect(live).toMatch(/Caller && Caller->IsPathRestricted\(\)\s*\? Caller->Identity \+ TEXT\("\\n"\) \+ FString::Join\(Caller->AllowedPathPrefixes/u);
    expect(sliceBetween(live, 'FLiveResult RunLive(', '\n}\n')).toMatch(/FLive& \w+ = LiveOfCaller\(\);/u);
    expect(live).not.toMatch(/static FLive Instance/u);
    expect(live).toMatch(/const bool bSeen = McpHandlerUtils::HeldPackage\(Package\.ToString\(\)\) \|\| \w+\.ByOwner\.Contains\(Package\.ToString\(\)\);/u);
  });

  it('keeps a bounded number of held callers\' audit engines, dropping the one used longest ago', () => {
    const live = code('Domains/AssetWorkflow/Audit/McpAssetAuditLive.cpp');
    expect(live).toMatch(/constexpr int32 MaxHeldEngines = \d+;/u);
    const of = sliceBetween(live, 'FLive& LiveOfCaller(', '\n}\n');
    expect(of).toMatch(/>= MaxHeldEngines\)/u);
    expect(of).toMatch(/Each\.Value->Used < /u);
    expect(of).toMatch(/\w+->Used = FPlatformTime::Seconds\(\);/u);
  });
});

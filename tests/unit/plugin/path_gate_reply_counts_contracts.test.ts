/**
 * Source contracts for the numbers a path-restricted caller is told: a number names no content the reply judge can
 * read, so a count beside a list that lost entries is recomputed or withheld where the reply is confined, the
 * confinement warning counts nothing, and a count or total a handler makes of the project is held where it is made, by
 * enumerating only what the caller may see (McpHandlerUtils::GetHeldAssets / GetHeldSubPaths).
 *
 * EngineWire.PathGate.ReplyCounts proves the judgment and the held listings and audit, EngineWire.PathGate.HeldCounts
 * the held text helper, find_text, generate_report and the AI inventory, EngineWire.PathGate.AuditDeps a held
 * caller's audit of its references to another team's packages, and EngineWire.PathGate.AuditUses its level's uses of
 * them and the classes it is told; these fail if a piece stops being wired: a listing, report, audit or search
 * enumerating the registry around the held helper, a find_text hit counted before it is judged, the audit engine shared
 * by callers again, another team's package looked up, read again or named in a use or class fact for a held caller's
 * audit, a cursor's folder adopted unjudged, or a number back in the warning.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    .replace(/\r\n/gu, '\n') // a Windows checkout holds the sources with CRLF line endings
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
    // A plural in -es may lose the whole ending (matches, matchCount), and a bare total is read as totalCount is.
    const countsList = sliceBetween(counts, 'bool CountsList(', '\n}\n');
    expect(countsList).toMatch(/const FString (\w+) = (\w+)\.EndsWith\(TEXT\("es"\)\) \? \2\.LeftChop\(2\) : \w+;[\s\S]*?== \1 \+ TEXT\("Count"\)/u);
    // A count named for one list is withheld when another list beside it, cut or not, has a name it may count too.
    expect(counted).toMatch(/Type == EJson::Array && CountsList\(Key, \w+\)\)\s*\{\s*return CountsSeveral;/u);
    expect(counted).toMatch(/return \w+ == INDEX_NONE \? \w+ : CountsSeveral;/u);
    expect(counted).toMatch(/!= TEXT\("count"\) && \w+ != TEXT\("total"\) && \w+ != TEXT\("totalCount"\)\)\s*\{\s*return INDEX_NONE;/u);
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

  it('judges the text a handler finds before it is listed or counted', () => {
    const held = code('Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.cpp');
    const text = sliceBetween(held, 'bool HeldText(', '\n}\n');
    expect(text).toMatch(/if \(!McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\)\s*\{\s*return true;/u);
    expect(text).toMatch(/for \(const FString& \w+ : McpContentReference::EmbeddedRootedPaths\(\w+\)\)/u);
    // Read by the map or package it answers to, as the reply judge reads it: an actor's own file by its level's map.
    expect(text).toMatch(/const FString (\w+) = McpReplyJudge::PackageOf\(\w+\);[\s\S]*?McpReplyJudge::AnswersTo\(\1\)/u);
    expect(text).toMatch(/FPackageName::MountPointExists\(/u);
    expect(text).toMatch(/\w+\.IsEmpty\(\) \|\| \(\w+ && !HeldFolder\(\w+\)\)\)\s*\{\s*return false;/u);

    // find_text judges a hit's text and where it was found before it counts it (matchCount, truncated, the message).
    const find = code('Domains/AssetQuery/McpAssetQueryFindText.cpp');
    const hit = sliceBetween(find, 'void Hit(', 'Matches.Add(');
    expect(hit).toMatch(/!McpHandlerUtils::HeldText\(\w+\) \|\| !McpHandlerUtils::HeldText\(\w+\) \|\| \+\+\w+ > \w+/u);
    expect(sliceBetween(find, 'bool HandleFindText(', '\n}\n')).toMatch(/McpHandlerUtils::GetHeldAssets\([\s\S]*?\);/u);
  });

  it('enumerates for every report, search, audit and inventory that counts what it finds through the held helper', () => {
    const rawEnumeration = /\.GetAssets(?:ByPath|ByClass)?\(/u;
    for (const file of [
      'Domains/AI/Runtime/McpAIInfoAssets.cpp',
      'Domains/AssetQuery/McpAssetQueryFindText.cpp',
      'Domains/AssetQuery/Retrieval/McpAssetIndex.cpp',
      'Domains/AssetWorkflow/Analysis/McpAssetReports.cpp',
      'Domains/BlueprintGraph/Slice/McpBPSliceScope.cpp',
      'Domains/Debug/Explain/McpExplainInput.cpp',
      'Domains/Effect/McpEffectParticlePreset.cpp',
      'Domains/GAS/Audit/McpGASKitHandler.cpp',
      'Domains/Input/Audit/McpInputAuditHandler.cpp',
      'Domains/Inspect/Rendering/McpRenderingAssets.cpp',
      'Domains/NiagaraAuthoring/Audit/McpNiagaraChannels.cpp',
      'Domains/Performance/ShipReadiness/McpShipReadinessRead.cpp',
      'Domains/Sequence/McpSeqAssetLibrary.cpp',
      'Domains/SystemControl/SaveGames/McpSaveGameAuditHandler.cpp',
      'Domains/WidgetAuthoring/ViewModel/McpWidgetViewModelRead.cpp'
    ]) {
      const source = code(file);
      expect(source, file).toMatch(/McpHandlerUtils::GetHeldAssets\(/u);
      expect(source, file).not.toMatch(rawEnumeration);
    }

    // The retrieval index: the sheet, find_assets_like's pending count and its drop of gone entries see what the caller
    // may see, and a held caller's refresh leaves another team's entries alone.
    const index = code('Domains/AssetQuery/Retrieval/McpAssetIndex.cpp');
    expect(sliceBetween(index, 'int32 Refresh(', '\n}\n')).toMatch(/StartsWith\(\w+\) && McpHandlerUtils::HeldPackage\(\w+\.Key\(\)\)/u);
    expect(code('Domains/AssetQuery/Retrieval/McpAssetSheet.cpp')).not.toMatch(/ActiveRequestPermitsPath/u);
    expect(code('Domains/AssetQuery/Retrieval/McpAssetFind.cpp')).not.toMatch(/ActiveRequestPermitsPath/u);

    // Every SaveGame class loaded is iterated: a held caller's audit reads only those it may be told of.
    expect(code('Domains/SystemControl/SaveGames/McpSaveGameAuditHandler.cpp')).toMatch(/\|\|\s*!McpHandlerUtils::HeldPackage\(\w+->GetOutermost\(\)->GetName\(\)\)\)\s*\{\s*continue;/u);

    // The caption file holds every team's captions: totalCaptions counts the caller's.
    const caption = code('Domains/AssetQuery/Retrieval/McpAssetCaption.cpp');
    expect(caption).toMatch(/\+= McpHandlerUtils::HeldPackage\(\w+\.Key\) \? 1 : 0;/u);
    expect(caption).not.toMatch(/\w+\.Captions\.Num\(\)/u);
  });

  it('follows and counts only the referencers and dependencies the caller may be told of', () => {
    const heldReferencer = /if \(!?McpHandlerUtils::HeldPackage\(\w+\.ToString\(\)\)\)/u;
    const blendSpace = code('Domains/AnimationAuthoring/McpAnimBlendSpaceRebuild.cpp');
    expect(sliceBetween(blendSpace, 'GetReferencers(', 'referencersCompiled')).toMatch(heldReferencer);
    const input = code('Domains/Input/Audit/McpInputAuditHandler.cpp');
    expect(sliceBetween(input, 'void SetsFromBlueprints(', 'GetAssetsByPackageName(')).toMatch(heldReferencer);
    const channels = code('Domains/NiagaraAuthoring/Audit/McpNiagaraChannels.cpp');
    expect(sliceBetween(channels, 'GetReferencers(', 'GetAssetsByPackageName(')).toMatch(heldReferencer);
    const graph = sliceBetween(code('Domains/AssetWorkflow/Analysis/McpAssetDeps.cpp'), 'bool UEngineWireSubsystem::HandleGetAssetGraph(', '\n}\n');
    expect(graph).toMatch(/\|\| !McpHandlerUtils::HeldPackage\(\w+\)\)\s*continue;/u);
    const parts = sliceBetween(code('Domains/ControlActor/Placement/McpPartPlacementReply.cpp'), 'int32 AppendMeshUserWarnings(', '\n}\n');
    expect(parts).toMatch(/McpHandlerUtils::HeldPackage\(\w+\) \? FindObject<UBlueprint>\(/u);
    const registries = code('Domains/AssetWorkflow/DataRegistries/McpDataRegistryRead.cpp');
    expect(sliceBetween(registries, 'UObject* FindRegistry(', '\n}\n')).toMatch(/&&\s*McpHandlerUtils::HeldPackage\(\w+\.PackageName\.ToString\(\)\)\)/u);
    expect(sliceBetween(registries, 'bool HandleList(', '\n}\n')).toMatch(/if \(!McpHandlerUtils::HeldPackage\(\w+\.PackageName\.ToString\(\)\)\)\s*\{\s*continue;/u);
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
    // The engine is chosen by the request's caller: held to paths, by its identity and those paths together.
    const of = sliceBetween(live, 'FLive& LiveOfCaller(', '\n}\n');
    const caller = /(\w+)\s*=\s*McpCapabilityPrincipal::ActiveRequestPrincipal\s*\(\s*\)/u.exec(of);
    expect(caller).not.toBeNull();
    const held = caller?.[1] ?? '$^';
    expect(of).toMatch(new RegExp(String.raw`${held}\s*&&\s*${held}\s*->\s*IsPathRestricted\s*\(\s*\)\s*\?[^;]*${held}\s*->\s*Identity\b[^;]*FString::Join\s*\(\s*${held}\s*->\s*AllowedPathPrefixes\b`, 'u'));
    expect(sliceBetween(live, 'FLiveResult RunLive(', '\n}\n')).toMatch(/FLive\s*&\s*\w+\s*=\s*LiveOfCaller\s*\(\s*\)\s*;/u);
    expect(live).not.toMatch(/static\s+FLive\s+\w+\s*;/u);
  });

  it("leaves a held caller's references to another team's packages out of its audit facts", () => {
    // A dependency the caller may not be told of is no dep, soft or target: the registry drops a deleted package's
    // referencers' edges to it, so a fact of it would move with that team's making or deleting it, a forced rebuild's
    // count included. Neither engine looks it up (TargetFacts), so broken never names it.
    const facts = code('Domains/AssetWorkflow/Audit/McpAssetAuditFacts.cpp');
    const references = sliceBetween(sliceBetween(facts, 'void PackageFacts(', '\n}\n'), '.GetDependencies(', '\n    }\n');
    const skipped = references.search(/if\s*\(\s*!\s*\w+\s*\(\s*(\w+)\s*\)\s*&&\s*!\s*McpHandlerUtils::HeldPackage\s*\(\s*\1\s*\)\s*\)\s*continue\s*;/u);
    expect(skipped).toBeGreaterThan(-1);
    expect(skipped).toBeLessThan(references.search(/Add\(\w+, \w+ \? TEXT\("dep"\) : TEXT\("soft"\)/u));
    expect(skipped).toBeLessThan(references.search(/\.AddUnique\(/u));
    expect(references).not.toMatch(/TEXT\("exists"\)/u);
    // The live engine takes its targets from those facts alone, and reads a changed package again only when the caller
    // may be told of it or holds its facts: never as a target, which another team's package no longer is.
    const live = code('Domains/AssetWorkflow/Audit/McpAssetAuditLive.cpp');
    expect(sliceBetween(live, 'void Retake(', '\n}\n')).toMatch(/PackageFacts\s*\((?:\s*\w+\s*,){4}\s*(\w+)\s*\)\s*;[\s\S]*for\s*\(\s*const\s+FName\s*&\s*\w+\s*:\s*\1\s*\)/u);
    // A changed package is retaken only when the caller may be told of it (HeldPackage) or its engine holds its facts
    // (ByOwner), each asked of the same package before Retake reads it.
    const run = sliceBetween(live, 'FLiveResult RunLive(', '\n}\n');
    expect(run).toMatch(/if\s*\(\s*!\s*McpHandlerUtils::HeldPackage\s*\(\s*(\w+)\s*\.\s*ToString\s*\(\s*\)\s*\)\s*&&\s*!\s*\w+\s*\.\s*ByOwner\s*\.\s*Contains\s*\(\s*\1\s*\.\s*ToString\s*\(\s*\)\s*\)\s*\)\s*continue\s*;\s*Retake\s*\((?:\s*\w+\s*,){3}\s*\1\s*,/u);
    expect(run).not.toMatch(/Targets\s*\.\s*Contains\s*\(/u);
  });

  it("leaves another team's packages and classes out of a held caller's level and class facts", () => {
    // A uses fact names the package an actor of the caller's own level uses: another team's is no fact, so nothing the
    // caller is told names it or moves when that team changes it. Neither does a class fact naming another team's class.
    const facts = code('Domains/AssetWorkflow/Audit/McpAssetAuditFacts.cpp');
    expect(sliceBetween(facts, 'void Use(', '\n}\n')).toMatch(/&&\s*McpHandlerUtils::HeldPackage\(\w+\)\)\s*\{\s*\w+\.Add\(/u);
    const level = sliceBetween(facts, 'void LevelFacts(', '\n}\n');
    expect(level).not.toMatch(/Add\(\w+, TEXT\("uses"\)[^;]*GetOutermost/u);
    const actor = level.match(/Add\(\w+, TEXT\("actor"\), \w+, (\w+)\(It->GetClass\(\)\)\);/u);
    expect(actor).not.toBeNull();
    const told = sliceBetween(facts, `FString ${actor?.[1] ?? '_'}(`, '\n}\n');
    expect(told).toMatch(/!McpHandlerUtils::HeldPackage\(\w+->GetOutermost\(\)->GetName\(\)\)/u);
    expect(told).toMatch(/= \w+->GetSuperClass\(\);/u);
    const packageFacts = sliceBetween(facts, 'void PackageFacts(', '\n}\n');
    expect(packageFacts).toMatch(/if \(\w+\(\w+\)\) Add\(\w+, TEXT\("cls"\)/u);
    expect(packageFacts).toMatch(/&& \w+\(ParentPath\(\w+\)\)\)\s*\{\s*Add\(\w+, TEXT\("parent"\)/u);
  });

  it('keeps a bounded number of held callers\' audit engines, dropping the one used longest ago', () => {
    const live = code('Domains/AssetWorkflow/Audit/McpAssetAuditLive.cpp');
    expect(live).toMatch(/constexpr\s+int32\s+MaxHeldEngines\s*=\s*\d+\s*;/u);
    const of = sliceBetween(live, 'FLive& LiveOfCaller(', '\n}\n');
    expect(of).toMatch(/>=\s*MaxHeldEngines\s*\)/u);
    expect(of).toMatch(/\.\s*Value\s*->\s*Used\s*</u);
    expect(of).toMatch(/\w+\s*->\s*Used\s*=\s*FPlatformTime::Seconds\s*\(\s*\)\s*;/u);
  });
});

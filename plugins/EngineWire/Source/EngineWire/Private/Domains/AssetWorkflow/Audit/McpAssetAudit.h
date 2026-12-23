// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class IAssetRegistry;
class UEngineWireSubsystem;
class UWorld;
namespace McpAsp
{
struct FAtom;
}
namespace McpDatalog
{
struct FAtomText;
}

// manage_asset audit_project: the project as facts and each audit a rule set. The asset registry (packages, their
// classes, hard and soft references, maps, the packages the project's config files name, Blueprint parents) and,
// asked for, the open level's actors (class, tags, the meshes and materials they use) are written as facts; the
// audits are Datalog rules over them, evaluated by clingo's grounder (McpAsp), and a caller's own rules run beside them.
namespace McpAssetAudit
{
/** What the facts cover. */
struct FScope
{
    TArray<FString> Paths;   // content roots whose packages are asset(P) facts (default /Game)
    TArray<FString> Changed; // packages a change touches, for the blast audit
    bool bLevel = false;     // also the open level's actors
    bool bChunks = false;    // also the chunk each package cooks into (the chunks audit)
};

/** The facts as program text, with what they hold. */
struct FFacts
{
    FString Program;
    int32 Assets = 0, Hard = 0, Soft = 0, Maps = 0, Config = 0, Actors = 0;
};

/** The registry (and with bLevel, World's actors) as facts. */
FFacts Export(const FScope& Scope, UWorld* World);

/** The packages the registry knows under /Game and the scope's roots, those the caller may see (McpHandlerUtils::
 *  GetHeldAssets): those whose facts PackageFacts gives. */
TSet<FName> ExportedPackages(IAssetRegistry& Registry, const FScope& Scope);
/** Whether Package lies under /Game or one of the scope's roots and the caller may see it (its facts are its own, not a
 *  referred target's). */
bool UnderExportedRoots(const FScope& Scope, const FString& Package);
/** One package's facts: exists, asset (in scope), cls, map, redirector, parent, dep and soft; none when the registry
 *  no longer has it. Its dep and soft facts and Targets hold only the packages it refers to that the caller may be told
 *  of (and native ones): a reference to another team's package is no fact for a caller held to paths, and nor is a
 *  class or Blueprint parent in one (cls, parent). */
void PackageFacts(IAssetRegistry& Registry, FName Package, const FScope& Scope, TArray<McpDatalog::FAtomText>& Out, TArray<FName>& Targets);
/** A referred package outside the exported roots: script(T) when native, exists(T) when the registry knows it. */
void TargetFacts(IAssetRegistry& Registry, FName Target, TArray<McpDatalog::FAtomText>& Out);
/** config(P) for each package a project config file names that the caller may see. */
void ConfigFacts(TArray<McpDatalog::FAtomText>& Out);
/** changed(P) for the scope's changed packages. */
void ChangedFacts(const FScope& Scope, TArray<McpDatalog::FAtomText>& Out);
/** chunk(P,C) for each package under the scope's roots and each chunk the asset manager assigns it ("0" when none). */
void ChunkFacts(const FScope& Scope, TArray<McpDatalog::FAtomText>& Out);
/** actor(L,C), tag(L,T) and uses(L,P) for World's actors the caller may reach. For a caller held to paths, uses names
 *  only packages it may be told of, and C for a class in another team's package is the nearest class above it that the
 *  caller may be told of: no fact names that team's package or moves when that team changes it. */
void LevelFacts(UWorld* World, TArray<McpDatalog::FAtomText>& Out);

/** The audits evaluated by the incremental Datalog engine (Foundation/Datalog), its facts kept between calls and
 *  updated from the asset registry's changes (an engine of its own for each caller held to path prefixes, so what came
 *  and went is that caller's own): Model gets the shown atoms. Error is set when the rules need the full
 *  solver (choice, constraints, aggregates) or do not parse; Stats says what the update did. */
struct FLiveResult
{
    FString Error;
    TArray<McpAsp::FAtom> Model;
    TArray<McpDatalog::FAtomText> Came, Went;
    FFacts Counts;
    TSharedPtr<FJsonObject> Stats;
};
FLiveResult RunLive(const FScope& Scope, UWorld* World, const FString& Rules, bool bRebuild);
/** A fact as the solver shows it (strings quoted in Text). */
McpAsp::FAtom AtomOf(const McpDatalog::FAtomText& Fact);

/** The built-in audits by name: broken, cycles, unused, blast, chunks. */
const TArray<FString>& AuditNames();

/** The rules of the audits named (each must be one of AuditNames), with their #show lines. */
FString Rules(const TArray<FString>& Audits);

/** Refuses caller rules that could reach past the facts: #include (a file) and #script (code); empty when allowed. */
FString Guard(const FString& Rules);

/** The findings in Model, grouped by audit (broken, cycles, unused, blast) and custom (every other shown atom), each
 *  list cut at Max with its full count beside it. */
TSharedPtr<FJsonObject> Findings(const TArray<McpAsp::FAtom>& Model, int32 Max);

bool HandleAuditProject(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpAssetAudit

// Copyright (c) 2025 EngineWire Contributors
//
// audit_project's facts (McpAssetAudit.h): the asset registry and the open level as Datalog facts, package by package,
// so the incremental engine can take again only the packages that changed; Export writes them all as program text for
// the full solver.

#include "Engine/AssetManager.h"
#include "Domains/AssetWorkflow/Audit/McpAssetAudit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AssetWorkflow/Analysis/McpAssetConfigRefs.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "McpAsp.h"
#include "Misc/PackageName.h"

namespace McpAssetAudit
{
namespace
{
void Add(TArray<McpDatalog::FAtomText>& Out, const TCHAR* Name, const FString& A)
{
    McpDatalog::FAtomText& Fact = Out.AddDefaulted_GetRef();
    Fact.Name = Name;
    Fact.Args = {A};
}

void Add(TArray<McpDatalog::FAtomText>& Out, const TCHAR* Name, const FString& A, const FString& B)
{
    McpDatalog::FAtomText& Fact = Out.AddDefaulted_GetRef();
    Fact.Name = Name;
    Fact.Args = {A, B};
}

// The short class name of a class path (/Script/Engine.StaticMesh -> StaticMesh).
FString ShortClass(const FString& Path)
{
    int32 Dot = INDEX_NONE;
    return Path.FindLastChar(TEXT('.'), Dot) ? Path.Mid(Dot + 1) : Path;
}

// A Blueprint's ParentClass tag as a class path (the tag holds Class'/Script/Engine.Actor' or the bare path).
FString ParentPath(const FString& Tag)
{
    const FString Path = FPackageName::ExportTextPathToObjectPath(Tag);
    return Path.IsEmpty() ? Tag : Path;
}

bool Under(const FString& Package, const FString& Root)
{
    return Package == Root || Package.StartsWith(Root.EndsWith(TEXT("/")) ? Root : Root + TEXT("/"));
}

// A package script(T) stands for, never looked up in the registry: native classes, or one that lives only in memory.
bool Scripted(const FString& Package)
{
    return Package.StartsWith(TEXT("/Script/")) || Package.StartsWith(TEXT("/Memory/"));
}

// The package of an object a level actor uses, when it is content (not native, not transient) the caller may be told of:
// a caller held to paths gets no uses fact naming another team's package (its Blueprint, mesh or material on an actor of
// the caller's own level), so no fact, count or finding of its audit names that package or moves when that team changes
// or deletes it, as PackageFacts leaves out a reference to one. A caller held to no paths gets every use.
void Use(TSet<FString>& Uses, const UObject* Object)
{
    const FString Package = Object ? Object->GetOutermost()->GetName() : FString();
    if (!Package.IsEmpty() && !Package.StartsWith(TEXT("/Script/")) && !Package.StartsWith(TEXT("/Temp/")) && !Package.StartsWith(TEXT("/Memory/")) &&
        McpHandlerUtils::HeldPackage(Package))
    {
        Uses.Add(Package);
    }
}

// The short name of the class an actor's fact gives: its own, or for a class in another team's package (a Blueprint of
// theirs placed in the caller's level) the nearest class above it the caller may be told of, a native one at the latest.
FString AuditToldClass(const UClass* Class)
{
    while (Class && Class->GetSuperClass() && !McpHandlerUtils::HeldPackage(Class->GetOutermost()->GetName()))
    {
        Class = Class->GetSuperClass();
    }
    return Class ? Class->GetName() : FString();
}

// Whether a class path from the registry (an asset's class, a Blueprint's parent) names a class the caller may be told
// of; a bare class name (UE 5.0's asset class) names no package to judge.
bool AuditToldClassPath(const FString& Path)
{
    return !Path.StartsWith(TEXT("/")) || McpHandlerUtils::HeldPackage(FPackageName::ObjectPathToPackageName(Path));
}
} // namespace

bool UnderExportedRoots(const FScope& Scope, const FString& Package)
{
    if (!McpHandlerUtils::HeldPackage(Package))
    {
        return false; // another team's package is never the caller's own, nor a target (PackageFacts leaves it out)
    }
    if (Under(Package, TEXT("/Game")))
    {
        return true;
    }
    for (const FString& Root : Scope.Paths)
    {
        if (Under(Package, Root)) return true;
    }
    return false;
}

TSet<FName> ExportedPackages(IAssetRegistry& Registry, const FScope& Scope)
{
    // References come from every package of /Game and the roots in scope, so a use from outside the scope still counts;
    // only the packages in scope are asset(P), the ones the audits report. A caller held to path prefixes is given the
    // packages it may see only: its facts, counts and findings say nothing of another team's packages, so its own asset
    // that only they use reads as unused (anything else would tell it of a referrer outside its paths).
    FARFilter Filter;
    Filter.bRecursivePaths = true;
    Filter.PackagePaths.Add(FName(TEXT("/Game")));
    for (const FString& Path : Scope.Paths) Filter.PackagePaths.AddUnique(FName(*Path));
    TArray<FAssetData> Assets;
    McpHandlerUtils::GetHeldAssets(Registry, Filter, Assets);
    TSet<FName> Packages;
    for (const FAssetData& Asset : Assets) Packages.Add(Asset.PackageName);
    return Packages;
}

void PackageFacts(IAssetRegistry& Registry, FName Package, const FScope& Scope, TArray<McpDatalog::FAtomText>& Out, TArray<FName>& Targets)
{
    TArray<FAssetData> Assets;
    Registry.GetAssetsByPackageName(Package, Assets, false); // in memory too: an asset made and not yet saved counts
    if (Assets.Num() == 0)
    {
        return;
    }
    const FString Name = Package.ToString();
    Add(Out, TEXT("exists"), Name);
    bool bInScope = false;
    for (const FString& Root : Scope.Paths) bInScope |= Under(Name, Root);
    if (bInScope) Add(Out, TEXT("asset"), Name);
    for (const FAssetData& Asset : Assets)
    {
        // An asset's class or Blueprint parent in another team's package is no fact for a caller held to paths: it names
        // that package.
        const FString ClassPath = MCP_ASSET_DATA_GET_CLASS_PATH(Asset);
        const FString Class = ShortClass(ClassPath);
        if (AuditToldClassPath(ClassPath)) Add(Out, TEXT("cls"), Name, Class);
        if (Class == TEXT("World")) Add(Out, TEXT("map"), Name);
        if (Asset.IsRedirector()) Add(Out, TEXT("redirector"), Name);
        FString Parent;
        if (Asset.GetTagValue(FName(TEXT("ParentClass")), Parent) && !Parent.IsEmpty() && AuditToldClassPath(ParentPath(Parent)))
        {
            Add(Out, TEXT("parent"), Name, ParentPath(Parent));
        }
    }
    for (const bool bHard : {true, false})
    {
        TArray<FName> To;
        Registry.GetDependencies(Package, To, UE::AssetRegistry::EDependencyCategory::Package,
                                 bHard ? UE::AssetRegistry::EDependencyQuery::Hard : UE::AssetRegistry::EDependencyQuery::Soft);
        for (const FName& Each : To)
        {
            if (Each == Package) continue;
            const FString Target = Each.ToString();
            // A reference to another team's package is no fact for a caller held to paths, as get_asset_graph counts none:
            // the registry drops a deleted package's referencers' edges to it, so whether one is listed tells when that
            // team made or deleted the package, and nothing the caller is told (broken, a count, what came and went, a
            // forced rebuild) may move with that. A caller held to no paths may be told of every package.
            if (!Scripted(Target) && !McpHandlerUtils::HeldPackage(Target)) continue;
            Add(Out, bHard ? TEXT("dep") : TEXT("soft"), Name, Target);
            Targets.AddUnique(Each);
        }
    }
}

void TargetFacts(IAssetRegistry& Registry, FName Target, TArray<McpDatalog::FAtomText>& Out)
{
    const FString Text = Target.ToString();
    if (Scripted(Text))
    {
        Add(Out, TEXT("script"), Text);
        return;
    }
    TArray<FAssetData> Found;
    Registry.GetAssetsByPackageName(Target, Found, true);
    if (Found.Num() > 0) Add(Out, TEXT("exists"), Text);
}

void ConfigFacts(TArray<McpDatalog::FAtomText>& Out)
{
    for (const TPair<FString, TArray<FString>>& Named : McpConfigNamedPackages())
    {
        if (McpHandlerUtils::HeldPackage(Named.Key)) Add(Out, TEXT("config"), Named.Key);
    }
}

void ChangedFacts(const FScope& Scope, TArray<McpDatalog::FAtomText>& Out)
{
    for (const FString& Changed : Scope.Changed) Add(Out, TEXT("changed"), Changed);
}

void ChunkFacts(const FScope& Scope, TArray<McpDatalog::FAtomText>& Out)
{
    if (!Scope.bChunks || !MCP_ASSET_MANAGER_READY()) return;
    UAssetManager& Manager = UAssetManager::Get();
    // The chunk map as the cook builds it: Primary Asset Labels and the asset manager's rules, each package in the
    // chunks of the primary assets that manage it.
    Manager.UpdateManagementDatabase();
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    for (const FName& Package : ExportedPackages(Registry, Scope))
    {
        TArray<int32> Chunks;
        Manager.GetPackageChunkIds(Package, nullptr, TArray<int32>(), Chunks);
        if (Chunks.Num() == 0) Chunks.Add(0); // what no label manages ships in the base chunk
        for (const int32 Chunk : Chunks) Add(Out, TEXT("chunk"), Package.ToString(), FString::FromInt(Chunk));
    }
}

void LevelFacts(UWorld* World, TArray<McpDatalog::FAtomText>& Out)
{
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        // The open world's actors the caller may reach: another team's streamed sublevel or level instance is not its own.
        if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) continue;
        const FString Label = It->GetActorLabel();
        Add(Out, TEXT("actor"), Label, AuditToldClass(It->GetClass()));
        for (const FName& Tag : It->Tags) Add(Out, TEXT("tag"), Label, Tag.ToString());
        TSet<FString> Uses;
        Use(Uses, It->GetClass()); // a Blueprint actor uses its Blueprint's package
        TInlineComponentArray<UMeshComponent*> Meshes(*It);
        for (const UMeshComponent* Mesh : Meshes)
        {
            if (const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Mesh)) Use(Uses, Static->GetStaticMesh());
            for (const UMaterialInterface* Material : Mesh->GetMaterials()) Use(Uses, Material);
        }
        for (const FString& Package : Uses) Add(Out, TEXT("uses"), Label, Package);
    }
}

FFacts Export(const FScope& Scope, UWorld* World)
{
    FFacts Facts;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<McpDatalog::FAtomText> All;
    TSet<FName> Targets;
    for (const FName& Package : ExportedPackages(Registry, Scope))
    {
        TArray<FName> To;
        PackageFacts(Registry, Package, Scope, All, To);
        Targets.Append(To);
    }
    for (const FName& Target : Targets)
    {
        if (!UnderExportedRoots(Scope, Target.ToString())) TargetFacts(Registry, Target, All);
    }
    ConfigFacts(All);
    ChangedFacts(Scope, All);
    ChunkFacts(Scope, All);
    if (Scope.bLevel && World) LevelFacts(World, All);
    TSet<FString> Seen;
    for (const McpDatalog::FAtomText& Fact : All)
    {
        TArray<FString> Quoted;
        for (const FString& Arg : Fact.Args) Quoted.Add(McpAsp::Quote(Arg));
        const FString Line = FString::Printf(TEXT("%s(%s).\n"), *Fact.Name, *FString::Join(Quoted, TEXT(",")));
        bool bHad = false;
        Seen.Add(Line, &bHad);
        if (bHad) continue;
        Facts.Program += Line;
        Facts.Assets += Fact.Name == TEXT("asset");
        Facts.Hard += Fact.Name == TEXT("dep");
        Facts.Soft += Fact.Name == TEXT("soft");
        Facts.Maps += Fact.Name == TEXT("map");
        Facts.Config += Fact.Name == TEXT("config");
        Facts.Actors += Fact.Name == TEXT("actor");
    }
    return Facts;
}
} // namespace McpAssetAudit

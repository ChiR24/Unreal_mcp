// Copyright (c) 2025 EngineWire Contributors
//
// audit_project kept live (McpAssetAudit.h): the facts held by the incremental Datalog engine between calls, each
// package's own facts taken again only when the asset registry says it was added, removed, renamed, updated or saved,
// and handed to the engine as the facts that came and went, which brings the audits' findings up to date by Delete and
// Rederive instead of solving the whole project again. The config files, the changed list and the level's actors are
// small and taken again on each call, their difference handed over the same way. A caller held to path prefixes has an
// engine of its own, holding the facts it may see (McpHandlerUtils::GetHeldAssets), so what came and went since its
// last call is its own content's and never another caller's work. Another team's package that its own refer to is
// present there whether it exists or not (PackageFacts), and is never read, so its being made or deleted changes none
// of that engine's facts, counts or findings.

#include "Domains/AssetWorkflow/Audit/McpAssetAudit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreDelegates.h"
#include "McpAsp.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace McpAssetAudit
{
namespace
{

FString KeyOf(const McpDatalog::FAtomText& Fact)
{
    return Fact.Name + TEXT("(") + FString::Join(Fact.Args, TEXT("\x1f")) + TEXT(")");
}

struct FLive
{
    McpDatalog::FEngine Engine;
    FString Rules, ScopeKey;
    bool bBuilt = false;
    TMap<FString, TArray<McpDatalog::FAtomText>> ByOwner;        // a package, "target:<package>", "config", "changed" or "level" -> its facts
    TMap<FString, TPair<int32, McpDatalog::FAtomText>> Held; // each fact and how many owners hold it
    TSet<FName> Dirty;
    TSet<FName> Targets;
    double Used = 0; // when its caller last audited
};

// The engines by caller: one for each caller held to path prefixes (by its identity and prefixes), and "", shared by
// every other caller as the one engine always was.
TMap<FString, TUniquePtr<FLive>>& Lives()
{
    static TMap<FString, TUniquePtr<FLive>> All;
    return All;
}

// Held callers' engines kept at most: the one used longest ago goes first, and its caller's next audit builds its engine
// again from the registry, as its first audit did, sharing no other caller's state.
constexpr int32 MaxHeldEngines = 8;

FLive& LiveOfCaller()
{
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    const FString Key = Caller && Caller->IsPathRestricted()
        ? Caller->Identity + TEXT("\n") + FString::Join(Caller->AllowedPathPrefixes, TEXT("\n")) : FString();
    TMap<FString, TUniquePtr<FLive>>& All = Lives();
    if (!Key.IsEmpty() && !All.Contains(Key) && All.Num() - (All.Contains(FString()) ? 1 : 0) >= MaxHeldEngines)
    {
        const FString* Oldest = nullptr;
        for (const TPair<FString, TUniquePtr<FLive>>& Each : All)
            if (!Each.Key.IsEmpty() && (!Oldest || Each.Value->Used < All[*Oldest]->Used)) Oldest = &Each.Key;
        if (Oldest) All.Remove(FString(*Oldest));
    }
    TUniquePtr<FLive>& Slot = All.FindOrAdd(Key);
    if (!Slot.IsValid()) Slot = MakeUnique<FLive>();
    Slot->Used = FPlatformTime::Seconds();
    return *Slot;
}

// A package the registry says changed is read again by every engine at its next call.
void MarkDirty(FName Package)
{
    for (TPair<FString, TUniquePtr<FLive>>& Each : Lives()) Each.Value->Dirty.Add(Package);
}

struct FHooks
{
    bool bHooked = false;
    FDelegateHandle Added, Removed, Updated, Renamed, Saved;
};

FHooks& Hooks()
{
    static FHooks Instance;
    return Instance;
}

void Unhook()
{
    FHooks& L = Hooks();
    if (!L.bHooked) return;
    if (FAssetRegistryModule* Module = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
    {
        IAssetRegistry& Registry = Module->Get();
        Registry.OnAssetAdded().Remove(L.Added);
        Registry.OnAssetRemoved().Remove(L.Removed);
        Registry.OnAssetUpdated().Remove(L.Updated);
        Registry.OnAssetRenamed().Remove(L.Renamed);
    }
    UPackage::PackageSavedWithContextEvent.Remove(L.Saved);
    L.bHooked = false;
}

void Hook()
{
    FHooks& L = Hooks();
    if (L.bHooked) return;
    L.bHooked = true;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    L.Added = Registry.OnAssetAdded().AddLambda([](const FAssetData& Asset) { MarkDirty(Asset.PackageName); });
    L.Removed = Registry.OnAssetRemoved().AddLambda([](const FAssetData& Asset) { MarkDirty(Asset.PackageName); });
    L.Updated = Registry.OnAssetUpdated().AddLambda([](const FAssetData& Asset) { MarkDirty(Asset.PackageName); });
    L.Renamed = Registry.OnAssetRenamed().AddLambda([](const FAssetData& Asset, const FString& OldObjectPath)
    {
        MarkDirty(Asset.PackageName);
        MarkDirty(FName(*FPackageName::ObjectPathToPackageName(OldObjectPath)));
    });
    L.Saved = UPackage::PackageSavedWithContextEvent.AddLambda([](const FString&, UPackage* Package, FObjectPostSaveContext)
    {
        if (Package) MarkDirty(Package->GetFName());
    });
    // The registry outlives this module's code only until exit: unbind before then, so no event reaches unloaded code.
    static bool bExitHooked = false;
    if (!bExitHooked) { bExitHooked = true; FCoreDelegates::OnPreExit.AddStatic(&Unhook); }
}

// Sets an owner's facts to Now, noting each fact that no owner held before (Came) or no owner holds now (Went).
void Own(FLive& L, const FString& Owner, TArray<McpDatalog::FAtomText> Now, TArray<McpDatalog::FAtomText>& Came, TArray<McpDatalog::FAtomText>& Went)
{
    TMap<FString, McpDatalog::FAtomText> Next;
    for (McpDatalog::FAtomText& Fact : Now) Next.Add(KeyOf(Fact), MoveTemp(Fact));
    TSet<FString> Before;
    if (const TArray<McpDatalog::FAtomText>* Old = L.ByOwner.Find(Owner)) for (const McpDatalog::FAtomText& Fact : *Old) Before.Add(KeyOf(Fact));
    for (const FString& Key : Before)
    {
        if (Next.Contains(Key)) continue;
        TPair<int32, McpDatalog::FAtomText>* Count = L.Held.Find(Key);
        if (Count && --Count->Key == 0)
        {
            Went.Add(Count->Value);
            L.Held.Remove(Key);
        }
    }
    TArray<McpDatalog::FAtomText> Kept;
    for (TPair<FString, McpDatalog::FAtomText>& Each : Next)
    {
        Kept.Add(Each.Value);
        if (Before.Contains(Each.Key)) continue;
        TPair<int32, McpDatalog::FAtomText>& Count = L.Held.FindOrAdd(Each.Key, {0, Each.Value});
        if (Count.Key++ == 0) Came.Add(Each.Value);
    }
    if (Kept.Num() > 0) L.ByOwner.Add(Owner, MoveTemp(Kept));
    else L.ByOwner.Remove(Owner);
}

// A package's facts taken again, with those of any referred target outside the roots not seen before.
void Retake(FLive& L, IAssetRegistry& Registry, const FScope& Scope, FName Package, TArray<McpDatalog::FAtomText>& Came, TArray<McpDatalog::FAtomText>& Went)
{
    TArray<McpDatalog::FAtomText> Facts;
    TArray<FName> To;
    if (UnderExportedRoots(Scope, Package.ToString())) PackageFacts(Registry, Package, Scope, Facts, To);
    Own(L, Package.ToString(), MoveTemp(Facts), Came, Went);
    // A referred package outside the roots that changed (a plugin asset deleted, say) has its own facts taken again.
    if (L.Targets.Contains(Package) && !UnderExportedRoots(Scope, Package.ToString()))
    {
        TArray<McpDatalog::FAtomText> TargetOwn;
        TargetFacts(Registry, Package, TargetOwn);
        Own(L, TEXT("target:") + Package.ToString(), MoveTemp(TargetOwn), Came, Went);
    }
    for (const FName& Target : To)
    {
        bool bHad = false;
        L.Targets.Add(Target, &bHad);
        if (bHad || UnderExportedRoots(Scope, Target.ToString())) continue;
        TArray<McpDatalog::FAtomText> TargetOwn;
        TargetFacts(Registry, Target, TargetOwn);
        Own(L, TEXT("target:") + Target.ToString(), MoveTemp(TargetOwn), Came, Went);
    }
}

} // namespace

McpAsp::FAtom AtomOf(const McpDatalog::FAtomText& Fact)
{
    McpAsp::FAtom Atom;
    Atom.Name = Fact.Name;
    Atom.Args = Fact.Args;
    TArray<FString> Quoted;
    for (const FString& Arg : Fact.Args) Quoted.Add(McpAsp::Quote(Arg));
    Atom.Text = Fact.Args.Num() ? FString::Printf(TEXT("%s(%s)"), *Fact.Name, *FString::Join(Quoted, TEXT(","))) : Fact.Name;
    return Atom;
}

FLiveResult RunLive(const FScope& Scope, UWorld* World, const FString& Rules, bool bRebuild)
{
    FLiveResult Out;
    Hook();
    FLive& L = LiveOfCaller();
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    const FString ScopeKey = FString::Join(Scope.Paths, TEXT("|")) + (Scope.bLevel ? TEXT("|level") : TEXT(""));
    const double Began = FPlatformTime::Seconds();
    TArray<McpDatalog::FAtomText> Came, Went;
    // Rules that differ only in surrounding blank space (an empty custom rule set appended) are the same program.
    const FString Program = Rules.TrimStartAndEnd();
    bool bFull = bRebuild || !L.bBuilt || L.Rules != Program || L.ScopeKey != ScopeKey;
    int32 Retaken = 0;
    if (bFull)
    {
        const FString Error = L.Engine.Load(Rules, false); // derived once, by the Reset below, under the engine's budget
        if (!Error.IsEmpty())
        {
            L.bBuilt = false;
            Out.Error = Error;
            return Out;
        }
        L.Rules = Program;
        L.ScopeKey = ScopeKey;
        L.ByOwner.Reset();
        L.Held.Reset();
        L.Targets.Reset();
        L.Dirty.Reset();
        TArray<McpDatalog::FAtomText> Ignored;
        for (const FName& Package : ExportedPackages(Registry, Scope))
        {
            Retake(L, Registry, Scope, Package, Ignored, Ignored);
            ++Retaken;
        }
    }
    else
    {
        const TSet<FName> Dirty = MoveTemp(L.Dirty);
        L.Dirty.Reset();
        for (const FName& Package : Dirty)
        {
            // Another team's package is never read again for a caller held to paths: it holds no facts of its own here
            // and is no target (a reference to it is present, a fact of the referring package), so its being made,
            // changed or deleted moves nothing this caller is told. A caller held to no paths reads every one again.
            if (!McpHandlerUtils::HeldPackage(Package.ToString()) && !L.ByOwner.Contains(Package.ToString())) continue;
            Retake(L, Registry, Scope, Package, Came, Went);
            ++Retaken;
        }
    }
    TArray<McpDatalog::FAtomText> Small;
    ConfigFacts(Small);
    Own(L, TEXT("config"), MoveTemp(Small), Came, Went);
    Small.Reset();
    ChangedFacts(Scope, Small);
    Own(L, TEXT("changed"), MoveTemp(Small), Came, Went);
    Small.Reset();
    ChunkFacts(Scope, Small); // chunks move with labels anywhere in the project: taken whole each call, the difference applied
    Own(L, TEXT("chunks"), MoveTemp(Small), Came, Went);
    Small.Reset();
    if (Scope.bLevel && World) LevelFacts(World, Small);
    Own(L, TEXT("level"), MoveTemp(Small), Came, Went);
    const double Taken = FPlatformTime::Seconds();
    McpDatalog::FChanges Changes;
    if (bFull)
    {
        TArray<McpDatalog::FAtomText> All;
        for (const TPair<FString, TPair<int32, McpDatalog::FAtomText>>& Each : L.Held) All.Add(Each.Value.Value);
        L.Engine.Reset(All);
        L.bBuilt = true;
    }
    else
    {
        Changes = L.Engine.Apply(Came, Went);
        Out.Came = Changes.Added;
        Out.Went = Changes.Removed;
    }
    if (!L.Engine.Stopped().IsEmpty())
    {
        // Rules that run past the engine's budget leave its relations part-derived: built again next time, and this
        // audit answered by clingo (the handler's fallback) with why.
        L.bBuilt = false;
        Out.Error = TEXT("the incremental engine stopped: ") + L.Engine.Stopped();
        return Out;
    }
    const double Solved = FPlatformTime::Seconds();
    for (const McpDatalog::FAtomText& Fact : L.Engine.Shown()) Out.Model.Add(AtomOf(Fact));
    Out.Counts.Assets = L.Engine.Count(TEXT("asset"), 1);
    Out.Counts.Hard = L.Engine.Count(TEXT("dep"), 2);
    Out.Counts.Soft = L.Engine.Count(TEXT("soft"), 2);
    Out.Counts.Maps = L.Engine.Count(TEXT("map"), 1);
    Out.Counts.Config = L.Engine.Count(TEXT("config"), 1);
    Out.Counts.Actors = L.Engine.Count(TEXT("actor"), 2);
    Out.Stats = MakeShared<FJsonObject>();
    Out.Stats->SetStringField(TEXT("mode"), bFull ? TEXT("full") : TEXT("incremental"));
    Out.Stats->SetNumberField(TEXT("packagesRetaken"), Retaken);
    Out.Stats->SetNumberField(TEXT("factsCame"), Came.Num());
    Out.Stats->SetNumberField(TEXT("factsWent"), Went.Num());
    Out.Stats->SetNumberField(TEXT("derivedChanged"), Changes.Derived);
    Out.Stats->SetNumberField(TEXT("overdeleted"), Changes.Overdeleted);
    Out.Stats->SetNumberField(TEXT("rederived"), Changes.Rederived);
    Out.Stats->SetNumberField(TEXT("factsHeld"), L.Held.Num());
    Out.Stats->SetNumberField(TEXT("strata"), L.Engine.StratumCount());
    Out.Stats->SetNumberField(TEXT("takeMs"), FMath::RoundToDouble((Taken - Began) * 10000.0) / 10.0);
    Out.Stats->SetNumberField(TEXT("evaluateMs"), FMath::RoundToDouble((Solved - Taken) * 10000.0) / 10.0);
    return Out;
}
} // namespace McpAssetAudit

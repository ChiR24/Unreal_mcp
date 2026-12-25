// Copyright (c) 2025 EngineWire Contributors
//
// A director Blueprint put back as it stood before a compile wrote its recipe (McpPhysicsDirector.h FRecipeBefore):
// the saved file copied aside before the write and back after a refusal, then read back from disk, since the recipe a
// recompile replaces is only in that file once Author has removed it.

#include "McpPhysicsDirector.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "PackageTools.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"

namespace McpPhysicsDirector
{
namespace
{
/** Whether every graph, node, variable and component Before holds is still in Blueprint: taking out what was added
 *  since then gives back all it was. */
bool HoldsAllOf(UBlueprint& Blueprint, const McpBlueprintBehaviour::FSnapshot& Before)
{
    TArray<UEdGraph*> Graphs;
    Blueprint.GetAllGraphs(Graphs);
    TSet<FGuid> Nodes;
    for (const UEdGraph* Graph : Graphs)
    {
        if (!Graph)
        {
            continue;
        }
        for (const UEdGraphNode* Node : Graph->Nodes)
        {
            if (Node)
            {
                Nodes.Add(Node->NodeGuid);
            }
        }
    }
    TArray<UEdGraph*> MemberList = Blueprint.FunctionGraphs;
    MemberList.Append(Blueprint.DelegateSignatureGraphs);
    MemberList.Append(Blueprint.UbergraphPages);
    TSet<UEdGraph*> Members(MemberList);
    TArray<USCS_Node*> Components = Blueprint.SimpleConstructionScript ? Blueprint.SimpleConstructionScript->GetAllNodes() : TArray<USCS_Node*>();
    for (UEdGraph* Graph : Before.Graphs)
    {
        if (!Members.Contains(Graph))
        {
            return false;
        }
    }
    for (const FGuid& Node : Before.NodeGuids)
    {
        if (!Nodes.Contains(Node))
        {
            return false;
        }
    }
    for (const FBPVariableDescription& Variable : Before.Variables)
    {
        if (!Blueprint.NewVariables.ContainsByPredicate([&Variable](const FBPVariableDescription& Each) { return Each.VarGuid == Variable.VarGuid; }))
        {
            return false;
        }
    }
    for (USCS_Node* Node : Before.ScsNodes)
    {
        if (!Components.Contains(Node))
        {
            return false;
        }
    }
    return true;
}

/** Whether a world is in its tick: reading a package back collects garbage, which must never free an actor whose tick
 *  that frame has queued. */
bool AnyWorldTicking()
{
    for (const FWorldContext& Context : GEngine ? GEngine->GetWorldContexts() : TIndirectArray<FWorldContext>())
    {
        if (Context.World() && Context.World()->bInTick)
        {
            return true;
        }
    }
    return false;
}
} // namespace

FRecipeBefore::FSavedFile::~FSavedFile()
{
    if (!Aside.IsEmpty())
    {
        IFileManager::Get().Delete(*Aside, false, true, true);
        IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Aside), false, false);
    }
}

FRecipeBefore::FRecipeBefore(UBlueprint* InBlueprint) : Blueprint(InBlueprint)
{
    UPackage* Package = InBlueprint ? InBlueprint->GetOutermost() : nullptr;
    FString File;
    if (!Package || !InBlueprint->GeneratedClass || !FPackageName::DoesPackageExist(Package->GetName(), &File))
    {
        return;
    }
    Path = InBlueprint->GetPathName();
    bCleanBefore = !Package->IsDirty();
    Held = MakeShared<McpBlueprintBehaviour::FSnapshot>(McpBlueprintBehaviour::TakeSnapshot(InBlueprint));
    Saved = MakeShared<FSavedFile>();
    Saved->File = FPaths::ConvertRelativePathToFull(File);
    Saved->Hash = FMD5Hash::HashFile(*Saved->File);
    const FString Aside = FPaths::ProjectSavedDir() / TEXT("EngineWire/RecipeBefore") / FGuid::NewGuid().ToString() / FPaths::GetCleanFilename(File);
    Saved->Aside = Aside;
    if (!Saved->Hash.IsValid() || !IFileManager::Get().MakeDirectory(*FPaths::GetPath(Aside), true) ||
        IFileManager::Get().Copy(*Aside, *Saved->File) != COPY_OK || FMD5Hash::HashFile(*Aside) != Saved->Hash)
    {
        Held->bRecoveryReady = false; // every recipe passes this snapshot to Author before writing
        Saved.Reset();
    }
}

FString FRecipeBefore::PutBack()
{
    UBlueprint* Target = Blueprint.Get();
    const TSharedPtr<McpBlueprintBehaviour::FSnapshot> Before = MoveTemp(Held);
    const TSharedPtr<FSavedFile> File = MoveTemp(Saved);
    if (!Target || !Before || !File)
    {
        if (File && !File->Aside.IsEmpty()) {
            const FString Recovery = File->Retain();
            return TEXT(" Blueprint no longer available; recovery copy retained: ") + Recovery;
        }
        return FString();
    }
    UPackage* Package = Target->GetOutermost();
    // the saved file first: a compile that saved its recipe wrote over it
    bool bOnDisk = FMD5Hash::HashFile(*File->File) == File->Hash;
    if (!bOnDisk && !File->Aside.IsEmpty())
    {
        ResetLoaders(Package);
        bOnDisk = FMD5Hash::HashFile(*File->Aside) == File->Hash && IFileManager::Get().Copy(*File->File, *File->Aside) == COPY_OK &&
            FMD5Hash::HashFile(*File->File) == File->Hash;
    }
    // with no unsaved change before, the saved file is all it was: read back, the replaced recipe returns with it (a
    // reload ends every transaction, so never inside one a caller still holds open, nor inside a world's tick)
    FText Error;
    TArray<UPackage*> Reload{Package};
    if (bOnDisk && bCleanBefore && !(GEditor && GEditor->IsTransactionActive()) && !AnyWorldTicking() &&
        UPackageTools::ReloadPackages(Reload, Error, EReloadPackagesInteractionMode::AssumePositive))
    {
        return FString::Printf(TEXT(" %s was read back from disk as it was before this compile (reading it back cleared the editor's undo history)."), *Path);
    }
    const bool bWhole = McpBlueprintBehaviour::RestoreSnapshot(Target, *Before, false) && HoldsAllOf(*Target, *Before);
    if (!bOnDisk) {
        const FString Recovery = File->Retain();
        return TEXT(" Disk rollback failed. ") + (Recovery.IsEmpty() ? FString(TEXT("No recovery copy available.")) : TEXT("Recovery copy retained: ") + Recovery);
    }
    const FString Disk = TEXT("its saved copy is as it was");
    if (bWhole)
    {
        return FString::Printf(TEXT(" %s was put back as it was%s; %s."), *Path, bCleanBefore ? TEXT("") : TEXT(", its unsaved changes kept"), *Disk);
    }
    return FString::Printf(TEXT(" %s: memory rollback was incomplete; inspect the Blueprint before saving. Its original file was retained."), *Path);
}
} // namespace McpPhysicsDirector

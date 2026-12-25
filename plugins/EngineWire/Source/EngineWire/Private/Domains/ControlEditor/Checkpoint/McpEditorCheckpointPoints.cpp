#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpointPoints.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace McpEditorCheckpoint
{
namespace // inside the module namespace: a unity blob merges files, and these helper names are common
{
constexpr int32 MaxListed = 200;

TMap<FString, FCheckpoint> GPoints;
FDelegateHandle GAddedHandle, GRemovedHandle, GPreSaveHandle, GSavedHandle, GBufferHandle, GStateHandle;
TWeakObjectPtr<UTransBuffer> GBuffer;

int32 LiveSteps(const UTransBuffer* Trans)
{
    return Trans ? Trans->GetQueueLength() - Trans->GetUndoCount() : 0;
}

// Each change to the buffer: a reset empties it, so a point that saw live steps and finds none in the buffer was cleared.
void Watch()
{
    const UTransBuffer* Trans = GBuffer.Get();
    for (TPair<FString, FCheckpoint>& Each : GPoints)
    {
        Each.Value.bCleared |= Trans && Trans->GetQueueLength() == 0 && Each.Value.LastLive > 0;
        Each.Value.LastLive = LiveSteps(Trans);
    }
}

void Note(TArray<FString>& List, const FString& Path)
{
    if (Path.StartsWith(TEXT("/Game/")) && List.Num() < MaxListed)
    {
        List.AddUnique(Path);
    }
}

// Whether Asset, of which the registry is told as a new one, was there when Point opened.
bool WasThere(const FCheckpoint& Point, const FAssetData& Asset)
{
    const FString Path = Asset.PackageName.ToString();
    const bool bOldFile = Asset.IsAssetLoaded() && !Point.Saved.Contains(Path) && FPackageName::DoesPackageExist(Path); // no save since has written it
    return bOldFile || Point.Before.Contains(Asset.PackageName);
}

void Unbind()
{
    if (FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
    {
        IAssetRegistry& Registry = FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        Registry.OnAssetAdded().Remove(GAddedHandle);
        Registry.OnAssetRemoved().Remove(GRemovedHandle);
    }
    UPackage::PreSavePackageWithContextEvent.Remove(GPreSaveHandle);
    UPackage::PackageSavedWithContextEvent.Remove(GSavedHandle);
    if (UTransBuffer* Trans = GBuffer.Get())
    {
        Trans->OnUndoBufferChanged().Remove(GBufferHandle);
        Trans->OnTransactionStateChanged().Remove(GStateHandle);
    }
    GAddedHandle.Reset();
    GRemovedHandle.Reset();
    GPreSaveHandle.Reset();
    GSavedHandle.Reset();
    GBufferHandle.Reset();
    GStateHandle.Reset();
    GBuffer.Reset();
}

// Bound while any point is open; each change is noted in every open point.
void Bind()
{
    if (GAddedHandle.IsValid())
    {
        return;
    }
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    GAddedHandle = Registry.OnAssetAdded().AddLambda([](const FAssetData& Asset) {
        const FString Path = Asset.PackageName.ToString();
        // An asset the user made by hand, or the registry found on disk, arrives outside any request.
        const bool bByMcp = McpChangeJournal::InRequest();
        const FString By = bByMcp ? CallerNow() : FString();
        const FString Request = bByMcp ? McpChangeJournal::CurrentRequest() : FString();
        for (TPair<FString, FCheckpoint>& Each : GPoints)
        {
            FCheckpoint& Point = Each.Value;
            if (WasThere(Point, Asset))
            {
                continue;
            }
            Note(Point.Added, Path);
            if (bByMcp && Path.StartsWith(TEXT("/Game/")) && Point.AddedByMcp.Num() < MaxListed && !Point.AddedByMcp.Contains(Path))
            {
                Point.AddedByMcp.Add(Path, By);
            }
            // A step of the script that answered later runs under its own id, <Run>#step<n>.
            if (bByMcp && !Point.Run.IsEmpty() && (Request == Point.Run || Request.StartsWith(Point.Run + TEXT("#"))))
            {
                Note(Point.AddedByRun, Path);
            }
        }
    });
    GRemovedHandle = Registry.OnAssetRemoved().AddLambda([](const FAssetData& Asset) {
        for (TPair<FString, FCheckpoint>& Each : GPoints)
        {
            Note(Each.Value.Removed, Asset.PackageName.ToString());
            Each.Value.Before.Remove(Asset.PackageName); // one made anew under its name is made since
        }
    });
    GPreSaveHandle = UPackage::PreSavePackageWithContextEvent.AddLambda([](UPackage* Package, FObjectPreSaveContext) {
        const FString Name = Package ? Package->GetName() : FString();
        const bool bFile = Name.StartsWith(TEXT("/Game/")) && FPackageName::DoesPackageExist(Name);
        for (TPair<FString, FCheckpoint>& Each : GPoints)
        {
            if (bFile && !Each.Value.Saved.Contains(Name)) // else a save since may have made that file
            {
                Each.Value.Before.Add(Package->GetFName());
            }
        }
    });
    GSavedHandle = UPackage::PackageSavedWithContextEvent.AddLambda(
        [](const FString&, UPackage* Package, FObjectPostSaveContext) {
            for (TPair<FString, FCheckpoint>& Each : GPoints)
            {
                if (Package)
                {
                    Note(Each.Value.Saved, Package->GetName());
                }
            }
        });
    if (UTransBuffer* Trans = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr)
    {
        GBuffer = Trans;
        GBufferHandle = Trans->OnUndoBufferChanged().AddStatic(&Watch);
        GStateHandle = Trans->OnTransactionStateChanged().AddLambda([](const FTransactionContext&, ETransactionStateEventType) { Watch(); });
    }
}
} // namespace

FString CallerNow()
{
    const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
    return Active ? McpCapabilityPrincipal::CallOwner(*Active) : FString();
}

FCheckpoint* FindPoint(const FString& Caller)
{
    return GPoints.Find(Caller);
}

bool HeldNow()
{
    const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
    return Active && Active->IsPathRestricted();
}

bool OtherScriptRunning(const FString& Run)
{
    for (const TPair<FString, FCheckpoint>& Each : GPoints)
    {
        if (!Each.Value.Run.IsEmpty() && Each.Value.Run != Run)
        {
            return true;
        }
    }
    return false;
}

FCheckpoint& OpenPoint(const FString& Caller)
{
    FCheckpoint& Point = GPoints.Add(Caller);
    Point.Caller = Caller;
    for (TObjectIterator<UPackage> It; It; ++It)
    {
        if (It->IsDirty() && It->GetName().StartsWith(TEXT("/Game/")) && !FPackageName::DoesPackageExist(It->GetName()))
        {
            Point.Before.Add(It->GetFName());
        }
    }
    Bind();
    Point.LastLive = LiveSteps(GBuffer.Get());
    return Point;
}

void ClosePoint(const FString& Caller)
{
    GPoints.Remove(Caller);
    if (GPoints.IsEmpty())
    {
        Unbind();
    }
}

void CloseAllPoints()
{
    GPoints.Reset();
    Unbind();
}

TArray<FString> Shown(const TArray<FString>& Paths)
{
    return HeldNow() ? Paths.FilterByPredicate([](const FString& Path) { return McpCapabilityPrincipal::ActiveRequestPermitsPath(Path); })
                     : Paths;
}
} // namespace McpEditorCheckpoint

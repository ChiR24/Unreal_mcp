#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpointPoints.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"

namespace McpEditorCheckpoint
{
namespace // inside the module namespace: a unity blob merges files, and these helper names are common
{
constexpr int32 MaxListed = 200;

TMap<FString, FCheckpoint> GPoints;
FDelegateHandle GAddedHandle, GRemovedHandle, GSavedHandle;

void Note(TArray<FString>& List, const FString& Path)
{
    if (Path.StartsWith(TEXT("/Game/")) && List.Num() < MaxListed)
    {
        List.AddUnique(Path);
    }
}

void Unbind()
{
    if (FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
    {
        IAssetRegistry& Registry = FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        Registry.OnAssetAdded().Remove(GAddedHandle);
        Registry.OnAssetRemoved().Remove(GRemovedHandle);
    }
    UPackage::PackageSavedWithContextEvent.Remove(GSavedHandle);
    GAddedHandle.Reset();
    GRemovedHandle.Reset();
    GSavedHandle.Reset();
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
        for (TPair<FString, FCheckpoint>& Each : GPoints)
        {
            FCheckpoint& Point = Each.Value;
            Note(Point.Added, Path);
            if (bByMcp && (!Point.bHeld || By == Point.Caller))
            {
                Note(Point.AddedByMcp, Path);
            }
            if (bByMcp && !Point.Run.IsEmpty() && McpChangeJournal::CurrentRequest() == Point.Run)
            {
                Note(Point.AddedByRun, Path);
            }
        }
    });
    GRemovedHandle = Registry.OnAssetRemoved().AddLambda([](const FAssetData& Asset) {
        for (TPair<FString, FCheckpoint>& Each : GPoints)
        {
            Note(Each.Value.Removed, Asset.PackageName.ToString());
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

FCheckpoint& OpenPoint(const FString& Caller)
{
    const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
    FCheckpoint& Point = GPoints.Add(Caller);
    Point.Caller = Caller;
    Point.bHeld = Active && Active->IsPathRestricted();
    Bind();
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

TArray<FString> Shown(const FCheckpoint& Point, const TArray<FString>& Paths)
{
    return Point.bHeld ? Paths.FilterByPredicate([](const FString& Path) { return McpCapabilityPrincipal::ActiveRequestPermitsPath(Path); })
                       : Paths;
}
} // namespace McpEditorCheckpoint

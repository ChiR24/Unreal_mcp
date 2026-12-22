#include "Domains/BlueprintGraph/Slice/McpBPSliceScope.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/BlueprintSupport.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Misc/PackageName.h"

namespace McpBPSlice
{
namespace
{
IAssetRegistry& Registry()
{
    return FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
}

// Whether Package holds a child of the Blueprint in Parent, or the redirector a rename left in its old place: what refers
// to either can name the Blueprint's members too.
bool LeadsTo(FName Package, FName Parent)
{
    TArray<FAssetData> Assets;
    Registry().GetAssetsByPackageName(Package, Assets);
    return Assets.ContainsByPredicate([Parent](const FAssetData& Asset)
    {
        FString Class; // BlueprintGeneratedClass'/Game/Folder/BP_Parent.BP_Parent_C'
        return Asset.IsRedirector() || (Asset.GetTagValue(FBlueprintTags::ParentClassPath, Class) &&
               FName(*FPackageName::ObjectPathToPackageName(FPackageName::ExportTextPathToObjectPath(Class))) == Parent);
    });
}

// The packages that refer to Owner, to a child of it (a child of that, and so on) or to a redirector to it.
TSet<FName> ReferrersOf(FName Owner)
{
    TSet<FName> Referrers;
    TArray<FName> Family{Owner};
    for (int32 At = 0; At < Family.Num(); ++At)
    {
        const FName Member = Family[At];
        TArray<FName> Packages;
        Registry().GetReferencers(Member, Packages);
        for (const FName Package : Packages)
        {
            Referrers.Add(Package);
            if (!Family.Contains(Package) && LeadsTo(Package, Member))
            {
                Family.Add(Package);
            }
        }
    }
    return Referrers;
}
} // namespace

FScope::FScope(const FString& Folder, int32 Cap) : MostLoaded(Cap)
{
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*Folder));
    Filter.bRecursivePaths = true;
    Filter.bRecursiveClasses = true;
    MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
    McpHandlerUtils::GetHeldAssets(Registry(), Filter, Listed);
}

FScope::FScope(const TArray<UBlueprint*>& Blueprints) : Fixed(Blueprints), bFixed(true)
{
}

void FScope::Describe(const FString& Folder, FJsonObject& Result) const
{
    Result.SetStringField(TEXT("scope"), Folder);
    Result.SetNumberField(TEXT("blueprintsRead"), NumRead());
    if (NumSkipped() > 0)
    {
        Result.SetBoolField(TEXT("truncated"), true);
    }
}

FString FScope::LeftOut() const
{
    return NumSkipped() > 0
        ? FString::Printf(TEXT(" %d more refer to it and were not read: raise maxBlueprints or name a narrower scope."), NumSkipped())
        : FString();
}

// Null for one past the cap: counted, not loaded.
UBlueprint* FScope::Load(const FAssetData& Asset)
{
    if (!Loaded.Contains(Asset.PackageName))
    {
        if (Loaded.Num() >= MostLoaded)
        {
            Skipped.Add(Asset.PackageName);
            return nullptr;
        }
        Loaded.Add(Asset.PackageName);
    }
    return Cast<UBlueprint>(Asset.GetAsset());
}

TArray<UBlueprint*> FScope::Of(UBlueprint* Owner)
{
    if (bFixed)
    {
        return Fixed;
    }
    const FName Package = Owner->GetOutermost()->GetFName();
    if (const TArray<UBlueprint*>* Known = ByOwner.Find(Package))
    {
        return *Known;
    }
    // While the registry still reads the project from disk it does not know every reference: then each one is loaded.
    const bool bAll = Registry().IsLoadingAssets();
    const TSet<FName> Referrers = bAll ? TSet<FName>() : ReferrersOf(Package);
    TArray<UBlueprint*> Found{Owner};
    Read.Add(Package);
    for (const FAssetData& Asset : Listed)
    {
        if (Asset.PackageName == Package)
        {
            continue;
        }
        UBlueprint* Blueprint = Asset.IsAssetLoaded() ? Cast<UBlueprint>(Asset.GetAsset())
                                : bAll || Referrers.Contains(Asset.PackageName) ? Load(Asset) : nullptr;
        if (Blueprint)
        {
            Found.Add(Blueprint);
            Read.Add(Asset.PackageName);
        }
    }
    ByOwner.Add(Package, Found);
    return Found;
}
} // namespace McpBPSlice

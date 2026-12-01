#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "BlueprintActionDatabase.h"
#include "Engine/Blueprint.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"

namespace McpGraphCode
{
namespace Write
{
namespace
{
// Every name a symbol could give a Blueprint by: each |-separated part, a cast's class (CastToGI_Game), and a path's
// asset name (/Game/Core/GI_Game.GI_Game_C), compared loosely (McpPlainKey).
void AddNames(const FSExpr& Item, TSet<FString>& Names)
{
    if (Item.Type != FSExpr::EType::List)
    {
        TArray<FString> Parts;
        Item.Text.ParseIntoArray(Parts, TEXT("|"));
        for (FString Part : Parts)
        {
            Part.RemoveFromStart(TEXT("CastTo"));
            Part = FPackageName::ObjectPathToObjectName(FPackageName::GetShortName(Part));
            Part.RemoveFromEnd(TEXT("_C"));
            Names.Add(McpPlainKey(Part));
        }
    }
    for (const FSExpr& Each : Item.Items)
    {
        AddNames(Each, Names);
    }
}
} // namespace

void LoadBlueprintsNamedIn(const TArray<FSExpr>& Forms)
{
    TSet<FString> Names;
    for (const FSExpr& Form : Forms)
    {
        AddNames(Form, Names);
    }
    TArray<FAssetData> Assets;
    FARFilter Filter;
    MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
    Filter.bRecursiveClasses = true;
    Filter.PackagePaths.Add(TEXT("/Game"));
    Filter.bRecursivePaths = true;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Assets);
    for (const FAssetData& Asset : Assets)
    {
        if (!Asset.IsAssetLoaded() && Names.Contains(McpPlainKey(Asset.AssetName.ToString())))
        {
            if (UBlueprint* Loaded = Cast<UBlueprint>(Asset.GetAsset()))
            {
                FBlueprintActionDatabase::Get().RefreshAssetActions(Loaded);
            }
        }
    }
}
} // namespace Write
} // namespace McpGraphCode

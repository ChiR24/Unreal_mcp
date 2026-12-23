#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "BlueprintActionDatabase.h"
#include "BlueprintNodeSpawner.h"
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

// A node that changes the Blueprint's members (a formula's graph, a return's pins, a new event) makes its skeleton anew, and
// the engine lists other spawners for it at once. An entry taken before names a member of a class that is gone: the write
// was refused ("no CallFunction|PathZ; it offers CallFunction|PathZ"), or the editor died in the engine's spawner.
void FTranspiler::FollowMenu()
{
    UObject* const Owner = MenuOwner(Blueprint);
    const FBlueprintActionDatabase::FActionList* Own = FBlueprintActionDatabase::Get().GetAllActions().Find(FObjectKey(Owner));
    const FObjectKey Now(Own && Own->Num() > 0 ? (*Own)[0] : nullptr);
    if (bMenuTaken && Now == FirstOwn)
    {
        return;
    }
    FirstOwn = Now;
    const auto IsOwn = [Owner](const FMenuEntry& Each) { return Each.Owner == Owner; };
    if (!bMenuTaken)
    {
        bMenuTaken = true;
        Candidates.RemoveAll(IsOwn);
        Menu = MenuEntries(Blueprint, Graph, Candidates, Titles); // everybody else's, which no write here changes: asked once
    }
    TArray<FMenuEntry> Mine;
    for (int32 At = 0; Own && At < Own->Num(); ++At)
    {
        Mine.Add(FMenuEntry{Owner, (*Own)[At], FString()});
    }
    Menu.RemoveAll(IsOwn);
    Menu.Append(MenuEntries(Blueprint, Graph, Mine, Titles));
    SortMenuEntries(Menu);
}
} // namespace Write
} // namespace McpGraphCode

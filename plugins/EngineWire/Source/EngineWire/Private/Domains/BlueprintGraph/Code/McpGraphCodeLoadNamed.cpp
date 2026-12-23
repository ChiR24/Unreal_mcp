#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/BlueprintGraph/Expression/McpBPGraphMathExpr.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "BlueprintActionDatabase.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "K2Node_MathExpression.h"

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
    const FMcpSlowPhase Timed(TEXT("loading the Blueprints the code names"));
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
    const FMcpSlowPhase Timed(TEXT("the node menu of ") + Blueprint->GetName());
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

// A category is guessed far more often than a name (Math|Interpolation|Lerp, which the menu has under Math|Float). An own
// variable, an own function and an event are each another thing than a library node of that title, so a guess stays within
// its kind; another class's member is that class's alone.
FString FiledElsewhere(const TArray<FMenuEntry>& Menu, const FString& TypeId)
{
    const auto KindOf = [](const FString& Id)
    {
        for (const TCHAR* Kind : {TEXT("Class|"), TEXT("Variables|"), TEXT("CallFunction|"), TEXT("AddEvent|")})
        {
            if (Id.StartsWith(Kind))
            {
                return FString(Kind);
            }
        }
        return FString();
    };
    const FString Kind = KindOf(TypeId);
    FString Only;
    for (const FMenuEntry& Entry : Menu)
    {
        const bool bFits = Kind != TEXT("Class|") && KindOf(Entry.Id) == Kind && MenuTitleKey(Entry.Id) == MenuTitleKey(TypeId);
        if (bFits && !Only.IsEmpty() && !Entry.Id.Equals(Only, ESearchCase::CaseSensitive))
        {
            return FString(); // two have that title: neither is taken for the other
        }
        Only = bFits ? Entry.Id : Only;
    }
    return Only;
}

// The reader prints a Math Expression node as |formula (it has no menu category): one is made with that formula, as
// edit_graph's set_node_property Expression makes it. Null when the formula leaves the node no output (it did not parse),
// and for a bare title with no operator or call in it: that is a node id the menu lacks, not a formula.
UEdGraphNode* MathExpression(UEdGraph* Graph, const FString& Formula)
{
    if (Formula.FindLastCharByPredicate([](TCHAR Ch) { return FCString::Strchr(TEXT("+-*/%()<>=!&^"), Ch) != nullptr; }) == INDEX_NONE)
    {
        return nullptr;
    }
    FGraphNodeCreator<UK2Node_MathExpression> Creator(*Graph);
    UK2Node_MathExpression* Node = Creator.CreateNode(false);
    Creator.Finalize();
    McpBlueprintGraphHandlers::McpTrySetNodeAssetPropertyForMcp(Node, TEXT("Expression"), McpBlueprintMathExpression::RewriteUnaryMinus(Formula));
    if (Node->Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin && Pin->Direction == EGPD_Output && !Pin->bOrphanedPin; }))
    {
        return Node;
    }
    Node->DestroyNode();
    return nullptr;
}
} // namespace Write
} // namespace McpGraphCode

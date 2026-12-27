#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/BlueprintGraph/Expression/McpBPGraphMathExpr.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "BlueprintActionDatabase.h"
#include "BlueprintActionFilter.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "K2Node_MathExpression.h"
#include "UObject/UnrealType.h"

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

// Whose a node is, by its id: an own variable, an own function and an event are each another thing than a library node of
// that title; Class|Name| is another class's member.
FString KindOf(const FString& Id)
{
    for (const TCHAR* Kind : {TEXT("Class|"), TEXT("Variables|"), TEXT("CallFunction|"), TEXT("AddEvent|")})
    {
        if (Id.StartsWith(Kind))
        {
            return FString(Kind);
        }
    }
    return FString();
}

// The class a function's node takes first: a member function's own class (its target), else its first parameter that is
// not the hidden world context, when that is an object. Null otherwise.
const UClass* FirstTaken(const UFunction* Function)
{
    if (!Function || !Function->HasAnyFunctionFlags(FUNC_Static))
    {
        return Function ? Function->GetOwnerClass() : nullptr;
    }
    const FString Context = Function->GetMetaData(TEXT("WorldContext"));
    for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
    {
        if (!It->HasAnyPropertyFlags(CPF_ReturnParm | CPF_OutParm) && It->GetName() != Context)
        {
            const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(*It);
            return Object ? Object->PropertyClass : nullptr;
        }
    }
    return nullptr;
}
} // namespace

void LoadBlueprintsNamedIn(const TArray<FSExpr>& Forms)
{
    const FMcpSlowPhase Timed(TEXT("loading the Blueprints the code names"), 0.1);
    TSet<FString> Names;
    for (const FSExpr& Form : Forms)
    {
        AddNames(Form, Names);
    }
    TArray<FAssetData> Assets;
    FARFilter Filter;
    MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
    Filter.PackagePaths.Add(TEXT("/Game"));
    // On disk alone: a loaded one is left alone below, and the engine gathers all its tags anew.
    Filter.bRecursiveClasses = Filter.bRecursivePaths = Filter.bIncludeOnlyOnDiskAssets = true;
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

// A new event makes the Blueprint's skeleton anew (as other nodes do, a formula's graph or a return's pins, but not while the
// bodies are written: FMcpHoldMarks), and the engine lists other spawners for it at once. An entry taken before names a member
// of a class that is gone: the write was refused ("no CallFunction|PathZ; it offers CallFunction|PathZ"), or the editor died in
// the engine's spawner.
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
    const FMcpSlowPhase Timed(TEXT("the node menu of ") + Blueprint->GetName(), 0.1);
    const auto IsOwn = [Owner](const FMenuEntry& Each) { return Each.Owner == Owner; };
    if (!bMenuTaken)
    {
        bMenuTaken = true;
        Candidates.RemoveAll(IsOwn);
        Menu = MenuEntries(Blueprint, Graph, Candidates, Titles); // everybody else's, which no write here changes: asked once
        Menu.Append(ParentCalls(Blueprint, Titles));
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

// A native bool goes by its title on the menu, not by its own name (SetEnableCameraLag, not SetbEnableCameraLag); another
// class's member is Class|Character|GetMesh there, the Blueprint's own Variables|Character|GetMesh; and a library title may
// have no bracket where one was guessed (Math|Float|Power(Float)).
TArray<FString> Respelt(const FString& TypeId)
{
    TArray<FString> Ids;
    int32 Bar = INDEX_NONE;
    if (TypeId.StartsWith(TEXT("|")) || !TypeId.FindLastChar(TEXT('|'), Bar))
    {
        return Ids; // a formula, or no id
    }
    FString Titled = TypeId;
    const FString Verb = TypeId.Mid(Bar + 1, 4);
    if ((Verb.Equals(TEXT("Getb"), ESearchCase::CaseSensitive) || Verb.Equals(TEXT("Setb"), ESearchCase::CaseSensitive)) &&
        TypeId.IsValidIndex(Bar + 5) && FChar::IsUpper(TypeId[Bar + 5]))
    {
        Titled.RemoveAt(Bar + 4);
        Ids.Add(Titled);
    }
    const bool bOwn = Titled.RemoveFromStart(TEXT("Variables|"));
    if (bOwn || Titled.RemoveFromStart(TEXT("Class|")))
    {
        Ids.Add((bOwn ? TEXT("Class|") : TEXT("Variables|")) + Titled);
    }
    int32 Open = INDEX_NONE;
    if (KindOf(TypeId).IsEmpty() && TypeId.FindChar(TEXT('('), Open) && Open > Bar + 1)
    {
        Ids.Add(TypeId.Left(Open));
    }
    return Ids;
}

// A category is guessed far more often than a name (Math|Interpolation|Lerp, which the menu has under Math|Float), or left out
// (|ApplyMove: CallFunction|ApplyMove). A guess stays within its kind; a member asked for as Class|PlayerController|SetViewTargetwithBlend may be filed under a category
// (Game|Player) when it is that class's.
FString FiledElsewhere(const TArray<FMenuEntry>& Menu, const FString& TypeId)
{
    for (const FString& Each : Respelt(TypeId))
    {
        if (const FMenuEntry* Told = Menu.FindByPredicate([&Each](const FMenuEntry& Entry) { return Entry.Id == Each; }))
        {
            return Told->Id;
        }
    }
    const FString Kind = KindOf(TypeId);
    const bool bClass = Kind == TEXT("Class|"), bNone = TypeId.StartsWith(TEXT("|"));
    TArray<FString> Parts;
    TypeId.ParseIntoArray(Parts, TEXT("|"));
    const auto IsItsOwn = [&Parts](const FMenuEntry& Entry)
    {
        const UFunction* Function = FBlueprintActionInfo(Entry.Owner, Entry.Spawner).GetAssociatedFunction();
        return Function && Parts.Num() == 3 && McpPlainKey(Function->GetOwnerClass()->GetName()) == McpPlainKey(Parts[1]);
    };
    FString Only;
    for (const FMenuEntry& Entry : Menu)
    {
        const bool bFits = MenuTitleKey(Entry.Id) == MenuTitleKey(TypeId) && (bClass ? KindOf(Entry.Id).IsEmpty() && IsItsOwn(Entry) : bNone ? KindOf(Entry.Id) != TEXT("AddEvent|") : KindOf(Entry.Id) == Kind);
        if (bFits && !Only.IsEmpty() && !Entry.Id.Equals(Only, ESearchCase::CaseSensitive))
        {
            return FString(); // two have that title: neither is taken for the other
        }
        Only = bFits ? Entry.Id : Only;
    }
    return Only;
}

// What the menu offers in TypeId's place. The only title of its category that is TypeId's with a bracket after it is made
// (Math|Float|Clamp: Math|Float|Clamp(Float)); else null, and OutWhy names what there is.
UEdGraphNode* MakeOffered(UBlueprint* Blueprint, UEdGraph* Graph, const TArray<FMenuEntry>& Menu, const FString& TypeId, FString& OutTaken, FString& OutWhy)
{
    TArray<FString> Offered = OfferedIds(Blueprint, Graph, Menu, TypeId);
    // The reader prints an engine event as EventBeginPlay; BeginPlay and ReceiveBeginPlay are offered that id.
    FString EventTitle = TypeId;
    if (Offered.Num() == 0 && EventTitle.RemoveFromStart(TEXT("AddEvent|")) && !EventTitle.StartsWith(TEXT("Event")))
    {
        EventTitle.RemoveFromStart(TEXT("Receive"));
        Offered = OfferedIds(Blueprint, Graph, Menu, TEXT("AddEvent|Event") + EventTitle);
    }
    const TArray<FString> Bracketed = KindOf(TypeId).IsEmpty()
        ? Offered.FilterByPredicate([&TypeId](const FString& Each) { return Each.StartsWith(TypeId + TEXT("(")); }) : TArray<FString>();
    if (Bracketed.Num() == 1)
    {
        OutTaken = Bracketed[0];
        return CreateByMenuId(Blueprint, Graph, OutTaken, FVector2D::ZeroVector, OutWhy);
    }
    OutWhy = Offered.Num() > 0 ? FString::Printf(TEXT("the menu of graph %s has no %s; it offers %s."), *Graph->GetName(), *TypeId, *FString::Join(Offered, TEXT(", ")))
                               : FString::Printf(TEXT("the menu of graph %s has no node %s (a type id is Category|Title, spaces removed, as read_graph_as_code prints it)."), *Graph->GetName(), *TypeId);
    // The finder reads what the engine's own menu search does, a function's keywords too: Sqrt is found by square root.
    OutWhy += Offered.Num() > 0 || TypeId.StartsWith(TEXT("AddEvent|")) || TypeId.StartsWith(TEXT("Variables|")) ? FString()
        : FString::Printf(TEXT(" Find a function by what it does: manage_blueprint inspect_graph with info functions and words \"%s\"."), *FName::NameToDisplayString(TypeId.RightChop(TypeId.Find(TEXT("|"), ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1), false));
    return nullptr;
}

// Several entries can share one id (Rendering|Material|SetVectorParameterValue: a Material Instance Dynamic's own, and
// the Kismet Material Library's for a parameter collection), and the first by owner path was taken whatever the code
// passed. An object first argument decides: the entry whose node takes that object's class.
// With no object given, the call is on the Blueprint itself: Pawn|GetControlRotation is both the pawn's and the
// controller's, and the controller's (first by owner path) left a pawn's node with a Target no one could wire.
const FMenuEntry* ByFirstArgument(const TArray<FMenuEntry>& Menu, const FMenuEntry* Found, const UEdGraphPin* First, const UClass* Self)
{
    const UClass* Given = First && First->PinType.PinCategory == UEdGraphSchema_K2::PC_Object
                              ? Cast<UClass>(First->PinType.PinSubCategoryObject.Get()) : nullptr;
    const auto MemberOf = [](const FMenuEntry& Entry) -> const UClass*
    {
        const UFunction* Function = FBlueprintActionInfo(Entry.Owner, Entry.Spawner).GetAssociatedFunction();
        return Function && !Function->HasAnyFunctionFlags(FUNC_Static) ? Function->GetOwnerClass() : nullptr;
    };
    const UClass* FoundMember = Found && !Given ? MemberOf(*Found) : nullptr;
    for (int32 At = 0; FoundMember && Self && !Self->IsChildOf(FoundMember) && At < Menu.Num(); ++At)
    {
        const UClass* Member = MemberOf(Menu[At]);
        if (Menu[At].Id.Equals(Found->Id, ESearchCase::CaseSensitive) && Member && Self->IsChildOf(Member))
        {
            return &Menu[At];
        }
    }
    if (!Found || !Given)
    {
        return Found;
    }
    for (const FMenuEntry& Entry : Menu)
    {
        const UClass* Takes = FirstTaken(FBlueprintActionInfo(Entry.Owner, Entry.Spawner).GetAssociatedFunction());
        if (Entry.Id.Equals(Found->Id, ESearchCase::CaseSensitive) && Takes && Given->IsChildOf(Takes))
        {
            return &Entry;
        }
    }
    // A class's own variant is often titled apart: an editable text box's GetText reads Widget|GetText(TextBox) beside the
    // text block's Widget|GetText, so the plain id gave a node the box could not be wired to. The variant whose title
    // is the id plus a parenthesised qualifier and whose node takes the given object stands in.
    const UClass* FoundTakes = FirstTaken(FBlueprintActionInfo(Found->Owner, Found->Spawner).GetAssociatedFunction());
    if (FoundTakes && !Given->IsChildOf(FoundTakes))
    {
        for (const FMenuEntry& Entry : Menu)
        {
            const UClass* Takes = FirstTaken(FBlueprintActionInfo(Entry.Owner, Entry.Spawner).GetAssociatedFunction());
            if (Entry.Id.StartsWith(Found->Id + TEXT("("), ESearchCase::CaseSensitive) && Takes && Given->IsChildOf(Takes))
            {
                return &Entry;
            }
        }
    }
    return Found;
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
    McpBlueprintGraphHandlers::McpTrySetNodeAssetPropertyForMcp(Node, TEXT("Expression"), McpBlueprintMathExpression::AsNodeTakesIt(Formula));
    if (Node->Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin && Pin->Direction == EGPD_Output && !Pin->bOrphanedPin; }))
    {
        return Node;
    }
    Node->DestroyNode();
    return nullptr;
}
} // namespace Write
} // namespace McpGraphCode

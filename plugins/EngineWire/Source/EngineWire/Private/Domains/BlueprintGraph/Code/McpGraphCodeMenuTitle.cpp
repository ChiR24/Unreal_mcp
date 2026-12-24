// Copyright (c) 2025 EngineWire Contributors
//
// The menu title a snapshot names a node by (McpGraphCode.h, MenuTitleOf), the title part of a menu id (MenuTitleKey),
// the event entry a name finds (EntryOfEventFunction), and the forms of code an entry keeps (KeepEntry).

#include "Domains/BlueprintGraph/Code/McpGraphCode.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"

#include "BlueprintActionDatabase.h"
#include "BlueprintActionFilter.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "K2Node_ConstructObjectFromClass.h"
#include "K2Node_Event.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"

namespace McpGraphCode
{
namespace
{
// The node ids a line of code names: its statement tags ("; n1bd9aa") and the nodes it goes to ("(goto n1bd9aa").
void TagsOf(const FString& Line, TSet<FString>& OutIds)
{
    for (const TCHAR* Marker : {TEXT("; n"), TEXT("(goto n")})
    {
        for (int32 At = Line.Find(Marker); At != INDEX_NONE; At = Line.Find(Marker, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1))
        {
            int32 End = At + FCString::Strlen(Marker);
            while (End < Line.Len() && FChar::IsHexDigit(Line[End])) ++End;
            OutIds.Add(Line.Mid(At + FCString::Strlen(Marker) - 1, End - At - FCString::Strlen(Marker) + 1));
        }
    }
}
} // namespace

// The name an (event or (fn head line gives its entry, empty for any other line. It runs to the first space; a body-less
// "(event EventBeginPlay)" closes on it, a widget's "OnClicked(BackButton)" keeps its own parentheses.
FString HeadName(const FString& Line)
{
    if (!Line.StartsWith(TEXT("(event ")) && !Line.StartsWith(TEXT("(fn ")))
    {
        return FString();
    }
    FString Name = Line.Mid(Line.Find(TEXT(" ")) + 1);
    Name.LeftInline(Name.Find(TEXT(" ")) == INDEX_NONE ? Name.Len() : Name.Find(TEXT(" ")));
    while (Name.EndsWith(TEXT(")")) && Name.Len() - Name.Replace(TEXT(")"), TEXT("")).Len() > Name.Len() - Name.Replace(TEXT("("), TEXT("")).Len())
    {
        Name.LeftChopInline(1);
    }
    return Name;
}

// Titles are compared as McpPlainKey keys: a node's own title can differ from its menu entry's in spaces,
// underscores and case only (the node reads SetInputMode_GameOnly where the menu shows Set Input Mode Game Only).
FString MenuTitleKey(const FString& MenuId)
{
    int32 Bar = INDEX_NONE;
    return McpPlainKey(MenuId.FindLastChar(TEXT('|'), Bar) ? MenuId.Mid(Bar + 1) : MenuId);
}

UObject* MenuOwner(UBlueprint* Blueprint)
{
    return Blueprint->BlueprintType == BPTYPE_LevelScript ? static_cast<UObject*>(Blueprint->GetWorld()) : Blueprint;
}

// The title of the menu entry that makes the node, where the node's own list title is another: a node made from a class
// names it (SpawnActor BP_Enemy), its entry does not (Spawn Actor from Class); a variable's node names the variable as
// declared (Set bShowMouseCursor), its entry as the editor shows it (Set Show Mouse Cursor), found among its owner's
// actions. Else the list title. So the menu id ExpandTypeIds gives the node (Class|PlayerController|SetShowMouseCursor)
// makes it back.
FString MenuTitleOf(const UK2Node* Node)
{
    const FMenuRead Reading;
    const ENodeTitleType::Type ListOrMenu = Node->IsA<UK2Node_ConstructObjectFromClass>() ? ENodeTitleType::MenuTitle : ENodeTitleType::ListView;
    const FString Listed = Node->GetNodeTitle(ListOrMenu).BuildSourceString();
    const UK2Node_Variable* Variable = (Node->IsA<UK2Node_VariableGet>() || Node->IsA<UK2Node_VariableSet>()) ? Cast<UK2Node_Variable>(Node) : nullptr;
    const FProperty* Property = Variable ? Variable->GetPropertyForVariable() : nullptr;
    const UClass* Owner = Property ? Property->GetOwnerClass() : nullptr;
    // A Blueprint's members are listed under the Blueprint (a level's under its world), a native class's under the class.
    UBlueprint* OwnerBlueprint = Owner ? UBlueprint::GetBlueprintFromClass(Owner) : nullptr;
    const UObject* Key = OwnerBlueprint ? static_cast<const UObject*>(MenuOwner(OwnerBlueprint)) : Owner;
    const auto* Actions = Key ? FBlueprintActionDatabase::Get().GetAllActions().Find(FObjectKey(Key)) : nullptr;
    for (int32 At = 0; Actions && At < Actions->Num(); ++At)
    {
        const UBlueprintNodeSpawner* Spawner = (*Actions)[At];
        const FProperty* Field = (Spawner && Spawner->NodeClass.Get() == Node->GetClass()) ? FBlueprintActionInfo(Key, Spawner).GetAssociatedProperty() : nullptr;
        if (Field && Field->GetFName() == Property->GetFName())
        {
            return Spawner->PrimeDefaultUiSpec().MenuName.BuildSourceString();
        }
    }
    // A node made for one asset is listed under that asset as its menu entry titles it: an Enhanced Input action's event
    // is the entry Input|Enhanced Action Events|IA_Jump, while the node is titled EnhancedInputAction IA_Jump.
    const UObject* Asset = Variable ? nullptr : Node->GetJumpTargetForDoubleClick();
    const auto* AssetActions = Asset ? FBlueprintActionDatabase::Get().GetAllActions().Find(FObjectKey(Asset)) : nullptr;
    for (int32 At = 0; AssetActions && At < AssetActions->Num(); ++At)
    {
        if (UBlueprintNodeSpawner* Spawner = (*AssetActions)[At]; Spawner && Spawner->NodeClass.Get() == Node->GetClass())
        {
            return Spawner->PrimeDefaultUiSpec().MenuName.BuildSourceString();
        }
    }
    return Listed;
}

FString EntryOfEventFunction(const TArray<UEdGraph*>& Graphs, const FString& Name)
{
    // An event's own entry name wins over another event's function name: Name is that event's either way.
    FString OfFunction;
    for (const UEdGraph* Graph : Graphs)
    {
        for (const UEdGraphNode* Node : Graph ? Graph->Nodes : TArray<UEdGraphNode*>())
        {
            const UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
            const FString Entry = Event && !Name.IsEmpty() ? EntryName(TypeIdOf(Event)) : FString();
            if (!Entry.IsEmpty() && Entry.Equals(Name, ESearchCase::IgnoreCase))
            {
                return Entry;
            }
            const bool bOfFunction = !Entry.IsEmpty() && Event->GetFunctionName().ToString().Equals(Name, ESearchCase::IgnoreCase);
            OfFunction = OfFunction.IsEmpty() && bOfFunction ? Entry : OfFunction;
        }
    }
    return OfFunction;
}

TArray<UEdGraph*> GraphsHolding(const TArray<UEdGraph*>& Graphs, const FString& Name)
{
    TArray<UEdGraph*> Whole, Short;
    for (UEdGraph* Graph : Graphs)
    {
        for (const UEdGraphNode* Node : Graph->Nodes)
        {
            const auto Runs = [Node](EEdGraphPinDirection Way)
            {
                return Node->Pins.ContainsByPredicate([Way](const UEdGraphPin* Pin) { return Pin && Pin->Direction == Way && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec; });
            };
            const UK2Node* Start = Cast<UK2Node>(Node);
            const FString Entry = Start && Runs(EGPD_Output) && !Runs(EGPD_Input) ? EntryName(TypeIdOf(Start)) : FString();
            FString Last = Entry;
            Entry.Split(TEXT("|"), nullptr, &Last, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
            if (!Entry.IsEmpty() && Last.Equals(Name, ESearchCase::IgnoreCase))
            {
                Short.AddUnique(Graph);
            }
            if (!Entry.IsEmpty() && Entry.Equals(Name, ESearchCase::IgnoreCase))
            {
                Whole.AddUnique(Graph);
            }
        }
    }
    return Whole.Num() > 0 ? Whole : Short.Num() > 0 ? Short : Graphs;
}

// An entry that is one head's whole name keeps that head alone: BeginPlay's EventBeginPlay, not a custom event's
// Custom|EventBeginPlay as well, whose own name it also is. An entry no head has whole finds a custom event by its own name
// (Fire for Custom|Fire).
FString KeepEntry(const FString& Text, const TArray<FString>& Entries, TSet<FString>& OutHeads, TArray<FString>& OutNames)
{
    TArray<FString> Lines;
    Text.ParseIntoArrayLines(Lines, false);
    TArray<FString> Whole;
    for (const FString& Line : Lines)
    {
        const FString Name = HeadName(Line);
        if (!Name.IsEmpty() && Entries.ContainsByPredicate([&Name](const FString& Entry) { return Name.Equals(Entry, ESearchCase::IgnoreCase); }))
        {
            Whole.Add(Name);
        }
    }
    FString Kept, GraphLine;
    bool bKeep = false;
    for (const FString& Line : Lines)
    {
        if (const FString Name = HeadName(Line); !Name.IsEmpty())
        {
            FString Short = Name;
            Name.Split(TEXT("|"), nullptr, &Short, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
            OutNames.Add(Name);
            bKeep = Entries.ContainsByPredicate([&](const FString& Entry)
                                                { return Name.Equals(Entry, ESearchCase::IgnoreCase) ||
                                                         (Short.Equals(Entry, ESearchCase::IgnoreCase) && !Whole.Contains(Entry)); });
            Kept += bKeep && !GraphLine.IsEmpty() ? GraphLine + TEXT("\n") : FString();
            GraphLine = bKeep ? FString() : GraphLine;
            if (bKeep)
            {
                TagsOf(Line, OutHeads);
            }
        }
        else if (Line.StartsWith(TEXT("; graph ")))
        {
            bKeep = false;
            GraphLine = Line;
        }
        if (bKeep)
        {
            Kept += Line + TEXT("\n");
        }
    }
    return Kept;
}
void SortMenuEntries(TArray<FMenuEntry>& Entries)
{
    Entries.Sort([](const FMenuEntry& A, const FMenuEntry& B)
    {
        const int32 Order = A.Id.Compare(B.Id, ESearchCase::CaseSensitive);
        return Order != 0 ? Order < 0 : A.Owner->GetPathName().Compare(B.Owner->GetPathName(), ESearchCase::CaseSensitive) < 0;
    });
}
} // namespace McpGraphCode

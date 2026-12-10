// Copyright (c) 2025 EngineWire Contributors
//
// The menu title a snapshot names a node by (McpGraphCode.h, MenuTitleOf), and the event entry a name finds
// (EntryOfEventFunction).

#include "Domains/BlueprintGraph/Code/McpGraphCode.h"

#include "BlueprintActionDatabase.h"
#include "BlueprintActionFilter.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "K2Node_ConstructObjectFromClass.h"
#include "K2Node_Event.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"

namespace McpGraphCode
{
// The title of the menu entry that makes the node, where the node's own list title is another: a node made from a class
// names it (SpawnActor BP_Enemy), its entry does not (Spawn Actor from Class); a variable's node names the variable as
// declared (Set bShowMouseCursor), its entry as the editor shows it (Set Show Mouse Cursor), found among its owner's
// actions. Else the list title. So the menu id ExpandTypeIds gives the node (Class|PlayerController|SetShowMouseCursor)
// makes it back.
FString MenuTitleOf(const UK2Node* Node)
{
    const ENodeTitleType::Type ListOrMenu = Node->IsA<UK2Node_ConstructObjectFromClass>() ? ENodeTitleType::MenuTitle : ENodeTitleType::ListView;
    const FString Listed = Node->GetNodeTitle(ListOrMenu).BuildSourceString();
    const UK2Node_Variable* Variable = (Node->IsA<UK2Node_VariableGet>() || Node->IsA<UK2Node_VariableSet>()) ? Cast<UK2Node_Variable>(Node) : nullptr;
    const FProperty* Property = Variable ? Variable->GetPropertyForVariable() : nullptr;
    const UClass* Owner = Property ? Property->GetOwnerClass() : nullptr;
    // A Blueprint's members are listed under the Blueprint, a native class's under the class.
    const UBlueprint* OwnerBlueprint = Owner ? UBlueprint::GetBlueprintFromClass(Owner) : nullptr;
    const UObject* Key = OwnerBlueprint ? static_cast<const UObject*>(OwnerBlueprint) : Owner;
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
} // namespace McpGraphCode

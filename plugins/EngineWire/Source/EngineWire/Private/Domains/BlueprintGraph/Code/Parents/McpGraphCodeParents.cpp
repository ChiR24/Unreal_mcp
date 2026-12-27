// Copyright (c) 2025 EngineWire Contributors
// A parent's own version of an event or function, called from the Blueprint that has another (McpGraphCodeWrite.h). The engine's
// node menu offers no such call (its spawner notes it as still to be done), so code could keep one and never write one.

#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "BlueprintFunctionNodeSpawner.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_Event.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UnrealType.h"

namespace McpGraphCode
{
namespace Write
{
namespace
{
// Its call as read_graph_as_code prints it: |Parent:Tick, Collision|Parent:ActorBeginOverlap.
FString ParentCallId(const UFunction* Function)
{
    const FString Category = InvariantCategory(UK2Node_CallFunction::GetDefaultCategoryForFunction(Function, FText::GetEmpty()), MemberCategory(Function, nullptr));
    return (Category + TEXT("|Parent:") + Function->GetDisplayNameText().BuildSourceString()).Replace(TEXT(" "), TEXT(""));
}
} // namespace

TArray<FMenuEntry> ParentCalls(const UBlueprint* Blueprint, const TSet<FString>& Titles)
{
    TArray<FMenuEntry> Entries;
    bool bAsked = false;
    for (const FString& Title : Titles)
    {
        bAsked = bAsked || Title.StartsWith(TEXT("parent:"), ESearchCase::CaseSensitive);
    }
    TSet<FName> Seen; // the nearest parent's version of each is the one that is called
    for (TFieldIterator<UFunction> It(bAsked ? Blueprint->ParentClass.Get() : nullptr); It; ++It)
    {
        bool bSeen = false;
        Seen.Add(It->GetFName(), &bSeen);
        const FString Id = !bSeen && UEdGraphSchema_K2::CanKismetOverrideFunction(*It) ? ParentCallId(*It) : FString();
        if (!Id.IsEmpty() && Titles.Contains(MenuTitleKey(Id)))
        {
            Entries.Add(FMenuEntry{It->GetOwnerClass(), UBlueprintFunctionNodeSpawner::Create(UK2Node_CallParentFunction::StaticClass(), *It), Id});
        }
    }
    return Entries;
}

TSet<FName> OwnEvents(const UBlueprint* Blueprint)
{
    TArray<UK2Node_Event*> Events;
    FBlueprintEditorUtils::GetAllNodesOfClass(Blueprint, Events);
    TSet<FName> Names;
    for (const UK2Node_Event* Event : Events)
    {
        if (Event->bOverrideFunction && !Event->IsAutomaticallyPlacedGhostNode())
        {
            Names.Add(Event->EventReference.GetMemberName());
        }
    }
    return Names;
}

FString ParentsCutOff(const UBlueprint* Blueprint, const TSet<FName>& Before)
{
    TArray<UK2Node_CallParentFunction*> Calls;
    FBlueprintEditorUtils::GetAllNodesOfClass(Blueprint, Calls);
    TArray<FString> Lost;
    for (const FName Name : OwnEvents(Blueprint).Difference(Before))
    {
        const UFunction* Above = Blueprint->ParentClass ? Blueprint->ParentClass->FindFunctionByName(Name) : nullptr;
        const UClass* Whose = Above ? Cast<UBlueprintGeneratedClass>(Above->GetOuter()) : nullptr;
        if (!Whose || !Whose->ClassGeneratedBy || Calls.ContainsByPredicate([Name](const UK2Node_CallParentFunction* Call) { return Call->FunctionReference.GetMemberName() == Name; }))
        {
            continue;
        }
        FString Call = ParentCallId(Above);
        for (TFieldIterator<FProperty> It(Above); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
        {
            Call += It->HasAnyPropertyFlags(CPF_ReturnParm) ? FString() : TEXT(" ") + It->GetName();
        }
        // To a caller held to folders another team's Blueprint has no name.
        const FString Its = McpCapabilityPrincipal::ActiveRequestPermitsObject(Whose->ClassGeneratedBy) ? Whose->ClassGeneratedBy->GetName() + TEXT("'s") : FString(TEXT("that one"));
        Lost.Add(FString::Printf(TEXT("(%s) runs %s"), *Call, *Its));
    }
    return Lost.Num() == 0 ? FString() : TEXT("This Blueprint now has its own version of an event its parent has too, and the parent's no longer runs here. In the event ") + FString::Join(Lost, TEXT(", ")) + TEXT(" as well.");
}
} // namespace Write
} // namespace McpGraphCode

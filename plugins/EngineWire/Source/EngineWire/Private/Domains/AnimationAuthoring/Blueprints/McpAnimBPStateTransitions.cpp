#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "Foundation/McpOwnTransaction.h"

namespace McpAnimationAuthoring {

UAnimStateNode* PutState(UAnimationStateMachineGraph& Graph, const FString& Name, const TSharedPtr<FJsonObject>& Fields, const TSharedPtr<FJsonObject>& Response, FString& OutError, FString& OutCode)
{
    if (Name.IsEmpty())
    {
        OutError = TEXT("A state needs a name.");
        OutCode = TEXT("MISSING_STATE_NAME");
        FMcpOwnTransaction::TakeBackHanded();
        return nullptr;
    }
    UAnimStateNode* State = FindStateNode(&Graph, Name);
    if (State)
    {
        Response->SetBoolField(TEXT("existingAsset"), true);
    }
    else
    {
        // To the right of the states there are, so that none covers another when the graph is opened.
        const int32 Beside = 200 + 250 * Graph.Nodes.FilterByPredicate([](const UEdGraphNode* Each) { return Each && Each->IsA<UAnimStateNode>(); }).Num();
        State = AddStateNode(Graph, Name, static_cast<int32>(GetJsonNumberField(Fields, TEXT("positionX"), Beside)), static_cast<int32>(GetJsonNumberField(Fields, TEXT("positionY"), 0)));
    }
    // The name it has now, which may differ from the one asked for (validation).
    Response->SetStringField(TEXT("stateName"), State->GetStateName());
    EnsureStateMachineEntry(&Graph, State, Response);
    if (!ApplyStateAnimations(*State, Fields, Response, OutError, OutCode))
    {
        FMcpOwnTransaction::TakeBackHanded(); // refused, the call leaves nothing, the state it has just made neither
        return nullptr;
    }
    return State;
}

bool PutTransition(UAnimationStateMachineGraph& Graph, UAnimBlueprint& AnimBP, const FString& From, const FString& To, const TSharedPtr<FJsonObject>& Fields,
                   const TSharedPtr<FJsonObject>& Response, FString& OutError, FString& OutCode, bool& bOutChanged)
{
    UAnimStateNode* const FromNode = FindStateNode(&Graph, From);
    UAnimStateNode* const ToNode = FindStateNode(&Graph, To);
    if (FromNode && FromNode == ToNode)
    {
        OutError = FString::Printf(TEXT("A transition goes to another state, and '%s' is asked to go to itself."), *From);
        OutCode = TEXT("INVALID_ARGUMENT");
        FMcpOwnTransaction::TakeBackHanded();
        return false;
    }
    if (!FromNode || !ToNode)
    {
        OutError = FString::Printf(TEXT("%s state '%s' not found."), FromNode ? TEXT("Target") : TEXT("Source"), FromNode ? *To : *From);
        OutCode = FromNode ? TEXT("TARGET_STATE_NOT_FOUND") : TEXT("SOURCE_STATE_NOT_FOUND");
        FMcpOwnTransaction::TakeBackHanded();
        return false;
    }
    UAnimStateTransitionNode* const There = FindTransitionNode(&Graph, From, To);
    if (There)
    {
        Response->SetBoolField(TEXT("existingAsset"), true);
    }
    Response->SetStringField(TEXT("fromState"), From);
    Response->SetStringField(TEXT("toState"), To);
    const bool bSet = ApplyTransitionSettings(There ? There : AddTransitionNode(Graph, *FromNode, *ToNode), &AnimBP, Fields, Response, OutError, OutCode, bOutChanged);
    bOutChanged = bOutChanged || !There;
    return bSet;
}

TSharedPtr<FJsonObject> HandleBlueprintStateTransitionActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response)
{
    const bool bState = SubAction == TEXT("add_state");
    if (!bState && SubAction != TEXT("add_transition"))
    {
        return nullptr;
    }
    FString BlueprintPath = NormalizeAnimPath(GetJsonStringField(Params, TEXT("blueprintPath"), TEXT("")));
    // describe advertises both spellings and names this field machineName in
    // add_state's own output, so a caller who sends machineName was reaching
    // an unnamed state machine -- which matches every machine in the graph.
    const FString StateMachineName = GetJsonStringField(Params, TEXT("stateMachineName"), GetJsonStringField(Params, TEXT("machineName"), TEXT("")));
    const FString StateName = GetJsonStringField(Params, TEXT("stateName"), TEXT(""));
    const FString FromState = GetJsonStringField(Params, TEXT("fromState"), TEXT(""));
    const FString ToState = GetJsonStringField(Params, TEXT("toState"), TEXT(""));
    const bool bSave = GetJsonBoolField(Params, TEXT("save"), true);
    if (bState && StateName.IsEmpty())
    {
        ANIM_ERROR_RESPONSE(TEXT("stateName is required"), TEXT("MISSING_STATE_NAME"));
    }
    if (!bState && (FromState.IsEmpty() || ToState.IsEmpty()))
    {
        ANIM_ERROR_RESPONSE(TEXT("fromState and toState are required"), TEXT("MISSING_STATES"));
    }

    UEdGraph* AnimGraph = nullptr;
    UAnimBlueprint* AnimBP = LoadAnimBlueprintOrFail(BlueprintPath, Response, &AnimGraph);
    if (!AnimBP)
    {
        return Response;
    }
    const TArray<UAnimGraphNode_StateMachine*> Machines = FindStateMachineNodes(AnimGraph, StateMachineName);
    if (Machines.Num() == 0)
    {
        AddStateMachineInventory(AnimGraph, Response);
        ANIM_ERROR_RESPONSE(FString::Printf(TEXT("State machine '%s' not found"), *StateMachineName), TEXT("SM_NOT_FOUND"));
    }
    // One name can match several machines: the one that has the state, or both ends of the transition, else the first.
    const auto Holds = [&](UAnimationStateMachineGraph* Each) { return bState ? FindStateNode(Each, StateName) != nullptr : FindStateNode(Each, FromState) && FindStateNode(Each, ToState); };
    UAnimationStateMachineGraph* Graph = nullptr;
    for (UAnimGraphNode_StateMachine* Machine : Machines)
    {
        UAnimationStateMachineGraph* const Each = Cast<UAnimationStateMachineGraph>(Machine->EditorStateMachineGraph);
        Graph = Each && (!Graph || (Holds(Each) && !Holds(Graph))) ? Each : Graph;
    }
    if (!Graph)
    {
        ANIM_ERROR_RESPONSE(TEXT("Invalid state machine graph"), TEXT("INVALID_GRAPH"));
    }

    FString Error, Code;
    bool bChanged = false;
    if (bState)
    {
        if (!PutState(*Graph, StateName, Params, Response, Error, Code))
        {
            ANIM_ERROR_RESPONSE(Error + TEXT(" Nothing was changed."), Code);
        }
        bChanged = !Response->HasField(TEXT("existingAsset")) || Response->HasField(TEXT("animationsApplied")) || Response->HasField(TEXT("entryState"));
        Response->SetStringField(TEXT("requestedName"), StateName);
        Response->SetStringField(TEXT("stateMachine"), StateMachineName);
    }
    else if (!PutTransition(*Graph, *AnimBP, FromState, ToState, Params, Response, Error, Code, bChanged))
    {
        if (Code != TEXT("TRANSITION_RULE_FAILED"))
        {
            AddStateInventory(AnimGraph, StateMachineName, Response);
        }
        ANIM_ERROR_RESPONSE(Error + TEXT(" Nothing was changed."), Code);
    }
    // Marking and saving unconditionally turned the documented
    // idempotent existence check into a structural recompile,
    // a reinstancing of every live AnimInstance and a package
    // write -- during PIE, the compile-during-PIE hazard.
    if (bChanged)
    {
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(AnimBP);
        SaveAnimAsset(AnimBP, bSave);
    }
    const FString What = bState ? FString::Printf(TEXT("State '%s'"), *Response->GetStringField(TEXT("stateName"))) : FString::Printf(TEXT("Transition from '%s' to '%s'"), *FromState, *ToState);
    ANIM_SUCCESS_RESPONSE(What + (!Response->HasField(TEXT("existingAsset")) ? TEXT(" made") : bChanged ? TEXT(" was there; what the call sets is set") : TEXT(" is there already; nothing changed")));
    return Response;
}

} // namespace McpAnimationAuthoring

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "Foundation/McpOwnTransaction.h"
#include "K2Node_CallFunction.h"
#include "Kismet/KismetMathLibrary.h"

namespace McpAnimationAuthoring {

namespace {
// A transition whose rule graph leaves bCanEnterTransition unconnected is
// permanently false, so a state machine authored over MCP could be built
// correctly and still never leave its entry state -- reported as success the
// whole way. This writes the rule the caller asked for into that graph.
UEdGraphPin *FindCanEnterPin(UEdGraph *RuleGraph) {
  for (UEdGraphNode *Node : RuleGraph->Nodes) {
    if (UAnimGraphNode_TransitionResult *Result =
            Cast<UAnimGraphNode_TransitionResult>(Node)) {
      return Result->FindPin(TEXT("bCanEnterTransition"));
    }
  }
  return nullptr;
}

// The rule of a transition: Variable itself when it is a bool, else Variable against Value by the comparison named, whose words a
// caller would use are not the names of the engine's functions. Comparison comes back as it was taken.
bool BuildTransitionRule(UEdGraph &Rule, const UAnimBlueprint &AnimBP, const FString &Variable, FString &Comparison, double Value, FString &OutError) {
  UEdGraphPin *const CanEnter = FindCanEnterPin(&Rule);
  if (CanEnter == nullptr) {
    OutError = TEXT("Transition rule graph has no result node");
    return false;
  }
  UEdGraphPin *Read = AddVariableRead(Rule, Variable, -450, 0);
  if (Read == nullptr) {
    OutError = FString::Printf(TEXT("'%s' is not a variable on this Animation Blueprint; it has %s."), *Variable,
        AnimBP.NewVariables.Num() == 0 ? TEXT("none (manage_blueprint add_variable makes one)")
            : *FString::JoinBy(AnimBP.NewVariables, TEXT(", "), [](const FBPVariableDescription &Each) { return Each.VarName.ToString(); }));
    return false;
  }
  static const TMap<FString, FName> Compares = {{TEXT("greater"), TEXT("Greater_DoubleDouble")}, {TEXT("less"), TEXT("Less_DoubleDouble")},
      {TEXT("greater_equal"), TEXT("GreaterEqual_DoubleDouble")}, {TEXT("less_equal"), TEXT("LessEqual_DoubleDouble")}};
  const bool bFlag = Read->PinType.PinCategory == UEdGraphSchema_K2::PC_Boolean;
  Comparison = Comparison.IsEmpty() ? FString(bFlag ? TEXT("true") : TEXT("greater")) : Comparison;
  const FName *const Compare = Compares.Find(Comparison);
  if (bFlag == (Compare != nullptr)) {
    OutError = FString::Printf(TEXT("'%s' is %s: its conditionComparison is %s, not %s."), *Variable, bFlag ? TEXT("a bool") : TEXT("no bool"),
        bFlag ? TEXT("true or false") : TEXT("greater, less, greater_equal or less_equal"), *Comparison);
    return false;
  }
  const UEdGraphSchema *const Schema = Rule.GetSchema();
  if (Compare != nullptr || Comparison == TEXT("false")) {
    UK2Node_CallFunction *const Call = NewObject<UK2Node_CallFunction>(&Rule, NAME_None, RF_Transactional);
    Call->CreateNewGuid();
    Call->PostPlacedNewNode();
    Call->NodePosX = -230;
    Rule.AddNode(Call, false, false);
    Call->SetFromFunction(UKismetMathLibrary::StaticClass()->FindFunctionByName(Compare != nullptr ? *Compare : FName(TEXT("Not_PreBool"))));
    Call->AllocateDefaultPins();
    if (Compare != nullptr) {
      Schema->TrySetDefaultValue(*Call->FindPinChecked(TEXT("B")), FString::SanitizeFloat(Value));
    }
    // Through the schema: a whole number is converted on the way in, and a variable that holds no number is told here.
    if (!Schema->TryCreateConnection(Read, Call->FindPin(TEXT("A")))) {
      OutError = FString::Printf(TEXT("'%s' holds no number, so it cannot be compared with one."), *Variable);
      return false;
    }
    Read = Call->GetReturnValuePin();
  }
  CanEnter->BreakAllPinLinks();
  OutError = Schema->TryCreateConnection(Read, CanEnter) ? FString() : FString::Printf(TEXT("The rule on '%s' could not be wired to the transition."), *Variable);
  return OutError.IsEmpty();
}
} // namespace

namespace {
// One name can match more than one state machine node in the AnimGraph, so the
// transition is looked for in each of them rather than only the first.
UAnimStateTransitionNode *FindTransitionInMachines(UEdGraph *AnimGraph,
                                                   const FString &StateMachineName,
                                                   const FString &FromState,
                                                   const FString &ToState) {
  for (UAnimGraphNode_StateMachine *Machine :
       FindStateMachineNodes(AnimGraph, StateMachineName)) {
    if (Machine == nullptr || Machine->EditorStateMachineGraph == nullptr) {
      continue;
    }
    UAnimationStateMachineGraph *Graph =
        Cast<UAnimationStateMachineGraph>(Machine->EditorStateMachineGraph);
    if (Graph == nullptr) {
      continue;
    }
    if (UAnimStateTransitionNode *Found = FindTransitionNode(Graph, FromState, ToState)) {
      return Found;
    }
  }
  return nullptr;
}
} // namespace

// Shared so add_transition applies exactly what set_transition_rules does.
// add_transition used to read only crossfadeDuration, and only when it created
// the node: a caller who passed conditionVariable got `success` with no
// `condition` field and a rule graph that reads false forever, and a caller who
// hit an already-existing transition had every setting dropped. One call now
// creates AND arms a transition.
bool ApplyTransitionSettings(UAnimStateTransitionNode* TransNode, UAnimBlueprint* AnimBP,
                             const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response,
                             FString& OutError, FString& OutErrorCode, bool& bOutChanged)
{
    bOutChanged = false;
    if (TransNode == nullptr || AnimBP == nullptr || !Params.IsValid()) { return true; }
    const int32 PriorityOrder = static_cast<int32>(GetJsonNumberField(Params, TEXT("priorityOrder"), -1));
    const bool bAutomaticRule = Params->HasField(TEXT("automaticRule"));
    const bool bBidirectional = Params->HasField(TEXT("bidirectional"));
    // crossfadeDuration is the native spelling; blendTime is what the capability
    // record declares, and it used to be read by neither -- so blend timing was
    // accepted and silently dropped.
    double Crossfade = GetJsonNumberField(Params, TEXT("crossfadeDuration"), -1.0);
    if (Crossfade < 0.0) { Crossfade = GetJsonNumberField(Params, TEXT("blendTime"), -1.0); }
    bOutChanged = Crossfade >= 0.0 || PriorityOrder >= 0 || bAutomaticRule || bBidirectional;
    // The undo step handed over for the call records the graphs, not the settings of
    // the nodes in them: undo took a new rule back and left the blend time set.
    if (bOutChanged) { TransNode->Modify(); }
    // Left alone when unsupplied, which is what keeps a freshly created node at
    // the 0.2 s UAnimStateTransitionNode sets in its own constructor.
    if (Crossfade >= 0.0) { TransNode->CrossfadeDuration = static_cast<float>(Crossfade); }
    if (PriorityOrder >= 0) { TransNode->PriorityOrder = PriorityOrder; }
    // Assigning these unconditionally meant a later call that only changed the
    // condition silently reset whatever the caller had set them to.
    if (bAutomaticRule) { TransNode->bAutomaticRuleBasedOnSequencePlayerInState = GetJsonBoolField(Params, TEXT("automaticRule"), false); }
    if (bBidirectional) { TransNode->Bidirectional = GetJsonBoolField(Params, TEXT("bidirectional"), false); }
    Response->SetNumberField(TEXT("crossfadeDuration"), TransNode->CrossfadeDuration);
    Response->SetNumberField(TEXT("priorityOrder"), TransNode->PriorityOrder);

    const FString ConditionVariable = GetJsonStringField(Params, TEXT("conditionVariable"), TEXT(""));
    if (ConditionVariable.IsEmpty())
    {
        const UEdGraphPin* const CanEnter = FindCanEnterPin(TransNode->GetBoundGraph());
        if (CanEnter && CanEnter->LinkedTo.Num() == 0 && !CanEnter->DefaultValue.ToBool() && !TransNode->bAutomaticRuleBasedOnSequencePlayerInState)
        {
            McpHandlerUtils::AppendWarning(Response, FString::Printf(TEXT("Nothing lets the transition from '%s' to '%s' through yet, so it is never taken: set conditionVariable "
                "(a variable of the Animation Blueprint) with set_transition_rules, or automaticRule true to go on when the animation ends."),
                *TransNode->GetPreviousState()->GetStateName(), *TransNode->GetNextState()->GetStateName()));
        }
        return true;
    }
    FString Comparison = GetJsonStringField(Params, TEXT("conditionComparison"), TEXT("")).ToLower();
    const double ConditionValue = GetJsonNumberField(Params, TEXT("conditionValue"), 0.0);
    if (!BuildTransitionRule(*TransNode->GetBoundGraph(), *AnimBP, ConditionVariable, Comparison, ConditionValue, OutError))
    {
        // Refused, the call leaves nothing: not the settings, the rule's broken links, nor a transition it had just made.
        FMcpOwnTransaction::TakeBackHanded();
        OutErrorCode = TEXT("TRANSITION_RULE_FAILED");
        return false;
    }
    const bool bFlag = Comparison == TEXT("true") || Comparison == TEXT("false");
    Response->SetStringField(TEXT("condition"), ConditionVariable + TEXT(" ") + Comparison + (bFlag ? FString() : TEXT(" ") + FString::SanitizeFloat(ConditionValue)));
    bOutChanged = true;
    return true;
}

TSharedPtr<FJsonObject> HandleBlueprintTransitionRuleActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response)
{
    const bool bDeleteTransition = SubAction == TEXT("delete_transition");
    if (SubAction != TEXT("set_transition_rules") && !bDeleteTransition)
    {
        return nullptr;
    }

    FString BlueprintPath = NormalizeAnimPath(GetJsonStringField(Params, TEXT("blueprintPath"), TEXT("")));
    FString StateMachineName = GetJsonStringField(Params, TEXT("stateMachineName"), TEXT(""));
    FString FromState = GetJsonStringField(Params, TEXT("fromState"), TEXT(""));
    FString ToState = GetJsonStringField(Params, TEXT("toState"), TEXT(""));
    bool bSave = GetJsonBoolField(Params, TEXT("save"), true);

    UEdGraph* AnimGraph = nullptr;
    UAnimBlueprint* AnimBP = LoadAnimBlueprintOrFail(BlueprintPath, Response, &AnimGraph);
    if (!AnimBP)
    {
        return Response;
    }

    if (FindStateMachineNodes(AnimGraph, StateMachineName).Num() == 0)
    {
        ANIM_ERROR_RESPONSE(FString::Printf(TEXT("State machine '%s' not found"), *StateMachineName), TEXT("SM_NOT_FOUND"));
    }

    UAnimStateTransitionNode* TransNode = FindTransitionInMachines(AnimGraph, StateMachineName, FromState, ToState);
    if (!TransNode)
    {
        ANIM_ERROR_RESPONSE(FString::Printf(TEXT("Transition from '%s' to '%s' not found"), *FromState, *ToState), TEXT("TRANSITION_NOT_FOUND"));
    }

    // Without this there was no way to take a wrong transition back out of a
    // state machine: the only escape was to leave it wired with a condition
    // that can never be true.
    if (bDeleteTransition)
    {
        TransNode->DestroyNode();
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(AnimBP);
        SaveAnimAsset(AnimBP, bSave);
        ANIM_SUCCESS_RESPONSE(FString::Printf(TEXT("Transition '%s' -> '%s' deleted"), *FromState, *ToState));
        Response->SetBoolField(TEXT("deleted"), true);
        return Response;
    }

    FString SettingsError;
    FString SettingsCode;
    bool bSettingsChanged = false;
    if (!ApplyTransitionSettings(TransNode, AnimBP, Params, Response, SettingsError, SettingsCode,
                                 bSettingsChanged))
    {
        ANIM_ERROR_RESPONSE(SettingsError, SettingsCode);
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(AnimBP);
    SaveAnimAsset(AnimBP, bSave);

    ANIM_SUCCESS_RESPONSE(FString::Printf(TEXT("Transition rules updated for '%s' -> '%s'"), *FromState, *ToState));
    return Response;
}

} // namespace McpAnimationAuthoring

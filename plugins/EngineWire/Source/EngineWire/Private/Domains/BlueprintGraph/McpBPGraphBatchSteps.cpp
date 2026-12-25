#include "Domains/BlueprintGraph/McpBPGraphBatchSteps.h"
#include "Domains/Blueprint/McpHoldCompiles.h"

#include "Domains/BlueprintGraph/Expression/McpBPGraphMathExpr.h"
#include "EdGraphSchema_K2.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

namespace McpBlueprintGraphHandlers::GraphBatch
{
namespace
{
void CopyStepFields(const FMcpCapturedResponse& Reply, const TSharedPtr<FJsonObject>& Entry)
{
    static const TCHAR* const Keep[] = {
        TEXT("nodeGuid"), TEXT("nodeName"), TEXT("connected"), TEXT("appliedValue"),
        TEXT("conversionInserted"), TEXT("conversionNodeId"), TEXT("placementWarning"), TEXT("resultNodeGuid"),
        TEXT("replacedLinks"), TEXT("warnings"), TEXT("inputPins"), TEXT("boundToMembers"), TEXT("eventNodeGuid"), TEXT("eventName")};
    for (const TCHAR* Key : Keep)
    {
        const TSharedPtr<FJsonValue> Value = Reply.Result.IsValid() ? Reply.Result->TryGetField(Key)
                                                                    : TSharedPtr<FJsonValue>();
        if (Value.IsValid())
        {
            Entry->SetField(Key, Value);
        }
    }
}

// expression and properties on a create step: a Math Expression node gets its formula, any node its own properties (a
// key node its InputKey), as set_node_property gives them, with the same checks, before pinDefaults so those can name
// the pins they make. Both were dropped: the node came back with no pins, or listening to no key.
FString ApplyProperties(const FActionContext& Parent, const TSharedPtr<FJsonObject>& StepPayload, const FString& Guid,
                        const FString& StepId, const TSharedPtr<FJsonObject>& Entry, FString& OutErrorCode)
{
    TMap<FString, TSharedPtr<FJsonValue>> Set;
    if (const TSharedPtr<FJsonValue> Expression = StepPayload->TryGetField(TEXT("expression"))) Set.Add(TEXT("expression"), Expression);
    const TSharedPtr<FJsonObject>* Properties = nullptr;
    if (StepPayload->TryGetObjectField(TEXT("properties"), Properties))
    {
        for (const auto& Each : (*Properties)->Values) Set.Add(FString(*Each.Key), Each.Value);
    }
    for (const TPair<FString, TSharedPtr<FJsonValue>>& Each : Set)
    {
        FString Unused;
        const TSharedPtr<FJsonObject> Payload = NodeStepPayload(StepPayload, Guid);
        Payload->SetStringField(TEXT("propertyName"), Each.Key);
        Payload->SetField(TEXT("propertyValue"), Each.Value);
        const FMcpCapturedResponse Reply = RunStep(Parent, Payload, TEXT("set_node_property"), StepId + TEXT(".") + Each.Key, Unused);
        if (!Reply.bSuccess)
        {
            OutErrorCode = Reply.ErrorCode.IsEmpty() ? OutErrorCode : Reply.ErrorCode;
            return Each.Key + TEXT(": ") + Reply.Message;
        }
        CopyStepFields(Reply, Entry);
    }
    return FString();
}

// One pin's literal; the literal it actually stored into Applied when that differs.
FString SetOnePinDefault(const FActionContext& Parent, const TSharedPtr<FJsonObject>& Payload, const FString& Pin,
                         const TSharedPtr<FJsonValue>& Value, const FString& StepId, const TSharedPtr<FJsonObject>& Applied)
{
    Payload->SetStringField(TEXT("pinName"), Pin);
    Payload->SetField(TEXT("propertyValue"), Value);
    FString Unused;
    const FMcpCapturedResponse Reply = RunStep(Parent, Payload, TEXT("set_pin_default_value"), StepId + TEXT(".") + Pin, Unused);
    if (!Reply.bSuccess)
    {
        return FString::Printf(TEXT("pinDefaults.%s: %s"), *Pin, *Reply.Message);
    }
    FString AppliedValue;
    if (Reply.Result.IsValid() && Reply.Result->TryGetStringField(TEXT("appliedValue"), AppliedValue) && McpAppliedValueDiffers(Value, AppliedValue))
    {
        Applied->SetStringField(Pin, AppliedValue);
    }
    return FString();
}

// pinDefaults on a create step: {"InString": "Hi"} sets each pin on the new node and reports, per pin, the literal
// the pin actually stored. A pin that is still a wildcard (Array_Set's Item before its array is wired) takes no
// literal yet: it is set after the batch's last step, once its links have typed it.
FString ApplyPinDefaults(const FActionContext& Parent, FBatchState& State, int32 Index, const TSharedPtr<FJsonObject>& StepPayload,
                         const TSharedPtr<FJsonObject>& Step, const FString& Guid, const FString& StepId,
                         const TSharedPtr<FJsonObject>& Entry)
{
    const TSharedPtr<FJsonObject>* Defaults = nullptr;
    if (!Step->TryGetObjectField(TEXT("pinDefaults"), Defaults)) return FString();
    // Only a pin that stored something other than its literal is named.
    TSharedPtr<FJsonObject> Applied = MakeShared<FJsonObject>();
    const UEdGraphNode* Node = FindBatchNode(Parent.Blueprint, Guid);
    for (const auto& Pair : (*Defaults)->Values)
    {
        const FString PairKey(*Pair.Key);
        const UEdGraphPin* Pin = Node ? Node->FindPin(PairKey) : nullptr;
        if (Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard && Index < State.Steps->Num() - 1)
        {
            State.Deferred.Add({Index, Guid, PairKey, StepId, NodeStepPayload(StepPayload, Guid), Pair.Value, Entry});
            continue;
        }
        const FString Error = SetOnePinDefault(Parent, NodeStepPayload(StepPayload, Guid), PairKey, Pair.Value, StepId, Applied);
        if (!Error.IsEmpty()) return Error;
    }
    if (Applied->Values.Num() > 0) Entry->SetObjectField(TEXT("pinDefaults"), Applied);
    return FString();
}

// After the last step: the wildcard pins' literals, each stored literal that differs reported in the pinDefaults of
// the row of the step that made its node (so two nodes' Item pins never meet), and a failure laid on that step.
FString ApplyDeferredDefaults(const FActionContext& Parent, FBatchState& State)
{
    for (const FBatchState::FDeferredDefault& D : State.Deferred)
    {
        const TSharedPtr<FJsonObject>* Own = nullptr;
        const TSharedPtr<FJsonObject> Applied = D.Entry->TryGetObjectField(TEXT("pinDefaults"), Own) ? *Own : MakeShared<FJsonObject>();
        const FString Error = SetOnePinDefault(Parent, D.Payload, D.Pin, D.Value, D.StepId, Applied);
        if (!Error.IsEmpty())
        {
            State.FailedIndex = D.Index;
            return Error + TEXT(" (set once the batch's links typed it, after its last step)");
        }
        if (Applied->Values.Num() > 0) D.Entry->SetObjectField(TEXT("pinDefaults"), Applied);
    }
    State.Deferred.Reset();
    return FString();
}
} // namespace

namespace
{
FString RunOneBatchStep(const FActionContext& Context, FBatchState& State,
                        const TSharedPtr<FJsonValue>& StepValue, int32 Index,
                        const TSharedPtr<FJsonObject>& Entry, const TSharedPtr<FJsonObject>& NodeIds,
                        FString& OutErrorCode)
{
    OutErrorCode = TEXT("INVALID_OPERATION");
    const TSharedPtr<FJsonObject>* StepPtr = nullptr;
    FString Edit;
    if (!StepValue.IsValid() || !StepValue->TryGetObject(StepPtr) ||
        !(*StepPtr)->TryGetStringField(TEXT("edit"), Edit) || !IsBatchableEdit(Edit))
    {
        return DescribeUnbatchableEdit(Edit);
    }
    const TSharedPtr<FJsonObject> Step = *StepPtr;
    Entry->SetStringField(TEXT("edit"), Edit);
    FString Alias;
    if (Step->TryGetStringField(TEXT("id"), Alias)) Entry->SetStringField(TEXT("id"), Alias);
    const TSharedPtr<FJsonObject> Payload = BuildStepPayload(Context.Payload, Step, Edit);
    FString Error;
    if (!ResolveStepAliases(State, Payload, Error))
    {
        return Error;
    }
    const FString StepId = FString::Printf(TEXT("%s#step%d"), *Context.RequestId, Index);
    FString Pins;
    const FMcpCapturedResponse Reply = RunPlacedStep(Context, State, Payload, Edit, StepId, Pins);
    CopyStepFields(Reply, Entry);
    // A pin or node property that stored the literal asked for answers nothing new; one that changed it stays named.
    FString AppliedValue;
    if (Entry->TryGetStringField(TEXT("appliedValue"), AppliedValue) &&
        !McpAppliedValueDiffers(Step->HasField(TEXT("propertyValue")) ? Step->TryGetField(TEXT("propertyValue"))
                                                                       : Step->TryGetField(TEXT("value")), AppliedValue))
    {
        Entry->RemoveField(TEXT("appliedValue"));
    }
    if (!Reply.bSuccess)
    {
        OutErrorCode = Reply.ErrorCode.IsEmpty() ? TEXT("STEP_FAILED") : Reply.ErrorCode;
        return Reply.bCaptured ? Reply.Message : FString(TEXT("the step sent no reply"));
    }
    FString Guid;
    if (!Reply.Result.IsValid() || !Reply.Result->TryGetStringField(TEXT("nodeGuid"), Guid))
    {
        return FString();
    }
    Entry->SetStringField(TEXT("pins"), Pins);
    OutErrorCode = TEXT("PIN_DEFAULT_FAILED");
    FString DefaultsError = ApplyProperties(Context, Payload, Guid, StepId, Entry, OutErrorCode);
    DefaultsError = DefaultsError.IsEmpty() ? ApplyPinDefaults(Context, State, Index, Payload, Step, Guid, StepId, Entry) : DefaultsError;
    if (!DefaultsError.IsEmpty())
    {
        // A failed step leaves nothing behind. Its node used to stay, so "the
        // steps before it were applied" was not the whole truth, and re-running
        // the batch from this step stacked a second copy of the node.
        // By guid over every graph: a step may target a function graph, not the batch's.
        if (!GetJsonBoolField(Reply.Result, TEXT("reusedExistingNode"), false))
            RemoveNodeWithLiterals(Context.Blueprint, FindBatchNode(Context.Blueprint, Guid));
        Entry->RemoveField(TEXT("nodeGuid"));
        Entry->RemoveField(TEXT("nodeName"));
        // The pins it set, and the pin listing, went with the node; echoing them read as applied.
        Entry->RemoveField(TEXT("pinDefaults"));
        Entry->RemoveField(TEXT("pins"));
        return DefaultsError;
    }
    // A pin default can rebuild the node (a spawn node's Class adds its ExposeOnSpawn pins), and an expression or a
    // property makes the inputs: list the pins it has now.
    if (Step->HasField(TEXT("pinDefaults")) || Step->HasField(TEXT("expression")) || Step->HasField(TEXT("properties")))
    {
        Entry->SetStringField(TEXT("pins"), McpDescribeNodePins(FindBatchNode(Context.Blueprint, Guid)));
    }
    if (!Alias.IsEmpty())
    {
        State.Aliases.Add(Alias, Guid);
        NodeIds->SetStringField(Alias, Guid);
        // add_function also names its return node ("$<id>_return"), a BindEvent step the custom event it wired ("$<id>_event").
        for (const TPair<const TCHAR*, const TCHAR*>& Second : {TPair<const TCHAR*, const TCHAR*>(TEXT("resultNodeGuid"), TEXT("_return")),
                                                                TPair<const TCHAR*, const TCHAR*>(TEXT("eventNodeGuid"), TEXT("_event"))})
        {
            FString SecondGuid;
            if (Reply.Result->TryGetStringField(Second.Key, SecondGuid))
            {
                State.Aliases.Add(Alias + Second.Value, SecondGuid);
                NodeIds->SetStringField(Alias + Second.Value, SecondGuid);
            }
        }
    }
    return FString();
}
} // namespace

FString RunBatchStep(const FActionContext& Context, FBatchState& State,
                     const TSharedPtr<FJsonValue>& StepValue, int32 Index,
                     const TSharedPtr<FJsonObject>& Entry, const TSharedPtr<FJsonObject>& NodeIds,
                     FString& OutErrorCode)
{
    const FMcpHoldCompiles Hold(HoldsCompile(Context, State, Index));
    FString Error = RunOneBatchStep(Context, State, StepValue, Index, Entry, NodeIds, OutErrorCode);
    if (Error.IsEmpty() && !Hold.Held && State.Held.Num() > 0) Error = SettleHeld(Context, State, OutErrorCode);
    if (Error.IsEmpty() && Index == State.Steps->Num() - 1 && State.Deferred.Num() > 0)
    {
        OutErrorCode = TEXT("PIN_DEFAULT_FAILED");
        Error = ApplyDeferredDefaults(Context, State);
    }
    return Error;
}

int32 FailStep(const FBatchState& State, int32 Index, const FString& Error, TArray<TSharedPtr<FJsonValue>>& Results)
{
    const int32 Failed = State.FailedIndex == INDEX_NONE ? Index : State.FailedIndex;
    // operations[Index] itself ran when an earlier step's literal failed after it
    Results[Index]->AsObject()->SetBoolField(TEXT("success"), Failed != Index);
    const TSharedPtr<FJsonValue> Row = Results[Failed];
    Results.RemoveAt(Failed);
    Results.Add(Row);
    Row->AsObject()->SetBoolField(TEXT("success"), false);
    Row->AsObject()->SetStringField(TEXT("error"), Error);
    return Failed;
}

FString DescribeUnbatchableEdit(const FString& Edit)
{
    // A step with an unknown edit (set_pin_default) was told it had none.
    return FString::Printf(TEXT("%s: add_variable, add_function, add_event, add_event_dispatcher, create_node, "
                                "connect_pins, set_pin_default_value, set_node_property or create_reroute_node%s"),
        Edit.IsEmpty() ? TEXT("each step needs `edit`") : *FString::Printf(TEXT("`edit` '%s' is not a step this batch runs"), *Edit),
        Edit == TEXT("arrange_nodes") ? TEXT(". The batch already moves each node it places without posX and posY "
                                             "beside a node it is wired to.")
        // Recorded runs sent it as a batch step, then dropped edit altogether: the batch makes the same nodes.
        : Edit == TEXT("create_struct_make_break_nodes") ? TEXT(". In a batch, create_node with nodeType MakeStruct or "
                                                                "BreakStruct and structPath makes the same node.")
                                      : TEXT(""));
}

FString DescribeExpressionStep(const UBlueprint* Blueprint, const FJsonObject& Step, TSet<FName>& DeclaredBools)
{
    FString Edit, Name, Type, Expression;
    Step.TryGetStringField(TEXT("edit"), Edit);
    if (Edit == TEXT("add_variable") && Step.TryGetStringField(TEXT("variableName"), Name) &&
        Step.TryGetStringField(TEXT("variableType"), Type) &&
        (Type.Equals(TEXT("Boolean"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("Bool"), ESearchCase::IgnoreCase)))
    {
        DeclaredBools.Add(FName(*Name));
    }
    const bool bCreateWithExpression = Edit == TEXT("create_node") && Step.TryGetStringField(TEXT("expression"), Expression);
    if (!bCreateWithExpression && (Edit != TEXT("set_node_property") || !Step.TryGetStringField(TEXT("propertyName"), Name) ||
        !Name.Equals(TEXT("Expression"), ESearchCase::IgnoreCase) ||
        !Step.TryGetStringField(TEXT("propertyValue"), Expression)))
    {
        return FString();
    }
    // The step itself writes a unary minus as 0 - x, so the pre-check judges that text.
    Expression = McpBlueprintMathExpression::AsNodeTakesIt(Expression);
    const FString Problems = McpBlueprintMathExpression::DescribeProblems(Blueprint, Expression, DeclaredBools);
    return Problems.IsEmpty() ? FString()
                              : FString::Printf(TEXT("The expression '%s' would not compile: %s"), *Expression, *Problems);
}
}

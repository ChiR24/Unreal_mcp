#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "Algo/Find.h"
#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviourNodes.h"
#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "K2Node_FunctionEntry.h"
#include "Domains/BlueprintGraph/McpBPGraphBatchSteps.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPDiag.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

// build_graph: one call that runs a list of graph edits. Wiring one event chain
// used to cost a round trip per node, per link and per pin default; a batch runs
// the SAME single-step handlers in-process (their replies are parked by
// FMcpResponseCaptureRegistry instead of sent), so every step keeps its checks.
// The batch stops at the first failing step and undoes the steps before it: kept,
// a type error at step 5 left two variables and three nodes for the caller to find.
namespace McpBlueprintGraphHandlers
{
namespace GraphBatch
{
namespace
{
// The member steps, each run by the Blueprint domain's own handler.
struct FBatchMemberStep
{
    const TCHAR* Edit;
    bool (*Handler)(const McpBlueprintHandlers::FBlueprintActionContext&);
};
const FBatchMemberStep MemberSteps[] = {
    {TEXT("add_variable"), &McpBlueprintHandlers::HandleBlueprintAddVariable},
    {TEXT("add_function"), &McpBlueprintHandlers::HandleBlueprintAddFunction},
    {TEXT("add_event"), &McpBlueprintHandlers::HandleBlueprintAddEvent},
    {TEXT("add_event_dispatcher"), &McpBlueprintHandlers::HandleBlueprintAddEventDispatcher}};

const FBatchMemberStep* FindMemberStep(const FString& Edit)
{
    return Algo::FindByPredicate(MemberSteps, [&Edit](const FBatchMemberStep& Member) { return Edit == Member.Edit; });
}
} // namespace

// delete_node / break_pin_links stay single calls so each keeps its own consent
// gate. The member steps let one batch declare what its own nodes use: a new
// Blueprint used to cost a call per variable or function before the graph could be built.
bool IsBatchableEdit(const FString& Edit)
{
    return Edit == TEXT("create_node") || Edit == TEXT("connect_pins") ||
           Edit == TEXT("set_pin_default_value") || Edit == TEXT("set_node_property") ||
           Edit == TEXT("create_reroute_node") || FindMemberStep(Edit) != nullptr;
}

bool RunBlueprintMemberStep(const FActionContext& Parent, const FString& Edit, const FString& StepId,
                            const TSharedPtr<FJsonObject>& Payload)
{
    const FBatchMemberStep* Member = FindMemberStep(Edit);
    if (Member)
    {
        Member->Handler(McpBlueprintHandlers::BuildBlueprintActionContext(*Parent.Subsystem, StepId, Edit, Payload,
                                                                         Parent.RequestingSocket));
    }
    return Member != nullptr;
}

UEdGraphNode* FindBatchNode(UBlueprint* Blueprint, const FString& Guid)
{
    FGuid Parsed;
    return Blueprint && FGuid::Parse(Guid, Parsed) ? FBlueprintEditorUtils::GetNodeByGUID(Blueprint, Parsed) : nullptr;
}

// Every function and variable a step names is resolved before any step runs. A
// misspelled name at step 10 used to leave steps 0-9 applied, and the caller had
// to continue the half-built graph by node guid.
FString PrecheckSteps(const FActionContext& Context, const TArray<TSharedPtr<FJsonValue>>& Steps,
                      int32& OutIndex, FString& OutCode)
{
    const bool bWidgetBlueprint = FindObject<UObject>(Context.Blueprint, TEXT("WidgetTree")) != nullptr;
    TSet<FName> Declared, DeclaredBools;
    for (int32 Index = 0; Index < Steps.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Step = nullptr;
        if (!Steps[Index].IsValid() || !Steps[Index]->TryGetObject(Step) || Step == nullptr)
        {
            continue;
        }
        FString Edit, NodeType, Member, MemberClass;
        (*Step)->TryGetStringField(TEXT("edit"), Edit);
        // An edit the batch does not run stopped it at that step, the steps before it applied (an arrange_nodes
        // after 69 steps), so it is refused here with the expressions, before any step runs.
        const bool bRuns = IsBatchableEdit(Edit);
        if (const FString Bad = bRuns ? DescribeExpressionStep(Context.Blueprint, **Step, DeclaredBools)
                                      : DescribeUnbatchableEdit(Edit); !Bad.IsEmpty())
        {
            OutIndex = Index;
            OutCode = bRuns ? TEXT("EXPRESSION_INVALID") : TEXT("INVALID_OPERATION");
            return Bad;
        }
        (*Step)->TryGetStringField(TEXT("nodeType"), NodeType);
        (*Step)->TryGetStringField(TEXT("memberName"), Member);
        if (!(*Step)->TryGetStringField(TEXT("memberClass"), MemberClass))
        {
            (*Step)->TryGetStringField(TEXT("targetClass"), MemberClass);
        }
        if (FindMemberStep(Edit))
        {
            // pinDefaults first: no member action reads it, so the unread-field check below caught it as well and its
            // general refusal (INVALID_ARGUMENT, the fields the action reads) hid this one, which says why.
            if ((*Step)->HasField(TEXT("pinDefaults")))
            {
                OutIndex = Index;
                OutCode = TEXT("INVALID_OPERATION");
                return TEXT("pinDefaults applies to create_node steps; a member step (add_variable, add_function, "
                            "add_event, add_event_dispatcher) makes no node to set pins on.");
            }
            if (const FString Unread = DescribeUnreadMemberKeys(**Step, Edit); !Unread.IsEmpty())
            {
                OutIndex = Index;
                OutCode = TEXT("INVALID_ARGUMENT");
                return Unread;
            }
            // What a later step can name: the variable, function, custom event or dispatcher,
            // under every field the member handlers read (add_function and add_event_dispatcher
            // also take name or memberName).
            Declared.Add(FName(*McpGetFirstStringField(*Step, {TEXT("variableName"), TEXT("functionName"),
                                                                TEXT("customEventName"), TEXT("eventName"),
                                                                TEXT("dispatcherName"), TEXT("name"),
                                                                TEXT("memberName")})));
            // And add_function's local variables, which its body's steps read and write by name.
            AddDeclaredLocalVariables(**Step, Declared);
            continue;
        }
        // A custom event a create_node step makes is as callable by a later step as one add_event declares: the
        // batch that created ShowSaved and then called it was refused with FUNCTION_NOT_FOUND before anything ran.
        if (Edit == TEXT("create_node") && (NodeType.Equals(TEXT("CustomEvent"), ESearchCase::IgnoreCase) ||
                                            NodeType.Equals(TEXT("K2Node_CustomEvent"), ESearchCase::IgnoreCase)))
        {
            Declared.Add(FName(*McpGetFirstStringField(*Step, {TEXT("customEventName"), TEXT("eventName"),
                                                                TEXT("memberName")})));
            continue;
        }
        if (Edit != TEXT("create_node") || Member.IsEmpty())
        {
            continue;
        }
        OutIndex = Index;
        UClass* ResolvedClass = nullptr;
        FString OwnerClass, OutputClass;
        if (IsCallFunctionType(NodeType) && !(MemberClass.IsEmpty() && Declared.Contains(FName(*Member))) &&
            !ResolveCallNodeFunction(Context.Blueprint, *Step, Member, OwnerClass, OutputClass, ResolvedClass))
        {
            OutCode = TEXT("FUNCTION_NOT_FOUND");
            return DescribeMissingFunction(Context.Blueprint, Member, OwnerClass, ResolvedClass);
        }
        const FName Variable(*Member);
        bool bSetNode = false;
        if (ParseVariableNodeType(NodeType, bSetNode) && MemberClass.IsEmpty() && !bWidgetBlueprint &&
            !Declared.Contains(Variable) && !HasLocalVariable(Context.Blueprint, Variable) &&
            FBlueprintEditorUtils::FindNewVariableIndex(Context.Blueprint, Variable) == INDEX_NONE &&
            !(Context.Blueprint->GeneratedClass && Context.Blueprint->GeneratedClass->FindPropertyByName(Variable)))
        {
            OutCode = TEXT("VARIABLE_NOT_FOUND");
            return DescribeMissingVariable(Context.Blueprint, Member, MemberClass) + TEXT(" No earlier add_variable step declares it.");
        }
        const FString Behaviour = PrecheckBehaviourNode(Context, NodeType, Member, MemberClass, Declared, OutCode,
                                                       GetJsonStringField(*Step, TEXT("pinName")));
        if (!Behaviour.IsEmpty())
        {
            return Behaviour;
        }
    }
    OutIndex = INDEX_NONE;
    return FString();
}

bool RunGraphBatch(FActionContext& Context, int32 MaxSteps, bool bCompile)
{
    const TArray<TSharedPtr<FJsonValue>>* Steps = nullptr;
    if (!Context.Payload->TryGetArrayField(TEXT("operations"), Steps) || Steps->Num() == 0 ||
        Steps->Num() > MaxSteps)
    {
        Context.SendError(FString::Printf(
            TEXT("build_graph needs `operations`: 1-%d steps, each {edit, ...that edit's params}, "
                 "optionally `id` to name a created node for later steps as \"$id\"."),
            MaxSteps), TEXT("INVALID_OPERATIONS"));
        return true;
    }

    // Only build_graph itself dry-runs: the recipes that author through this batch (bCompile false) never do.
    const bool bDryRun = bCompile && GetJsonBoolField(Context.Payload, TEXT("dryRun"), false);
    if (!PassesPrecheck(Context, *Steps, bDryRun))
    {
        return true;
    }
    if (bDryRun)
    {
        // A dry run is a read. SendResponse compiles and saves a Blueprint it finds dirty, so one an earlier call left
        // dirty (an Animation Blueprint fresh from create_animation_blueprint) was compiled, saved and had the undo
        // history cleared by a reply that said nothing ran.
        Context.bDeferCompile = true;
        return AnswerDryRun(Context, *Steps);
    }

    // Author (bCompile false) takes its own snapshot and puts the Blueprint back itself.
    const McpBlueprintBehaviour::FSnapshot Before =
        bCompile ? McpBlueprintBehaviour::TakeSnapshot(Context.Blueprint) : McpBlueprintBehaviour::FSnapshot();
    if (!Before.bRecoveryReady) { Context.SendError(TEXT("Could not preserve the prior graph. No steps ran."), TEXT("BACKUP_FAILED")); return true; }
    FBatchState State;
    State.Steps = Steps;
    for (UEdGraphNode* Existing : Context.TargetGraph->Nodes)
    {
        float Width = 0.0f, Height = 0.0f;
        if (Existing)
        {
            McpGraphLayout::EstimateNodeExtent(*Existing, Width, Height);
            State.OriginX = FMath::Max(State.OriginX, Existing->NodePosX + Width + 240.0f);
            // "$entry" is the graph's own entry node (a Construction Script's
            // exec start), which used to need an inspect_graph call to find.
            if (Existing->IsA<UK2Node_FunctionEntry>()) State.Aliases.Add(TEXT("entry"), Existing->NodeGuid.ToString());
        }
    }

    TArray<TSharedPtr<FJsonValue>> Results;
    TSharedPtr<FJsonObject> NodeIds = MakeShared<FJsonObject>();
    for (int32 Index = 0; Index < Steps->Num(); ++Index)
    {
        TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetNumberField(TEXT("index"), Index);
        FString ErrorCode;
        FString Error;
        {
            // The step's own save is deferred to the one this batch makes below.
            FMcpDeferAssetSaves DeferSave;
            Error = RunBatchStep(Context, State, (*Steps)[Index], Index, Entry, NodeIds, ErrorCode);
        }
        Entry->SetBoolField(TEXT("success"), Error.IsEmpty());
        Results.Add(MakeShared<FJsonValueObject>(Entry));
        if (Error.IsEmpty()) continue;
        const int32 Failed = FailStep(State, Index, Error, Results);
        // Author (bCompile false) puts the Blueprint back itself and reads every step's result.
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        const FString Outcome = bCompile ? McpBlueprintBehaviour::UndoBatch(Context.Blueprint, Before, *Steps, Results, Details)
                                         : FString(TEXT("Its caller undoes the steps before it."));
        Details->SetArrayField(TEXT("results"), Results);
        if (bCompile && !Details->GetBoolField(TEXT("rolledBack"))) ErrorCode = TEXT("ROLLBACK_INCOMPLETE"); else Details->SetNumberField(TEXT("succeeded"), 0);
        Details->SetNumberField(TEXT("failedIndex"), Failed);
        // The outcome first: the message is cut at 512 characters, and the step's own error is in results.
        Context.SendErrorWithDetails(FString::Printf(TEXT("build_graph stopped at operations[%d]. %s %s"), Failed,
                                                     *Outcome, *Error), ErrorCode, Details);
        return true;
    }

    SettleAutoPlacedNodes(Context.Blueprint, State);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    McpSetBatchSteps(Result, Results, NodeIds);
    Result->SetNumberField(TEXT("succeeded"), Results.Num());
    // A step's warning (a Target pin now holding two objects) sat in results[], where no receipt check looks.
    TArray<TSharedPtr<FJsonValue>> Warnings;
    for (const TSharedPtr<FJsonValue>& Value : Results)
    {
        const TArray<TSharedPtr<FJsonValue>>* StepWarnings = nullptr;
        if (Value->AsObject()->TryGetArrayField(TEXT("warnings"), StepWarnings))
        {
            for (const TSharedPtr<FJsonValue>& Warning : *StepWarnings)
            {
                Warnings.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("operations[%d]: %s"),
                    static_cast<int32>(Value->AsObject()->GetNumberField(TEXT("index"))), *Warning->AsString())));
            }
        }
    }
    if (!Warnings.IsEmpty()) Result->SetArrayField(TEXT("warnings"), Warnings);
    // Every step ran, so the Blueprint changed. The compile below leaves it clean, which the reply funnel
    // reads as "unchanged", so the batch says it itself: the receipt then names and lists the Blueprint.
    Context.NameBlueprint(Result, /*bChanged=*/true);
    if (!bCompile)
    {
        // The caller compiles and saves once its own work is done.
        Context.bDeferCompile = true;
        Context.SendResponse(FString::Printf(TEXT("Ran %d graph operations."), Results.Num()), Result);
        return true;
    }
    FString FirstError;
    const bool bCompiled = McpCompileBlueprintWithDiagnostics(Context.Blueprint, Result, FirstError, 12);
    if (!bCompiled && Before.bCompiled) {
        const bool bRestored = McpBlueprintBehaviour::Detail::Restore(Context.Blueprint, Before, Result) == 0;
        Result->SetBoolField(TEXT("saved"), false);
        if (bRestored) Result->SetNumberField(TEXT("succeeded"), 0);
        Context.SendErrorWithDetails(TEXT("Compilation failed; the batch was not saved. ") + FirstError,
            bRestored ? TEXT("COMPILE_FAILED") : TEXT("ROLLBACK_INCOMPLETE"), Result);
        return true;
    }
    Context.bDeferCompile = true;
    Result->SetBoolField(TEXT("saved"), bCompiled && SaveLoadedAssetThrottled(Context.Blueprint));
    if (bCompiled) McpMaterialUsage::EnsureRunTimeUses(Context.Blueprint, true, *Result);  // a Set Material given a skeletal mesh at run time
    // A compile with warnings said only "the blueprint compiles" over a node the compiler pruned, which never runs.
    const FString Warned = Result->HasField(TEXT("warnings")) ? FString(TEXT(", with warnings (see the receipt's warnings)"))
                                                              : FString();
    Context.SendResponse(bCompiled
        ? FString::Printf(TEXT("Ran %d graph operations; the blueprint compiles%s."), Results.Num(), *Warned)
        : FString::Printf(TEXT("Ran %d graph operations. WARNING: the blueprint does not compile: %s"),
                          Results.Num(), FirstError.IsEmpty() ? TEXT("no compiler message") : *FirstError),
        Result);
    return true;
}
} // namespace GraphBatch

bool HandleGraphBatchAction(FActionContext& Context)
{
    return Context.SubAction == TEXT("build_graph") &&
           GraphBatch::RunGraphBatch(Context, GraphBatch::MaxBatchSteps, /*bCompile=*/true);
}
}

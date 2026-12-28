#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileError.h"
#include "Foundation/McpOwnTransaction.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"

namespace McpAnimationAuthoring {

namespace {
// The rows of Params[List] put into the machine: what each is warned of, and the state the machine starts in, go up to the whole answer.
// Put says why one cannot be, in Error; the rows after it are left. How many there were.
template <typename TPut>
int32 PutRows(const TSharedPtr<FJsonObject>& Params, const TCHAR* List, const TSharedPtr<FJsonObject>& Response, const FString& Error, TPut Put)
{
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    Params->TryGetArrayField(List, Rows);
    for (int32 At = 0; Rows && At < Rows->Num() && Error.IsEmpty(); ++At)
    {
        const TSharedPtr<FJsonObject>* Row = nullptr;
        if ((*Rows)[At]->TryGetObject(Row))
        {
            const TSharedPtr<FJsonObject> Answer = MakeShared<FJsonObject>();
            Put(*Row, Answer);
            const TArray<TSharedPtr<FJsonValue>>* Warnings = nullptr;
            if (Answer->TryGetArrayField(TEXT("warnings"), Warnings))
            {
                McpHandlerUtils::AppendWarnings(Response, *Warnings);
            }
            FString Entry;
            if (Answer->TryGetStringField(TEXT("entryState"), Entry))
            {
                Response->SetStringField(TEXT("entryState"), Entry);
            }
        }
    }
    return Rows ? Rows->Num() : 0;
}

// The variables of the Blueprint that its state machines read and no graph of it sets: a rule on such a one never changes its answer.
TArray<FString> NeverSet(const UAnimBlueprint& AnimBP)
{
    TArray<UEdGraph*> Graphs;
    AnimBP.GetAllGraphs(Graphs);
    TSet<FName> Read, Set;
    for (const UEdGraph* Graph : Graphs)
    {
        for (const UEdGraphNode* Node : Graph->Nodes)
        {
            const UK2Node_VariableGet* const Get = Graph->GetTypedOuter<UAnimationStateMachineGraph>() ? Cast<UK2Node_VariableGet>(Node) : nullptr;
            const UK2Node_VariableSet* const Put = Cast<UK2Node_VariableSet>(Node);
            Read.Add(Get ? Get->GetVarName() : NAME_None);
            Set.Add(Put ? Put->GetVarName() : NAME_None);
        }
    }
    TArray<FString> Names;
    for (const FBPVariableDescription& Each : AnimBP.NewVariables)
    {
        if (Read.Contains(Each.VarName) && !Set.Contains(Each.VarName))
        {
            Names.Add(Each.VarName.ToString());
        }
    }
    return Names;
}
} // namespace

// add_state_machine and create_state_machine: a machine in the AnimGraph with the states and transitions the call lists, on the Output
// Pose unless something else is there. A machine of that name that stands already takes what it lacks.
TSharedPtr<FJsonObject> HandleBlueprintStateMachineActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response)
{
    if (SubAction != TEXT("add_state_machine") && SubAction != TEXT("create_state_machine"))
    {
        return nullptr;
    }
    const FString BlueprintPath = NormalizeAnimPath(GetJsonStringField(Params, TEXT("blueprintPath"), TEXT("")));
    FString Name = GetJsonStringField(Params, TEXT("stateMachineName"));
    Name = Name.IsEmpty() ? GetJsonStringField(Params, TEXT("machineName")) : Name;
    Name = Name.IsEmpty() ? FString(TEXT("StateMachine")) : Name;
    UEdGraph* AnimGraph = nullptr;
    UAnimBlueprint* AnimBP = LoadAnimBlueprintOrFail(BlueprintPath, Response, &AnimGraph);
    if (!AnimBP)
    {
        return Response;
    }
    FString Error, Code;
    UAnimGraphNode_StateMachine* Machine = FindStateMachineNode(AnimGraph, Name);
    const bool bThere = Machine != nullptr;
    if (!Machine)
    {
        Machine = CreateStateMachineNode(*AnimGraph, Name, static_cast<int32>(GetJsonNumberField(Params, TEXT("positionX"), -600)),
                                         static_cast<int32>(GetJsonNumberField(Params, TEXT("positionY"), 0)), Error, Code);
    }
    UAnimationStateMachineGraph* const Graph = Machine ? Cast<UAnimationStateMachineGraph>(Machine->EditorStateMachineGraph) : nullptr;
    if (!Graph)
    {
        ANIM_ERROR_RESPONSE(Error.IsEmpty() ? FString(TEXT("Invalid state machine graph")) : Error, Code.IsEmpty() ? FString(TEXT("INVALID_GRAPH")) : Code);
    }

    const int32 States = PutRows(Params, TEXT("states"), Response, Error, [&](const TSharedPtr<FJsonObject>& Row, const TSharedPtr<FJsonObject>& Answer)
    {
        PutState(*Graph, GetJsonStringField(Row, TEXT("name")), Row, Answer, Error, Code);
    });
    TArray<FString> Ways;
    PutRows(Params, TEXT("transitions"), Response, Error, [&](const TSharedPtr<FJsonObject>& Row, const TSharedPtr<FJsonObject>& Answer)
    {
        const FString From = GetJsonStringField(Row, TEXT("sourceState")), To = GetJsonStringField(Row, TEXT("targetState"));
        bool bChanged = false;
        if (PutTransition(*Graph, *AnimBP, From, To, Row, Answer, Error, Code, bChanged))
        {
            const FString Rule = GetJsonStringField(Answer, TEXT("condition"), GetJsonBoolField(Row, TEXT("automaticRule"), false) ? TEXT("when the animation ends") : TEXT("no rule"));
            Ways.Add(FString::Printf(TEXT("%s -> %s: %s"), *From, *To, *Rule));
        }
    });
    if (!Error.IsEmpty())
    {
        ANIM_ERROR_RESPONSE(Error + TEXT(" Nothing was changed."), Code);
    }

    const bool bWired = WireToOutputPose(*AnimGraph, *Machine, Params, Response);
    Response->SetStringField(TEXT("blueprintPath"), BlueprintPath);
    Response->SetStringField(TEXT("machineName"), Machine->GetStateMachineName());
    if (bThere)
    {
        Response->SetBoolField(TEXT("existingAsset"), true);
    }
    if (bThere && !bWired && States == 0 && Ways.Num() == 0)
    {
        McpHandlerUtils::MarkNoAssetsChanged(Response);
        ANIM_SUCCESS_RESPONSE(FString::Printf(TEXT("State machine '%s' already exists in %s"), *Name, *BlueprintPath));
        return Response;
    }
    TArray<FString> Names;
    for (const UEdGraphNode* Node : Graph->Nodes)
    {
        const UAnimStateNode* const State = Cast<UAnimStateNode>(Node);
        if (State)
        {
            Names.Add(State->GetStateName());
        }
    }
    Response->SetArrayField(TEXT("states"), McpHandlerUtils::ToJsonStringArray(Names));
    if (Ways.Num() > 0)
    {
        Response->SetArrayField(TEXT("transitions"), McpHandlerUtils::ToJsonStringArray(Ways));
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(AnimBP);
    // A machine that has its states is whole, so the compiler has its say here and not at the next Play.
    if (Names.Num() > 0)
    {
        FString CompileError;
        const bool bCompiled = McpCompileBlueprintWithError(AnimBP, CompileError);
        Response->SetBoolField(TEXT("compiled"), bCompiled);
        McpHandlerUtils::AppendWarning(Response, bCompiled ? FString() : FString::Printf(TEXT("%s does not compile now, so nothing it plays shows: %s"), *AnimBP->GetName(), *CompileError));
        const FString Still = FString::Join(NeverSet(*AnimBP), TEXT(", "));
        McpHandlerUtils::AppendWarning(Response, Still.IsEmpty() ? FString() : FString::Printf(TEXT("Nothing in %s sets %s, so what the machine reads of it never changes: set it on Event Blueprint Update "
            "Animation, from TryGetPawnOwner (manage_blueprint write_graph_from_code), unless the character sets it."), *AnimBP->GetName(), *Still));
    }
    SaveAnimAssetAndReport(AnimBP, GetJsonBoolField(Params, TEXT("save"), true), Response);
    ANIM_SUCCESS_RESPONSE(FString::Printf(TEXT("State machine '%s' %s in %s"), *Name, bThere ? TEXT("completed") : TEXT("made"), *BlueprintPath));
    return Response;
}

} // namespace McpAnimationAuthoring

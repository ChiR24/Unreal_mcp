#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "Domains/BlueprintGraph/McpBPGraphBatchSteps.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "K2Node_FunctionEntry.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

// What build_graph checks before a step runs: the payload each step is sent, with its "$id" references resolved
// (moved here from McpBPGraphBatchSteps.cpp), the pre-check's refusal, and dryRun, which makes every check a run can
// make up front and runs nothing.
namespace McpBlueprintGraphHandlers::GraphBatch
{
namespace
{
// "from": "$event.then" is shorthand for fromNodeId "$event" + fromPinName "then". A "from" with no pin in it names the
// node alone, its pin in fromPinName (a guid there with fromPinName "then" was read as no node at all, NODE_NOT_FOUND '').
void ExpandEndpoint(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Key,
                    const TCHAR* NodeField, const TCHAR* PinField)
{
    FString Endpoint;
    FString Node;
    FString Pin;
    if (!Payload->TryGetStringField(Key, Endpoint))
    {
        return;
    }
    if (Endpoint.Split(TEXT("."), &Node, &Pin))
    {
        Payload->SetStringField(NodeField, Node);
        Payload->SetStringField(PinField, Pin);
    }
    else if (!Payload->HasField(NodeField))
    {
        Payload->SetStringField(NodeField, Endpoint);
    }
}

// The fields of a step that name a node: a run resolves a "$id" in them, a dry run also checks a guid in them.
const TCHAR* const NodeRefFields[] = {TEXT("fromNodeId"), TEXT("toNodeId"), TEXT("nodeId"),
                                     TEXT("nodeGuid"), TEXT("sourceNode"), TEXT("targetNode")};

// The ids a step leaves for later ones, as the run registers them from the step's reply: a node-making step's id,
// an add_function's "<id>_return" when it declares outputs, a BindEvent's "<id>_event".
void NoteStepIds(FBatchState& State, const FJsonObject& Step, const FString& Edit, const int32 Index)
{
    FString Id;
    const bool bMakesNode = Edit == TEXT("create_node") || Edit == TEXT("create_reroute_node") ||
                            Edit == TEXT("add_function") || Edit == TEXT("add_event");
    if (!bMakesNode || !Step.TryGetStringField(TEXT("id"), Id) || Id.IsEmpty())
    {
        return;
    }
    const FString Made = FString::Printf(TEXT("operations[%d]"), Index); // not a guid, so no node lookup follows it
    State.Aliases.Add(Id, Made);
    const TArray<TSharedPtr<FJsonValue>>* Outputs = nullptr;
    if (Edit == TEXT("add_function") && Step.TryGetArrayField(TEXT("outputs"), Outputs) && Outputs->Num() > 0)
    {
        State.Aliases.Add(Id + TEXT("_return"), Made);
    }
    FString NodeType;
    if (Step.TryGetStringField(TEXT("nodeType"), NodeType) && NodeType.Equals(TEXT("BindEvent"), ESearchCase::IgnoreCase))
    {
        State.Aliases.Add(Id + TEXT("_event"), Made);
    }
}
} // namespace

// The step's own fields over the batch's shared ones (blueprintPath; RunStep settles a graphName the step leaves out).
TSharedPtr<FJsonObject> BuildStepPayload(const TSharedPtr<FJsonObject>& Batch,
                                         const TSharedPtr<FJsonObject>& Step, const FString& Edit)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    for (const auto& Pair : Batch->Values)
    {
        const FString PairKey(*Pair.Key);
        if (PairKey != TEXT("operations") && PairKey != TEXT("graphName"))
        {
            Out->SetField(PairKey, Pair.Value);
        }
    }
    for (const auto& Pair : Step->Values)
    {
        const FString PairKey(*Pair.Key);
        // One Blueprint per batch: the pre-check, compile and save all use the
        // batch's, so a step naming another would edit it and never save it.
        if (PairKey != TEXT("blueprintPath"))
        {
            Out->SetField(PairKey, Pair.Value);
        }
    }
    Out->SetStringField(TEXT("subAction"), Edit);
    ExpandEndpoint(Out, TEXT("from"), TEXT("fromNodeId"), TEXT("fromPinName"));
    ExpandEndpoint(Out, TEXT("to"), TEXT("toNodeId"), TEXT("toPinName"));
    return Out;
}

TSharedPtr<FJsonObject> NodeStepPayload(const TSharedPtr<FJsonObject>& StepPayload, const FString& Guid)
{
    TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    for (const TCHAR* Key : {TEXT("blueprintPath"), TEXT("graphName")})
    {
        FString Value;
        if (StepPayload->TryGetStringField(Key, Value)) Payload->SetStringField(Key, Value);
    }
    Payload->SetStringField(TEXT("nodeId"), Guid);
    return Payload;
}

// "$name" -> the guid an earlier step created under `id: "name"`.
bool ResolveStepAliases(const FBatchState& State, const TSharedPtr<FJsonObject>& Payload,
                        FString& OutError)
{
    for (const TCHAR* Field : NodeRefFields)
    {
        FString Ref;
        if (!Payload->TryGetStringField(Field, Ref) || !Ref.StartsWith(TEXT("$")))
        {
            continue;
        }
        const FString* Guid = State.Aliases.Find(Ref.RightChop(1));
        if (Guid == nullptr)
        {
            TArray<FString> Known;
            State.Aliases.GenerateKeyArray(Known);
            const FString KnownList = Known.Num() > 0 ? FString::Join(Known, TEXT(", ")) : FString(TEXT("<none>"));
            // Seen in recorded runs: an alias from the caller's previous batch, and $entry in an event graph.
            OutError = FString::Printf(TEXT("%s '%s' names no earlier step of this batch (an alias does not carry over from "
                                            "another call: use that node's id from its reply%s). Aliases defined so far: %s."),
                                       Field, *Ref,
                                       Ref == TEXT("$entry") ? TEXT("; $entry exists only in a function or Construction Script "
                                                                    "graph, so an event graph starts from an event") : TEXT(""),
                                       *KnownList);
            return false;
        }
        Payload->SetStringField(Field, *Guid);
    }
    return true;
}

bool PassesPrecheck(const FActionContext& Context, const TArray<TSharedPtr<FJsonValue>>& Steps, const bool bDryRun)
{
    int32 BadIndex = INDEX_NONE;
    FString BadCode;
    const FString Precheck = PrecheckSteps(Context, Steps, BadIndex, BadCode);
    if (Precheck.IsEmpty())
    {
        return true;
    }
    TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
    Details->SetNumberField(TEXT("succeeded"), 0);
    Details->SetNumberField(TEXT("failedIndex"), BadIndex);
    if (bDryRun)
    {
        Details->SetBoolField(TEXT("dryRun"), true);
    }
    Context.SendErrorWithDetails(FString::Printf(
        TEXT("build_graph checked every step before running any: operations[%d] would fail. %s "
             "Nothing was applied."), BadIndex, *Precheck), BadCode, Details);
    return false;
}

bool AnswerDryRun(const FActionContext& Context, const TArray<TSharedPtr<FJsonValue>>& Steps)
{
    // The pre-check passed. Every "$id" is resolved as the run resolves it, against the ids of the steps before it
    // ("$entry" is the graph's own entry node), and every node named by guid must be in the Blueprint.
    FBatchState State;
    for (const UEdGraphNode* Node : Context.TargetGraph->Nodes)
    {
        if (Node && Node->IsA<UK2Node_FunctionEntry>())
        {
            State.Aliases.Add(TEXT("entry"), Node->NodeGuid.ToString());
        }
    }
    TArray<TSharedPtr<FJsonValue>> Problems;
    const auto Problem = [&Problems](const int32 Index, const FString& Edit, const TCHAR* Code, const FString& Error)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("index"), Index);
        Row->SetStringField(TEXT("edit"), Edit);
        Row->SetStringField(TEXT("errorCode"), Code);
        Row->SetStringField(TEXT("error"), Error);
        Problems.Add(MakeShared<FJsonValueObject>(Row));
    };
    int32 WouldCreate = 0;
    for (int32 Index = 0; Index < Steps.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Step = nullptr;
        FString Edit;
        if (!Steps[Index].IsValid() || !Steps[Index]->TryGetObject(Step) || !Step || !(*Step)->TryGetStringField(TEXT("edit"), Edit))
        {
            Problem(Index, Edit, TEXT("INVALID_OPERATION"), DescribeUnbatchableEdit(Edit));
            continue;
        }
        const TSharedPtr<FJsonObject> Payload = BuildStepPayload(Context.Payload, *Step, Edit);
        FString Error;
        if (!ResolveStepAliases(State, Payload, Error))
        {
            Problem(Index, Edit, TEXT("INVALID_OPERATION"), Error);
        }
        for (const TCHAR* Field : NodeRefFields)
        {
            FString Ref;
            FGuid Guid;
            if (Payload->TryGetStringField(Field, Ref) && FGuid::Parse(Ref, Guid) && !FindBatchNode(Context.Blueprint, Ref))
            {
                Problem(Index, Edit, TEXT("NODE_NOT_FOUND"), FString::Printf(TEXT("%s '%s' is no node of the Blueprint."), Field, *Ref));
            }
        }
        NoteStepIds(State, **Step, Edit, Index);
        WouldCreate += Edit == TEXT("create_node") || Edit == TEXT("create_reroute_node") ? 1 : 0;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetBoolField(TEXT("dryRun"), true);
    Result->SetNumberField(TEXT("checked"), Steps.Num());
    if (Problems.Num() > 0)
    {
        const TSharedPtr<FJsonObject> First = Problems[0]->AsObject();
        const int32 FirstIndex = static_cast<int32>(First->GetNumberField(TEXT("index")));
        Result->SetNumberField(TEXT("failedIndex"), FirstIndex);
        Result->SetArrayField(TEXT("problems"), Problems);
        Context.SendErrorWithDetails(FString::Printf(TEXT("build_graph dryRun: %d step(s) would fail, first operations[%d]: %s "
            "Nothing ran."), Problems.Num(), FirstIndex, *First->GetStringField(TEXT("error"))),
            First->GetStringField(TEXT("errorCode")), Result);
        return true;
    }
    Result->SetNumberField(TEXT("wouldCreate"), WouldCreate);
    Context.SendResponse(FString::Printf(TEXT("build_graph dryRun: all %d steps pass the checks a run makes before it "
        "starts (members, functions, variables, expressions, $id references, nodes named by guid); the pins of the "
        "nodes it would create are checked only when it runs. Nothing ran."), Steps.Num()), Result);
    return true;
}

FString DescribeUnreadMemberKeys(const FJsonObject& Step, const FString& Edit)
{
    // A member step runs through its own action's handler, which reads only its own fields: an
    // add_variable step with objectClass: AnimMontage made a plain Object variable and said nothing,
    // and the first wire from it into a montage pin failed many steps later. The action's catalog
    // record lists what it reads; the batch adds its own step fields.
    const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
    const FMcpCapabilityRecord* Record = Store.IsReady() ? Store.FindByParentAction(TEXT("manage_blueprint"), Edit) : nullptr;
    const TSharedPtr<FJsonObject>* Properties = nullptr;
    if (!Record || !Record->InputSchema.IsValid() || !Record->InputSchema->TryGetObjectField(TEXT("properties"), Properties) ||
        (*Properties)->Values.Num() == 0)
    {
        return FString();
    }
    // The record is a family's (add_function and add_event are one): a field only another member reads is dropped by this
    // one. An add_event with inputs, add_function's word for parameters, made an event without any and said nothing.
    const FString* Member = Record->DispatchByActions.FindKey(Edit);
    const auto IsRead = [Record, Member, Properties](const FString& Key)
    {
        const TArray<FString>* By = Member ? Record->DispatchByDeclaredBy.Find(Key) : nullptr;
        return (*Properties)->HasField(Key) && (!By || By->Contains(*Member));
    };
    static const TSet<FString> BatchFields = {TEXT("edit"), TEXT("id"), TEXT("graphName"), TEXT("posX"), TEXT("posY"),
                                              TEXT("name"), TEXT("memberName"), TEXT("dispatcherName")};
    TArray<FString> Unread;
    for (const auto& Field : Step.Values)
    {
        const FString Key(Field.Key);
        if (!BatchFields.Contains(Key) && !IsRead(Key) && Key != TEXT("blueprintPath"))
        {
            Unread.Add(Key);
        }
    }
    if (Unread.Num() == 0)
    {
        return FString();
    }
    TArray<FString> Reads;
    for (const auto& Field : (*Properties)->Values)
    {
        if (FString(Field.Key) != TEXT("blueprintPath") && IsRead(FString(Field.Key))) Reads.Add(FString(Field.Key));
    }
    Reads.Sort();
    return FString::Printf(TEXT("the %s step does not read %s, so it would be dropped. It reads: %s.%s"), *Edit,
        *FString::Join(Unread, TEXT(", ")), *FString::Join(Reads, TEXT(", ")),
        Edit == TEXT("add_variable") && Unread.Contains(TEXT("objectClass"))
            ? TEXT(" An object variable takes its class as variableType itself (AnimMontage, or Object:/Script/Engine.AnimMontage).")
            : TEXT(""));
}
} // namespace McpBlueprintGraphHandlers::GraphBatch

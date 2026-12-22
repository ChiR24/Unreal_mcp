// Snapshot and rollback for McpBlueprintBehaviour::Author. Rollback is snapshot-
// based, not undo-based: member steps compile, and a compile can reset the
// editor's undo buffer (McpCompileBlueprintWithDiagnostics).
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/TimelineTemplate.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPDiag.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpOwnTransaction.h"
#include "K2Node_Timeline.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpBlueprintBehaviour
{
namespace
{
TArray<UEdGraph*> SnapshotMemberGraphs(UBlueprint* Blueprint)
{
    TArray<UEdGraph*> Graphs(Blueprint->FunctionGraphs);
    Graphs.Append(Blueprint->DelegateSignatureGraphs);
    Graphs.Append(Blueprint->UbergraphPages);
    return Graphs;
}

UEdGraphPin* SnapshotPin(const TMap<FGuid, UEdGraphNode*>& Live, const FGuid& NodeGuid, const FGuid& PinId)
{
    UEdGraphNode* const* Node = Live.Find(NodeGuid);
    if (!Node)
    {
        return nullptr;
    }
    for (UEdGraphPin* Pin : (*Node)->Pins)
    {
        if (Pin && Pin->PinId == PinId)
        {
            return Pin;
        }
    }
    return nullptr;
}

void SnapshotNode(UEdGraphNode& Node, FSnapshot& Out)
{
    Out.NodeGuids.Add(Node.NodeGuid);
    FNodeState& State = Out.Nodes.AddDefaulted_GetRef();
    State.NodeGuid = Node.NodeGuid;
    State.Comment = Node.NodeComment;
    State.EnabledState = Node.GetDesiredEnabledState();
    State.bUserSetEnabledState = Node.HasUserSetTheEnabledState();
    State.bCommentBubbleVisible = Node.bCommentBubbleVisible != 0;
    State.Variable = Detail::VariableOf(Node);
    for (UEdGraphPin* Pin : Node.Pins)
    {
        if (!Pin)
        {
            continue;
        }
        FPinState& PinState = Out.Pins.AddDefaulted_GetRef();
        PinState.NodeGuid = Node.NodeGuid;
        PinState.PinId = Pin->PinId;
        PinState.DefaultValue = Pin->DefaultValue;
        PinState.DefaultObject = Pin->DefaultObject.Get();
        PinState.DefaultTextValue = Pin->DefaultTextValue;
        for (UEdGraphPin* Linked : Pin->LinkedTo)
        {
            if (Linked)
            {
                PinState.Links.Emplace(Linked->GetOwningNode()->NodeGuid, Linked->PinId);
            }
        }
    }
}
} // namespace

bool RestoreSnapshot(UBlueprint* Blueprint, const FSnapshot& Before, bool bSave)
{
    if (!Blueprint)
    {
        return false;
    }
    Detail::Restore(Blueprint, Before, MakeShared<FJsonObject>());
    return !bSave || Before.bPackageDirty || SaveLoadedAssetThrottled(Blueprint, true);
}

FSnapshot TakeSnapshot(UBlueprint* Blueprint)
{
    FSnapshot Out;
    if (!Blueprint)
    {
        return Out;
    }
    if (Blueprint->Status == BS_Dirty || Blueprint->Status == BS_Unknown)
    {
        McpSafeCompileBlueprint(Blueprint);
    }
    Out.bCompiled = Blueprint->Status == BS_UpToDate || Blueprint->Status == BS_UpToDateWithWarnings;
    Out.bPackageDirty = Blueprint->GetOutermost()->IsDirty();
    Out.Variables = Blueprint->NewVariables;
    for (UTimelineTemplate* Template : Blueprint->Timelines)
    {
        Out.Timelines.Add(Template);
    }
    Out.Graphs.Append(SnapshotMemberGraphs(Blueprint));
    if (Blueprint->SimpleConstructionScript)
    {
        Out.ScsNodes.Append(Blueprint->SimpleConstructionScript->GetAllNodes());
    }
    TArray<UEdGraph*> Graphs;
    Blueprint->GetAllGraphs(Graphs);
    for (UEdGraph* Graph : Graphs)
    {
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (Node)
            {
                SnapshotNode(*Node, Out);
            }
        }
    }
    return Out;
}

namespace Detail
{
int32 Restore(UBlueprint* Blueprint, const FSnapshot& Before, const TSharedPtr<FJsonObject>& Report)
{
    // The undo step handed over for the call is taken back whole and no other begins, so a refused call leaves nothing in
    // the history; the snapshot then puts back what is left: everything but the removed nodes, when a compile has reset
    // the history.
    FMcpOwnTransaction::TakeBackHanded(false);
    // By object, not name: a replaced function is a new graph under its old name.
    for (UEdGraph* Graph : SnapshotMemberGraphs(Blueprint))
    {
        if (Graph && !Before.Graphs.Contains(Graph))
        {
            FBlueprintEditorUtils::RemoveGraph(Blueprint, Graph, EGraphRemoveFlags::MarkTransient);
        }
    }
    TMap<FGuid, UEdGraphNode*> Live;
    TArray<UEdGraph*> Graphs;
    Blueprint->GetAllGraphs(Graphs);
    for (UEdGraph* Graph : Graphs)
    {
        // A composite node removed above (a Math Expression) took its own sub-graph out of the Blueprint, and
        // removing that graph's tunnel nodes failed FindBlueprintForNodeChecked: the editor crashed.
        if (!Graph || FBlueprintEditorUtils::FindBlueprintForGraph(Graph) != Blueprint)
        {
            continue;
        }
        for (UEdGraphNode* Node : TArray<UEdGraphNode*>(Graph->Nodes))
        {
            if (Node && !Before.NodeGuids.Contains(Node->NodeGuid))
            {
                // Removing a Timeline node deletes its timeline: unbind one that was there before (edit_timeline keyed
                // it), so only a timeline the batch made goes with the node.
                UK2Node_Timeline* Timeline = Cast<UK2Node_Timeline>(Node);
                if (Timeline && Before.Timelines.Contains(Blueprint->FindTimelineTemplateByVariableName(Timeline->TimelineName)))
                {
                    Timeline->TimelineName = NAME_None;
                }
                FBlueprintEditorUtils::RemoveNode(Blueprint, Node, /*bDontRecompile=*/true);
            }
            else if (Node)
            {
                Live.Add(Node->NodeGuid, Node);
            }
        }
    }
    // A pin added to a node that was already there: the then_N a hook took on an event hub, a case a write gave a kept
    // switch. Pin ids survive node reconstruction, so an id missing from the snapshot is a new pin.
    TSet<FGuid> PinIds;
    for (const FPinState& State : Before.Pins)
    {
        PinIds.Add(State.PinId);
    }
    for (const TPair<FGuid, UEdGraphNode*>& Pair : Live)
    {
        RemoveGrownPins(*Pair.Value, PinIds);
    }
    // Links first: linking a ghost event makes it a real node and clears its
    // comment, and the node states below put that back.
    for (const FPinState& State : Before.Pins)
    {
        UEdGraphPin* Pin = SnapshotPin(Live, State.NodeGuid, State.PinId);
        if (!Pin)
        {
            continue;
        }
        Pin->BreakAllPinLinks();
        for (const TPair<FGuid, FGuid>& Link : State.Links)
        {
            if (UEdGraphPin* Other = SnapshotPin(Live, Link.Key, Link.Value))
            {
                Pin->MakeLinkTo(Other);
            }
        }
        Pin->DefaultValue = State.DefaultValue;
        Pin->DefaultObject = State.DefaultObject.Get();
        Pin->DefaultTextValue = State.DefaultTextValue;
    }
    for (const FNodeState& State : Before.Nodes)
    {
        if (UEdGraphNode* const* Node = Live.Find(State.NodeGuid))
        {
            (*Node)->NodeComment = State.Comment;
            (*Node)->SetEnabledState(State.EnabledState, State.bUserSetEnabledState);
            (*Node)->bCommentBubbleVisible = State.bCommentBubbleVisible;
            RestoreVariable(**Node, State);
        }
    }
    for (int32 Index = Blueprint->NewVariables.Num() - 1; Index >= 0; --Index)
    {
        const FGuid VarGuid = Blueprint->NewVariables[Index].VarGuid;
        const FBPVariableDescription* Old =
            Before.Variables.FindByPredicate([&VarGuid](const FBPVariableDescription& Var) { return Var.VarGuid == VarGuid; });
        if (Old)
        {
            Blueprint->NewVariables[Index] = *Old;
        }
        else
        {
            FBlueprintEditorUtils::RemoveMemberVariable(Blueprint, Blueprint->NewVariables[Index].VarName);
        }
    }
    if (USimpleConstructionScript* Scs = Blueprint->SimpleConstructionScript)
    {
        const TArray<USCS_Node*> Nodes = Scs->GetAllNodes();
        for (int32 Index = Nodes.Num() - 1; Index >= 0; --Index)
        {
            if (Nodes[Index] && !Before.ScsNodes.Contains(Nodes[Index]))
            {
                Scs->RemoveNodeAndPromoteChildren(Nodes[Index]);
            }
        }
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    TSharedPtr<FJsonObject> After = MakeShared<FJsonObject>();
    After->SetObjectField(TEXT("undo"), MakeShared<FJsonObject>()); // the compile fills it when it clears the history
    FString FirstError;
    McpCompileBlueprintWithDiagnostics(Blueprint, After, FirstError, 6);
    // That compile clears the editor's undo history when it holds an object of a class the compile replaced (McpBPDiag.h):
    // the reply says so, as a write's own compile does.
    if (After->HasField(TEXT("undoBufferReset")))
    {
        Report->SetBoolField(TEXT("undoBufferReset"), true);
        Report->SetObjectField(TEXT("undo"), After->GetObjectField(TEXT("undo")));
    }
    After->RemoveField(TEXT("undo"));
    Report->SetObjectField(TEXT("afterRollback"), After);
    Report->SetBoolField(TEXT("rolledBack"), true);
    return Before.NodeGuids.Num() - Live.Num();
}
} // namespace Detail

FString UndoBatch(UBlueprint* Blueprint, const FSnapshot& Before, const TArray<TSharedPtr<FJsonValue>>& Steps,
                  TArray<TSharedPtr<FJsonValue>>& Results, const TSharedPtr<FJsonObject>& Report)
{
    const int32 FailedIndex = FMath::Max(Results.Num() - 1, 0);
    // the rows before the failing one are the steps that ran (every other step when a literal set after the last one
    // failed: McpBPGraphBatchSteps.h FailStep), each naming its operations index
    TArray<FString> Kept;
    for (int32 Row = 0; Row < FailedIndex; ++Row)
    {
        const int32 Index = static_cast<int32>(GetJsonNumberField(Results[Row]->AsObject(), TEXT("index"), Row));
        const TSharedPtr<FJsonObject> Step = Steps.IsValidIndex(Index) && Steps[Index].IsValid() ? Steps[Index]->AsObject() : nullptr;
        if (GetJsonStringField(Step, TEXT("edit")) == TEXT("set_node_property") &&
            !McpGetFirstStringField(Step, {TEXT("nodeId"), TEXT("nodeGuid")}).StartsWith(TEXT("$")))
        {
            Kept.Add(FString::Printf(TEXT("operations[%d]"), Index));
        }
    }
    Results.RemoveAt(0, FailedIndex); // success rows naming nodes the undo removed
    Detail::Restore(Blueprint, Before, Report.IsValid() ? Report : TSharedPtr<FJsonObject>(MakeShared<FJsonObject>()));
    if (!Before.bPackageDirty)
    {
        SaveLoadedAssetThrottled(Blueprint, true); // a package that was already dirty keeps its unsaved work unsaved
    }
    // ponytail: a property set on a node that was already there (an Expression) stays, since putting it back rebuilds
    // the node's pins; setting it again is harmless, so the reply names it. Snapshot node properties if that matters.
    const FString Except = Kept.Num() == 0 ? FString()
        : FString::Printf(TEXT(", except the node property %s set on a node that was already there (setting it again "
                               "is harmless)"), *FString::Join(Kept, TEXT(", ")));
    return FString::Printf(TEXT("Nothing was applied: the %d other step(s) that ran were undone%s. Fix that step and send "
                                "the whole batch again."), FailedIndex, *Except);
}
} // namespace McpBlueprintBehaviour

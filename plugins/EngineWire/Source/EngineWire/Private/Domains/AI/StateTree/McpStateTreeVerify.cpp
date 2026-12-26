// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai verify_state_tree: a State Tree asset's editor data read into McpStateTreeGraph and searched for
// states no play reaches, transitions no play takes, root selections that fail, and parts the tree can never leave.

#include "Domains/AI/McpAIContext.h"

#include "Domains/AI/StateTree/McpAIStateTreeFeature.h"
#include "Domains/AI/StateTree/McpStateTreeGraph.h"
#include "Foundation/Reflection/McpInstancedStructView.h"
#include "HAL/PlatformTime.h"

namespace McpAIHandlers
{
#if MCP_HAS_STATE_TREE && MCP_STATE_TREE_HEADERS_AVAILABLE
namespace
{
// A bool member by name, for members that come and go between engine versions; Default when this one has none.
bool Member(const UStruct* Type, const void* Container, const TCHAR* Name, bool bDefault)
{
    const FBoolProperty* Property = FindFProperty<FBoolProperty>(Type, Name);
    return Property ? Property->GetPropertyValue_InContainer(Container) : bDefault;
}

template <typename TEnum>
FString EnumName(TEnum Value)
{
    return StaticEnum<TEnum>()->GetNameStringByValue(static_cast<int64>(Value));
}

McpStateTreeGraph::ESelect SelectOf(EStateTreeStateSelectionBehavior Behavior)
{
    using namespace McpStateTreeGraph;
    const FString Name = EnumName(Behavior);
    return Name == TEXT("None") ? ESelect::None
         : Name == TEXT("TryEnterState") ? ESelect::Enter
         : Name == TEXT("TrySelectChildrenInOrder") ? ESelect::InOrder
         : Name == TEXT("TrySelectChildrenAtRandomWeightedByUtility") ? ESelect::PickOne
         : Name == TEXT("TryFollowTransitions") ? ESelect::FollowTransitions
         : ESelect::AnyChild; // at random, or highest utility
}

McpStateTreeGraph::ETarget TargetOf(EStateTreeTransitionType Type)
{
    using namespace McpStateTreeGraph;
    const FString Name = EnumName(Type);
    return Name == TEXT("Succeeded") ? ETarget::Succeeded
         : Name == TEXT("Failed") ? ETarget::Failed
         : Name == TEXT("GotoState") ? ETarget::State
         : Name == TEXT("Parent") ? ETarget::Parent
         : Name == TEXT("NextState") ? ETarget::Next
         : Name == TEXT("NextSelectableState") ? ETarget::NextSelectable
         : Name == TEXT("NextParent") ? ETarget::NextParent
         : Name == TEXT("NextSelectableParent") ? ETarget::NextSelectableParent
         : ETarget::None;
}

struct FReader
{
    McpStateTreeGraph::FProblem Problem;
    TArray<const UStateTreeState*> States;
    TMap<FGuid, int32> ById;

    int32 Add(const UStateTreeState* State, int32 Parent)
    {
        const int32 Index = States.Add(State);
        McpStateTreeGraph::FNode& Node = Problem.Nodes.AddDefaulted_GetRef();
        Node.Name = State->Name.ToString();
        Node.Parent = Parent;
        ById.Add(State->ID, Index);
        for (const UStateTreeState* Child : State->Children)
        {
            if (Child)
            {
                const int32 ChildIndex = Add(Child, Index);
                Problem.Nodes[Index].Children.Add(ChildIndex);
            }
        }
        return Index;
    }

    // Everything that needs every state numbered: links, transition targets.
    void Fill(int32 Index)
    {
        const UStateTreeState& State = *States[Index];
        McpStateTreeGraph::FNode& Node = Problem.Nodes[Index];
        const UStruct* Type = UStateTreeState::StaticClass();
        const FString Kind = EnumName(State.Type);
        Node.Select = SelectOf(State.SelectionBehavior);
        Node.bEnabled = Member(Type, &State, TEXT("bEnabled"), true);
        Node.bConditional = State.EnterConditions.Num() > 0 || Member(Type, &State, TEXT("bHasRequiredEventToEnter"), false);
        Node.bCheckOnChildTarget = Member(Type, &State, TEXT("bCheckPrerequisitesWhenActivatingChildDirectly"), true);
        Node.bExternal = Kind == TEXT("LinkedAsset");
        Node.bSubtree = Kind == TEXT("Subtree");
        Node.bTasks = Kind != TEXT("Group") &&
                      (FMcpInstancedStructView(State.SingleTask.Node).IsValid() ||
                       State.Tasks.ContainsByPredicate([](const FStateTreeEditorNode& Task) { return FMcpInstancedStructView(Task.Node).IsValid(); }));
        if (Kind == TEXT("Linked"))
        {
            const int32* Linked = ById.Find(State.LinkedSubtree.ID);
            Node.Link = Linked ? *Linked : INDEX_NONE;
            Node.bEnabled &= Linked != nullptr; // a link to nothing never selects
        }
        const UStruct* RuleType = FStateTreeTransition::StaticStruct();
        for (const FStateTreeTransition& Authored : State.Transitions)
        {
            McpStateTreeGraph::FTransition& Rule = Node.Transitions.AddDefaulted_GetRef();
            Rule.Trigger = static_cast<uint8>(Authored.Trigger);
            Rule.Target = TargetOf(Authored.State.LinkType);
            const int32* Target = ById.Find(Authored.State.ID);
            Rule.State = Target ? *Target : INDEX_NONE;
            Rule.Priority = static_cast<int32>(Authored.Priority);
            Rule.bConditional = Authored.Conditions.Num() > 0;
            Rule.bDelayed = Member(RuleType, &Authored, TEXT("bDelayTransition"), false);
            Rule.bEnabled = Member(RuleType, &Authored, TEXT("bTransitionEnabled"), true);
        }
    }
};

TArray<TSharedPtr<FJsonValue>> Strings(const TArray<FString>& Lines)
{
    return McpHandlerUtils::ToJsonStringArray(Lines);
}
} // namespace
#endif

bool HandleVerifyStateTree(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                           TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    using namespace McpStateTreeGraph;
#if MCP_HAS_STATE_TREE && MCP_STATE_TREE_HEADERS_AVAILABLE
    const double Began = FPlatformTime::Seconds();
    const FString Path = GetJsonStringField(Payload, TEXT("stateTreePath"));
    if (Path.IsEmpty())
    {
        Self->SendAutomationError(RequestingSocket, RequestId, TEXT("stateTreePath is required"), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    UStateTree* Tree = nullptr;
    const UStateTreeEditorData* EditorData = McpLoadStateTreeEditorDataOrReply(Self, RequestingSocket, RequestId, Path, Tree);
    if (!EditorData)
    {
        return true;
    }
    FReader Reader;
    for (const UStateTreeState* SubTree : EditorData->SubTrees)
    {
        if (SubTree)
        {
            Reader.Add(SubTree, INDEX_NONE);
        }
    }
    for (int32 Index = 0; Index < Reader.States.Num(); ++Index)
    {
        Reader.Fill(Index);
    }
    double MaxStates = 1000000.0;
    Payload->TryGetNumberField(TEXT("maxStates"), MaxStates);
    Reader.Problem.MaxStates = int32(FMath::Clamp(MaxStates, 1000.0, 4000000.0));
    const FResult Result = Check(Reader.Problem);
    if (!Result.Error.IsEmpty())
    {
        Self->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("%s: %s"), *Path, *Result.Error), TEXT("INVALID_STATE"));
        return true;
    }

    const TArray<FNode>& Nodes = Reader.Problem.Nodes;
    TArray<FString> Unreached;
    for (const int32 State : Result.Unreached)
    {
        Unreached.Add(Nodes[State].Name);
    }
    TArray<TSharedPtr<FJsonValue>> Dead;
    for (const FTransitionRef& Ref : Result.Dead)
    {
        const FStateTreeTransition& Authored = Reader.States[Ref.Node]->Transitions[Ref.Index];
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("state"), Nodes[Ref.Node].Name);
        Row->SetNumberField(TEXT("index"), Ref.Index);
        Row->SetStringField(TEXT("trigger"), EnumName(Authored.Trigger));
        Row->SetStringField(TEXT("target"), Authored.State.LinkType == EStateTreeTransitionType::GotoState && Nodes.IsValidIndex(Nodes[Ref.Node].Transitions[Ref.Index].State)
                                                ? Nodes[Nodes[Ref.Node].Transitions[Ref.Index].State].Name : EnumName(Authored.State.LinkType));
        Dead.Add(MakeShared<FJsonValueObject>(Row));
    }
    TArray<FString> SinkPath;
    for (const int32 State : Result.SinkStates)
    {
        SinkPath.Add(Nodes[State].Name);
    }
    const bool bIssues = Unreached.Num() > 0 || Dead.Num() > 0 || Result.bSelectionStop || Result.bSink || Result.bTooDeep;
    const TCHAR* Verdict = !Result.bExhausted ? TEXT("inconclusive") : bIssues ? TEXT("issues") : TEXT("sound");

    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    Out->SetStringField(TEXT("verdict"), Verdict);
    Out->SetArrayField(TEXT("unreachable"), Strings(Unreached));
    Out->SetArrayField(TEXT("deadTransitions"), Dead);
    Out->SetBoolField(TEXT("selectionStop"), Result.bSelectionStop);
    Out->SetArrayField(TEXT("selectionStopPlay"), Strings(Result.SelectionStopPlay));
    Out->SetBoolField(TEXT("sink"), Result.bSink);
    Out->SetArrayField(TEXT("sinkPlay"), Strings(Result.SinkPlay));
    Out->SetStringField(TEXT("sinkPath"), FString::Join(SinkPath, TEXT("/")));
    Out->SetBoolField(TEXT("finishes"), Result.bFinishes);
    Out->SetArrayField(TEXT("finishPlay"), Strings(Result.FinishPlay));
    Out->SetBoolField(TEXT("linkLoop"), Result.bTooDeep);
    Out->SetNumberField(TEXT("stateCount"), Nodes.Num());
    Out->SetNumberField(TEXT("states"), Result.States);
    Out->SetBoolField(TEXT("exhausted"), Result.bExhausted);
    Out->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    const FString Message = !Result.bExhausted
        ? FString::Printf(TEXT("Inconclusive: the search stopped at %d states before every play was tried."), Result.States)
        : bIssues ? FString::Printf(TEXT("%d unreachable state(s), %d dead transition(s)%s%s."), Unreached.Num(), Dead.Num(),
                                    Result.bSink ? *FString::Printf(TEXT(", a part it never leaves (%s)"), *FString::Join(SinkPath, TEXT("/"))) : TEXT(""),
                                    Result.bSelectionStop ? TEXT(", and the root's selection can fail") : TEXT(""))
                  : FString::Printf(TEXT("Every state is reachable, every transition can fire, and the tree can always return to its start (%d states searched)."), Result.States);
    Self->SendAutomationResponse(RequestingSocket, RequestId, true, Message, Out);
#else
    (void)Payload;
    McpSendStateTreeUnavailable(Self, RequestingSocket, RequestId);
#endif
    return true;
}
} // namespace McpAIHandlers

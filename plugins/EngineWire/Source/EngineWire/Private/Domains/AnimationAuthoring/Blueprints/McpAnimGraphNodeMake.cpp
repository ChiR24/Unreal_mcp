#include "Domains/AnimationAuthoring/McpAnimSupport.h"

#include "Animation/BlendSpace.h"
#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "K2Node_VariableGet.h"
#include "Kismet2/Kismet2NameValidators.h"

// The Anim Blueprint graph nodes more than one action makes: a state machine with its inner graph, a state and a transition in
// one, what plays an animation, and the read of a variable; and the wire that puts a node on the Output Pose.
namespace McpAnimationAuthoring
{
namespace
{
// A player of Asset. Its reflected property is written, as the details panel does: Node.Sequence is protected, and 5.0's
// SetSequence also writes anim-class node data that a graph node, not yet compiled into a class, does not have.
template <typename TPlayer>
TPlayer* CreatePlayer(UEdGraph& Graph, UAnimationAsset* Asset, const TCHAR* Property, int32 X, int32 Y)
{
    FGraphNodeCreator<TPlayer> Creator(Graph);
    TPlayer* Player = Creator.CreateNode();
    Player->NodePosX = X;
    Player->NodePosY = Y;
    const FStructProperty* NodeProperty = FindFProperty<FStructProperty>(Player->GetClass(), TEXT("Node"));
    if (FObjectPropertyBase* Plays = NodeProperty ? FindFProperty<FObjectPropertyBase>(NodeProperty->Struct, Property) : nullptr)
    {
        Plays->SetObjectPropertyValue_InContainer(&Player->Node, Asset);
    }
    Creator.Finalize();
    return Player;
}
} // namespace

UAnimGraphNode_StateMachine* CreateStateMachineNode(UEdGraph& AnimGraph, const FString& Name, int32 X, int32 Y,
                                                    FString& OutError, FString& OutCode)
{
    FGraphNodeCreator<UAnimGraphNode_StateMachine> NodeCreator(AnimGraph);
    UAnimGraphNode_StateMachine* SMNode = NodeCreator.CreateNode();
    SMNode->NodePosX = X;
    SMNode->NodePosY = Y;
    // Finalize runs PostPlacedNewNode, which makes the machine's inner graph (named "New State Machine", with
    // its entry node) and lists it under the AnimGraph's sub-graphs, as placing the node in the editor does.
    // Making a second graph here and pointing the node at it left that one orphaned: states added to it never
    // compiled or reached disk, and the graph the Blueprint lists stayed empty under the default name.
    NodeCreator.Finalize();
    UAnimationStateMachineGraph* InnerGraph = SMNode->EditorStateMachineGraph;
    if (!InnerGraph)
    {
        OutError = TEXT("The state machine node made no inner graph");
        OutCode = TEXT("CREATE_GRAPH_FAILED");
        AnimGraph.RemoveNode(SMNode);  // a machine with no graph is no machine: the AnimGraph keeps nothing of the try
        return nullptr;
    }
    if (!Name.IsEmpty())
    {
        TSharedPtr<INameValidatorInterface> Validator = FNameValidatorFactory::MakeValidator(SMNode);
        FBlueprintEditorUtils::RenameGraphWithSuggestion(InnerGraph, Validator, Name);
    }
    return SMNode;
}

UAnimGraphNode_SequencePlayer* CreateSequencePlayer(UEdGraph& Graph, UAnimSequenceBase* Sequence, int32 X, int32 Y)
{
    return CreatePlayer<UAnimGraphNode_SequencePlayer>(Graph, Sequence, TEXT("Sequence"), X, Y);
}

UAnimGraphNode_AssetPlayerBase* CreateBlendSpacePlayer(UEdGraph& Graph, UBlendSpace* BlendSpace, int32 X, int32 Y)
{
    return CreatePlayer<UAnimGraphNode_BlendSpacePlayer>(Graph, BlendSpace, TEXT("BlendSpace"), X, Y);
}

UAnimStateNode* AddStateNode(UAnimationStateMachineGraph& Graph, const FString& Name, int32 X, int32 Y)
{
    FGraphNodeCreator<UAnimStateNode> Creator(Graph);
    UAnimStateNode* State = Creator.CreateNode();
    State->NodePosX = X;
    State->NodePosY = Y;
    Creator.Finalize();
    // Finalize ran PostPlacedNewNode, which made the state's graph under the name "State": give it the name asked for.
    FBlueprintEditorUtils::RenameGraph(State->BoundGraph, *Name);
    return State;
}

UAnimStateTransitionNode* AddTransitionNode(UAnimationStateMachineGraph& Graph, UAnimStateNode& From, UAnimStateNode& To)
{
    FGraphNodeCreator<UAnimStateTransitionNode> Creator(Graph);
    UAnimStateTransitionNode* Transition = Creator.CreateNode();
    Creator.Finalize();
    Transition->CreateConnections(&From, &To);
    // CrossfadeDuration is deliberately not set here: a fresh UAnimStateTransitionNode arrives at 0.2 s from its own
    // constructor, and ApplyTransitionSettings overwrites it only when the caller supplied a value.
    Transition->BlendMode = EAlphaBlendOption::Linear;
    return Transition;
}

UEdGraphPin* AddVariableRead(UEdGraph& Graph, const FString& Variable, int32 X, int32 Y)
{
    const UBlueprint* const Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(&Graph);
    const UClass* const Class = Blueprint ? Blueprint->SkeletonGeneratedClass.Get() : nullptr;
    const FProperty* const Property = Class && !Variable.IsEmpty() ? FindFProperty<FProperty>(Class, FName(*Variable)) : nullptr;
    if (!Property)
    {
        return nullptr;
    }
    // Its output pin is named after the variable, so it is pointed at it before its pins are made; making them before and again
    // after would double them.
    UK2Node_VariableGet* Get = NewObject<UK2Node_VariableGet>(&Graph, NAME_None, RF_Transactional);
    Get->CreateNewGuid();
    Get->PostPlacedNewNode();
    Get->NodePosX = X;
    Get->NodePosY = Y;
    Graph.AddNode(Get, false, false);
    Get->VariableReference.SetSelfMember(Property->GetFName());
    Get->AllocateDefaultPins();
    return Get->FindPin(Property->GetFName(), EGPD_Output);
}

bool WireToOutputPose(UEdGraph& AnimGraph, UEdGraphNode& Node, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonObject>& Response)
{
    const bool bAsked = Params->HasField(TEXT("connectToOutput")), bWanted = GetJsonBoolField(Params, TEXT("connectToOutput"), true);
    const bool bSlot = Node.IsA<UAnimGraphNode_Slot>();
    const auto Source = [](UEdGraphNode* Slot) { return Slot->FindPin(TEXT("Source"), EGPD_Input); };
    UEdGraphPin* const Pose = Node.FindPin(TEXT("Pose"), EGPD_Output);
    UEdGraphPin* Shown = nullptr;
    for (UEdGraphNode* Each : AnimGraph.Nodes)
    {
        Shown = Each && Each->IsA<UAnimGraphNode_Root>() ? Each->FindPin(TEXT("Result"), EGPD_Input) : Shown;
    }
    // A slot goes on top, over what is shown; anything else goes in under the slots, which play their montages over it.
    while (!bSlot && Shown && Shown->LinkedTo.Num() > 0 && Shown->LinkedTo[0]->GetOwningNode()->IsA<UAnimGraphNode_Slot>())
    {
        Shown = Source(Shown->LinkedTo[0]->GetOwningNode());
    }
    const bool bBefore = Pose && Shown && Shown->LinkedTo.Contains(Pose);
    UEdGraphPin* const There = !bBefore && Shown && Shown->LinkedTo.Num() > 0 ? Shown->LinkedTo[0] : nullptr;
    const UEdGraphSchema* const Schema = AnimGraph.GetSchema();
    const bool bNow = !bBefore && bWanted && Pose && Shown && (!There || bAsked || bSlot) && Schema->TryCreateConnection(Pose, Shown) &&
                      (!bSlot || !There || Schema->TryCreateConnection(There, Source(&Node)));
    Response->SetBoolField(TEXT("connectedToOutput"), bBefore || bNow);
    if (bWanted && !bBefore && !bNow)
    {
        const UEdGraphNode* const Other = There ? There->GetOwningNode() : nullptr;
        McpHandlerUtils::AppendWarning(Response, Other
            ? FString::Printf(TEXT("The Output Pose shows '%s' (%s), so nothing shows %s yet: send connectToOutput true to put it there in its place, or wire its Pose where it belongs."),
                              *Other->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Other->GetName(), *Node.GetName())
            : FString::Printf(TEXT("%s could not be wired to the Output Pose, so nothing shows it."), *Node.GetName()));
    }
    return bNow;
}
} // namespace McpAnimationAuthoring

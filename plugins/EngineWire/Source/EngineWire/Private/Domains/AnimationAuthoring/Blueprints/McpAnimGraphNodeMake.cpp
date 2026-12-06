#include "Domains/AnimationAuthoring/McpAnimSupport.h"

#include "AnimGraphNode_SequencePlayer.h"
#include "Kismet2/Kismet2NameValidators.h"

// The Anim Blueprint graph nodes more than one action makes: a state machine with its inner graph (add_state_machine,
// and create_state_machine in the animation tool) and a sequence player (set_state_animation, create_blend_tree).
namespace McpAnimationAuthoring
{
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
    FGraphNodeCreator<UAnimGraphNode_SequencePlayer> Creator(Graph);
    UAnimGraphNode_SequencePlayer* Player = Creator.CreateNode();
    Player->NodePosX = X;
    Player->NodePosY = Y;
    // Write the reflected property, as the details panel does: Node.Sequence is protected, and 5.0's SetSequence
    // also writes anim-class node data that a graph node, not yet compiled into a class, does not have.
    const FStructProperty* NodeProperty = FindFProperty<FStructProperty>(Player->GetClass(), TEXT("Node"));
    if (FObjectPropertyBase* SequenceProperty = NodeProperty ? FindFProperty<FObjectPropertyBase>(NodeProperty->Struct, TEXT("Sequence")) : nullptr)
    {
        SequenceProperty->SetObjectPropertyValue_InContainer(&Player->Node, Sequence);
    }
    Creator.Finalize();
    return Player;
}
} // namespace McpAnimationAuthoring

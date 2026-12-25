// The shape of a node that was there before a write, put back by Restore: the pins a write grew on it, and the target a
// variable node reads its variable on.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"

#include "EdGraph/EdGraphPin.h"
#include "K2Node_AddPinInterface.h"
#include "K2Node_ExecutionSequence.h"
#include "K2Node_Select.h"
#include "K2Node_Switch.h"
#include "K2Node_Variable.h"

namespace McpBlueprintBehaviour
{
namespace Detail
{
// Last first, as each node's own remover takes them: a Switch on String takes the case out of its PinNames, a Make Array
// or a commutative math node lowers its input count, a Select its option count, so the next reconstruct does not grow the
// pin again (RemovePin alone left that property, and the case came back). A Sequence's output, which no property counts,
// and a pin no remover takes come off with RemovePin. A removal can make the node's pins anew (a Select reconstructs), so
// the next grown pin is looked for again each time.
void RemoveGrownPins(UEdGraphNode& Node, const TSet<FGuid>& Known)
{
    for (int32 Left = Node.Pins.Num(); Left > 0; --Left)
    {
        const int32 At = Node.Pins.FindLastByPredicate([&Known](const UEdGraphPin* Pin) { return Pin && !Known.Contains(Pin->PinId); });
        if (At == INDEX_NONE)
        {
            return;
        }
        UEdGraphPin* Pin = Node.Pins[At];
        Pin->BreakAllPinLinks();
        UK2Node_Switch* Switch = Cast<UK2Node_Switch>(&Node);
        UK2Node_Select* Select = Cast<UK2Node_Select>(&Node);
        TArray<UEdGraphPin*> Options;
        if (Select)
        {
            Select->GetOptionPins(Options);
        }
        IK2Node_AddPinInterface* Grows = Node.IsA<UK2Node_ExecutionSequence>() ? nullptr : Cast<IK2Node_AddPinInterface>(&Node);
        if (UK2Node_ExecutionSequence* Sequence = Cast<UK2Node_ExecutionSequence>(&Node)) Sequence->RemovePinFromExecutionNode(Pin);
        else if (Switch)
        {
            Switch->RemovePinFromSwitchNode(Pin);
        }
        else if (Options.Num() > 0 && Options.Last() == Pin)
        {
            Select->RemoveOptionPinToNode();
        }
        else if (Grows && !Select && Grows->CanRemovePin(Pin))
        {
            Grows->RemoveInputPin(Pin);
        }
        else
        {
            Node.RemovePin(Pin);
        }
    }
}

TOptional<FMemberReference> VariableOf(const UEdGraphNode& Node)
{
    const UK2Node_Variable* Variable = Cast<UK2Node_Variable>(&Node);
    return Variable ? TOptional<FMemberReference>(Variable->VariableReference) : TOptional<FMemberReference>();
}

// A variable node a write gave another object's target (its reference turned external, a Target pin shown) reads its own
// Blueprint's variable again, and the other way round; its pins keep their ids through the reconstruct.
void RestoreVariable(UEdGraphNode& Node, const FNodeState& State)
{
    UK2Node_Variable* Variable = Cast<UK2Node_Variable>(&Node);
    if (Variable && State.Variable.IsSet() && Variable->VariableReference.IsSelfContext() != State.Variable->IsSelfContext())
    {
        Variable->VariableReference = State.Variable.GetValue();
        Variable->ReconstructNode();
    }
}
} // namespace Detail
} // namespace McpBlueprintBehaviour

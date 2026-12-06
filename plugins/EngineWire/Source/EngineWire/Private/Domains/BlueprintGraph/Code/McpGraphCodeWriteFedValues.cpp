// Values in write_graph_from_code that take their meaning from the input they feed: a Select of literals takes its type
// ((select dead "Hidden" "Visible") into a visibility), as read_graph_as_code prints such a Select.
#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_Select.h"

namespace McpGraphCode
{
namespace Write
{
// Epic's _eval_select: (select cond a b) is a when cond holds; the Select node picks Option 1 when its index is true.
// An option that is a pin is wired first and types the Select; a literal option then sets its typed pin. Literal options
// alone wait (SetWaitingLiterals) for the pin the result is wired into: a Make Literal String typed every such Select a
// string one, which no enum or struct pin takes, so (select dead "Hidden" "Visible") into a visibility was refused. A
// Select of literals as an option waits with this one (Connect), so a chain (select a "x" (select b "y" "z")) takes the
// type its outer result is wired into: typed alone, an inner Select of material paths took a string type and was refused.
bool FTranspiler::Select(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out)
{
    if (Call.Items.Num() != 4)
    {
        return Fail(FString::Printf(TEXT("(select ...) takes exactly 3 arguments (cond a b), got %d."), Call.Items.Num() - 1));
    }
    TArray<UEdGraphPin*> Pre;
    for (int32 At = 1; At < 4; ++At)
    {
        UEdGraphPin*& Value = Pre.AddDefaulted_GetRef();
        if (Call.Items[At].Type == FSExpr::EType::List && !Expr(Call.Items[At], Bindings, Flow, Value))
        {
            return false;
        }
    }
    UEdGraphNode* Node = Create(TEXT("Utilities|Select"));
    UEdGraphPin* Condition = nullptr;
    TArray<UEdGraphPin*> Values;
    for (UEdGraphPin* Pin : DataPins(Node, true))
    {
        const FString Lower = Pin->PinName.ToString().ToLower();
        if (!Condition && (Lower == TEXT("condition") || Lower == TEXT("bpicka") || Lower == TEXT("option") || Lower == TEXT("index")))
        {
            Condition = Pin;
        }
        else
        {
            Values.Add(Pin);
        }
    }
    if (!Node || (Condition && !WireWithPre(Call.Items[1], Condition, Pre[0], Bindings, Flow)))
    {
        return false;
    }
    TArray<TPair<UEdGraphPin*, FSExpr>> Literals;
    for (int32 At = 0; At < Values.Num() && At < 2; ++At)
    {
        const FSExpr& Value = Call.Items[2 + At];
        UEdGraphPin* Pin = Values[Values.Num() - 1 - At];
        if (Value.Type != FSExpr::EType::List && Value.Type != FSExpr::EType::Symbol)
        {
            Literals.Emplace(Pin, Value);
        }
        else if (!WireWithPre(Value, Pin, Pre[1 + At], Bindings, Flow))
        {
            return false;
        }
    }
    const TArray<UEdGraphPin*> Outs = DataPins(Node, false);
    Out = Outs.Num() > 0 ? Outs[0] : nullptr;
    const bool bNested = Values.ContainsByPredicate([this](const UEdGraphPin* Pin) { return Pin->LinkedTo.Num() > 0 && WaitingLiterals.Contains(Pin->LinkedTo[0]->GetOwningNode()); });
    if (Literals.Num() > 0 || bNested)
    {
        WaitingLiterals.Add(Node, MoveTemp(Literals));
    }
    return !Out || Out->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard || SetWaitingLiterals(Node);
}

// The literal options a Select waits with (all Selects when Node is null), set on its option pins: as values once it is
// typed, as Make Literal nodes that type it while it is not (WireArg).
bool FTranspiler::SetWaitingLiterals(UEdGraphNode* Node)
{
    TArray<UEdGraphNode*> Nodes;
    WaitingLiterals.GetKeys(Nodes);
    FFlow None;
    for (UEdGraphNode* Each : Nodes)
    {
        TArray<TPair<UEdGraphPin*, FSExpr>> Literals;
        if ((Node && Each != Node) || !WaitingLiterals.RemoveAndCopyValue(Each, Literals))
        {
            continue;
        }
        for (const TPair<UEdGraphPin*, FSExpr>& Literal : Literals)
        {
            if (!WireArg(Literal.Value, Literal.Key, FBindings(), None))
            {
                return false;
            }
        }
        // A Select waiting as an option takes the type that option has now, else types it with its own literals.
        for (UEdGraphPin* Option : DataPins(Each, true))
        {
            UEdGraphPin* Inner = Option->LinkedTo.Num() > 0 ? Option->LinkedTo[0] : nullptr;
            if (Inner && WaitingLiterals.Contains(Inner->GetOwningNode()))
            {
                Inner->GetOwningNode()->PinConnectionListChanged(Inner);
                if (!SetWaitingLiterals(Inner->GetOwningNode()))
                {
                    return false;
                }
                Each->PinConnectionListChanged(Option);
            }
        }
    }
    return true;
}

// An option pin of a Select (its index aside): a waiting Select wired there waits with it.
bool IsSelectOption(const UEdGraphPin* Pin)
{
    const UK2Node_Select* Select = Pin ? Cast<UK2Node_Select>(Pin->GetOwningNode()) : nullptr;
    return Select && Pin->Direction == EGPD_Input && Pin != Select->GetIndexPin();
}

} // namespace Write
} // namespace McpGraphCode

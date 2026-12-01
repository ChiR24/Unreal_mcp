#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Algo/AllOf.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_AddPinInterface.h"
#include "K2Node_Variable.h"

namespace McpGraphCode
{
namespace Write
{
namespace WriteValueParts
{
// Epic's _WILDCARD_LITERAL_NODES: the node that makes a literal for a pin with no type yet.
const TCHAR* LiteralNode(FSExpr::EType Type)
{
    switch (Type)
    {
    case FSExpr::EType::Bool: return TEXT("Math|Boolean|MakeLiteralBool");
    case FSExpr::EType::Int: return TEXT("Math|Integer|MakeLiteralInt");
    case FSExpr::EType::Float: return TEXT("Math|Float|MakeLiteralFloat");
    default: return TEXT("Utilities|String|MakeLiteralString");
    }
}

bool IsFloat(FName Category)
{
    return Category == UEdGraphSchema_K2::PC_Real || Category == UEdGraphSchema_K2::PC_Float || Category == UEdGraphSchema_K2::PC_Double;
}
} // namespace WriteValueParts

FString LiteralText(const FSExpr& Value)
{
    return Value.Type == FSExpr::EType::Bool ? FString(Value.bTrue ? TEXT("true") : TEXT("false")) : Value.Text;
}

FName OperandCategory(const FSExpr& Value, UEdGraphPin* Pre, const FBindings& Bindings)
{
    UEdGraphPin* const* Named = Value.Type == FSExpr::EType::Symbol ? Bindings.Find(Value.Text) : nullptr;
    const UEdGraphPin* From = Pre ? Pre : Named ? *Named : nullptr;
    if (From)
    {
        return From->PinType.PinCategory;
    }
    return Value.Type == FSExpr::EType::String ? UEdGraphSchema_K2::PC_String
         : Value.Type == FSExpr::EType::Float  ? UEdGraphSchema_K2::PC_Real
         : Value.Type == FSExpr::EType::Int    ? UEdGraphSchema_K2::PC_Int
                                               : NAME_None;
}

FString TypedOperator(const FString& Op, FName A, FName B)
{
    using namespace WriteValueParts;
    if (Op == TEXT("%"))
    {
        return IsFloat(A) || IsFloat(B) ? TEXT("Math|Float|%(Float)")
             : A == UEdGraphSchema_K2::PC_Int64 || B == UEdGraphSchema_K2::PC_Int64 ? TEXT("Math|Integer64|%(integer64)")
                                                                                     : TEXT("Math|Integer|%(Integer)");
    }
    if ((Op == TEXT("==") || Op == TEXT("!=")) && (A == UEdGraphSchema_K2::PC_String || B == UEdGraphSchema_K2::PC_String))
    {
        return Op == TEXT("==") ? TEXT("Utilities|String|EqualExactly(String)") : TEXT("Utilities|String|NotEqualExactly(String)");
    }
    const TCHAR* Id = OperatorTypeId(Op);
    return Id ? FString(Id) : FString();
}

// read_graph_as_code prints a math operator node by its title (Math|Vector|vector+vector, Math|Integer|int/int,
// Math|Float|float<float), but the menu offers each operator once, typed by what is wired into it: a head of that shape
// with two arguments is written as the operator form, (+ a b), so read, edit, write gives the same node.
void OperatorHeadsToForms(TArray<FSExpr>& Exprs)
{
    static const TCHAR* const Ops[] = {TEXT("=="), TEXT("!="), TEXT("<="), TEXT(">="), TEXT("+"), TEXT("-"), TEXT("*"), TEXT("/"), TEXT("<"), TEXT(">")};
    const auto IsTypeWord = [](const FString& Word)
    {
        return !Word.IsEmpty() && Algo::AllOf(Word, [](TCHAR C) { return FChar::IsAlnum(C); });
    };
    for (FSExpr& Each : Exprs)
    {
        if (Each.Type != FSExpr::EType::List)
        {
            continue;
        }
        OperatorHeadsToForms(Each.Items);
        FSExpr* Head = Each.Items.Num() == 3 ? &Each.Items[0] : nullptr;
        FString Title;
        if (!Head || Head->Type != FSExpr::EType::Symbol || !Head->Text.StartsWith(TEXT("Math|"))
            || !Head->Text.Split(TEXT("|"), nullptr, &Title, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
        {
            continue;
        }
        for (const TCHAR* Op : Ops)
        {
            FString Left, Right;
            if (Title.Split(Op, &Left, &Right, ESearchCase::CaseSensitive) && IsTypeWord(Left) && IsTypeWord(Right))
            {
                Head->Text = Op;
                break;
            }
        }
    }
}

// A path on an object or class pin that loads nothing would leave the pin None (the engine only logs it), so the code
// is refused with its line instead of writing a node that silently does nothing.
bool FTranspiler::SetValue(UEdGraphPin* Pin, const FString& Value)
{
    Graph->GetSchema()->TrySetDefaultValue(*Pin, Value);
    const FName Category = Pin->PinType.PinCategory;
    const bool bObject = Category == UEdGraphSchema_K2::PC_Object || Category == UEdGraphSchema_K2::PC_Class || Category == UEdGraphSchema_K2::PC_Interface;
    const FString Trimmed = Value.TrimStartAndEnd();
    if (bObject && !Pin->DefaultObject && !Trimmed.IsEmpty() && !Trimmed.Equals(TEXT("None"), ESearchCase::IgnoreCase))
    {
        return Fail(FString::Printf(TEXT("%s.%s: nothing loads from \"%s\" (an asset's object path, or a Blueprint class path ending in _C)."),
                                    *Pin->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Pin->PinName.ToString(), *Value));
    }
    return true;
}

// Epic's _create_call_node, past the node: positional arguments into the data inputs in order, then each :Pin by its name.
// The inputs are read again for every argument, since one can add pins: a class set or wired into Create Widget, Spawn
// Actor from Class or Construct Object from Class gives the node that class's expose-on-spawn pins (the node's
// PinDefaultValueChanged, as in the editor), which the arguments after it fill. A :Pin the node has only once another
// argument ran (a spawn pin named before :Class) waits for it. A call on the Blueprint itself keeps its target (self, an
// impure call's first input) unwired, as read_graph_as_code leaves it out: the target takes the first positional argument
// only when every input has one, and :self names it otherwise. Epic's writer gave it the first argument always.
bool FTranspiler::Fill(UEdGraphNode* Node, const FString& TypeId, TArray<FArg> Args, const FBindings& Bindings, FFlow& Flow)
{
    const int32 Positional = Args.FilterByPredicate([](const FArg& Each) { return Each.Pin.IsEmpty(); }).Num();
    // A member variable made on self (Variables|Actor|SetCustomTimeDilation in an Actor Blueprint) given one argument more
    // than it shows is about another object: its reference turns external, as the node made off another actor's pin is,
    // and its Target takes the argument after the value, in pin order as read_graph_as_code prints such a node
    // ((Variables|Actor|SetCustomTimeDilation 0.5 Other)). Only the self form was on the menu.
    UK2Node_Variable* Member = Cast<UK2Node_Variable>(Node);
    if (Member && Member->VariableReference.IsSelfContext() &&
        Positional == DataPins(Node, true).FilterByPredicate([](const UEdGraphPin* Pin) { return !Pin->bHidden; }).Num() + 1)
    {
        Member->VariableReference.SetExternalMember(Member->GetVarName(), Member->VariableReference.GetMemberParentClass(Member->GetBlueprintClassFromNode()));
        Member->ReconstructNode();
    }
    const TArray<UEdGraphPin*> First = DataPins(Node, true);
    const int32 Skipped = First.Num() > 0 && Positional < First.Num() && IsSelfTarget(Blueprint, First[0]) ? 1 : 0;
    int32 Next = Skipped;
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        for (int32 At = 0; At < Args.Num();)
        {
            const TArray<UEdGraphPin*> Ins = DataPins(Node, true);
            const FArg& Arg = Args[At];
            UEdGraphPin* Pin = nullptr;
            for (int32 In = 0; In < Ins.Num(); ++In)
            {
                Pin = (Arg.Pin.IsEmpty() ? In == Next : Ins[In]->PinName.ToString() == Arg.Pin) ? Ins[In] : Pin;
            }
            // A node that grows its inputs (Make Array, a commutative math node) takes one more for each argument past them.
            IK2Node_AddPinInterface* Grows = !Pin && Arg.Pin.IsEmpty() ? Cast<IK2Node_AddPinInterface>(Node) : nullptr;
            if (Grows && Grows->CanAddPin() && (Grows->AddInputPin(), DataPins(Node, true).Num() > Ins.Num()))
            {
                continue;
            }
            if (!Pin && Arg.Pin.IsEmpty())
            {
                TArray<FString> Names;
                for (const UEdGraphPin* Each : Ins)
                {
                    Names.Add(Each->PinName.ToString());
                }
                return Fail(FString::Printf(TEXT("%s took %d positional argument(s) but has %d data input(s): %s."), *TypeId, Positional, Ins.Num(),
                                            *FString::Join(Names, TEXT(", "))));
            }
            if (!Pin && Pass == 0)
            {
                ++At;
                continue;
            }
            if (!Pin)
            {
                return Fail(FString::Printf(TEXT("%s has no input pin %s."), *TypeId, *Arg.Pin));
            }
            Next += Arg.Pin.IsEmpty() ? 1 : 0;
            if (!WireWithPre(*Arg.Value, Pin, Arg.Pre, Bindings, Flow))
            {
                // Code written with a target first and trailing defaults left out lands here: say why the target was skipped.
                Error += Skipped && Arg.Pin.IsEmpty() && Next == 2 ? TEXT(" The call's Target (self) was left unwired, the Blueprint itself: a Target "
                                                                          "takes the first argument only when every input has one, else :self names it.")
                                                                   : TEXT("");
                return false;
            }
            Args.RemoveAt(At);
        }
    }
    return true;
}

UEdGraphPin* FTranspiler::MakeLiteral(const FSExpr& Value)
{
    UEdGraphNode* Node = Create(WriteValueParts::LiteralNode(Value.Type));
    const TArray<UEdGraphPin*> Ins = DataPins(Node, true);
    const TArray<UEdGraphPin*> Outs = DataPins(Node, false);
    if (Ins.Num() > 0 && !SetValue(Ins[0], LiteralText(Value)))
    {
        return nullptr;
    }
    return Outs.Num() > 0 ? Outs[0] : nullptr;
}
} // namespace Write
} // namespace McpGraphCode

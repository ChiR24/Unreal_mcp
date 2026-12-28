// McpGraphCodeParts.cpp — (.x value) and its kind, one part of a value or another output of the node that made it, and (- value).

#include "Domains/BlueprintGraph/Code/McpGraphCodeEmit.h"
#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"

namespace McpGraphCode
{
namespace Write
{
namespace WritePartsParts // named: a unity blob merges files, and anonymous helper names collide
{
// Epic's _COMPONENT_ACCESS: (.attr value) reads one output of a Break node.
const TCHAR* const Components[][3] = {
    {TEXT("x"), TEXT("Math|Vector|BreakVector"), TEXT("X")}, {TEXT("y"), TEXT("Math|Vector|BreakVector"), TEXT("Y")},
    {TEXT("z"), TEXT("Math|Vector|BreakVector"), TEXT("Z")}, {TEXT("pitch"), TEXT("Math|Rotator|BreakRotator"), TEXT("Pitch")},
    {TEXT("yaw"), TEXT("Math|Rotator|BreakRotator"), TEXT("Yaw")}, {TEXT("roll"), TEXT("Math|Rotator|BreakRotator"), TEXT("Roll")},
    {TEXT("location"), TEXT("Math|Transform|BreakTransform"), TEXT("Location")},
    {TEXT("rotation"), TEXT("Math|Transform|BreakTransform"), TEXT("Rotation")},
    {TEXT("scale"), TEXT("Math|Transform|BreakTransform"), TEXT("Scale")}};
} // namespace WritePartsParts

bool FTranspiler::Component(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out)
{
    using namespace WritePartsParts;
    const FString Attr = Call.Items[0].Text.Mid(1);
    const TCHAR* const* Found = nullptr;
    for (const auto& Entry : Components)
    {
        if (Attr.Equals(Entry[0], ESearchCase::CaseSensitive))
        {
            Found = Entry;
            break;
        }
    }
    UEdGraphPin* Source = nullptr;
    if (Call.Items.Num() > 1 && !Expr(Call.Items[1], Bindings, Flow, Source))
    {
        return false;
    }
    // An event's delegate, as it was printed for a while: the event itself stands for it.
    if (Source && Source->PinName == TEXT("OutputDelegate") && Attr.Equals(TEXT("outputdelegate"), ESearchCase::IgnoreCase))
    {
        Out = Source;
        return true;
    }
    // Or another output of the call it is asked of, by the pin's name: (.impactnormal (Collision|BreakHitResult hit)).
    const TArray<UEdGraphPin*> Beside = Source ? DataPins(Source->GetOwningNode(), false) : TArray<UEdGraphPin*>();
    FString Outputs, Asked = Emit::SanitizePinName(Attr);
    const auto IsAsked = [&Asked](const UEdGraphPin* Pin) { return Emit::SanitizePinName(Pin->PinName.ToString()) == Asked; };
    // A switch goes by what its node shows as well, .initialoverlap for bInitialOverlap.
    const UEdGraphPin* const Switch = Beside.ContainsByPredicate(IsAsked) ? nullptr : DataPin(Source ? Source->GetOwningNode() : nullptr, false, *(TEXT("b") + Asked));
    Asked = Switch && Switch->PinType.PinCategory == UEdGraphSchema_K2::PC_Boolean ? TEXT("b") + Asked : Asked;
    for (UEdGraphPin* Pin : Beside)
    {
        const FString Name = Emit::SanitizePinName(Pin->PinName.ToString());
        if (Beside.Num() > 1 && IsAsked(Pin) && (!Found || Call.Items[1].Type == FSExpr::EType::List))
        {
            Out = Pin;
            return true;
        }
        Outputs += TEXT(" .") + Name;
    }
    if (!Found)
    {
        return Fail(FString::Printf(TEXT("No component .%s; there are .x .y .z .pitch .yaw .roll .location .rotation .scale, and the outputs of the call it is asked of:%s."), *Attr, *Outputs));
    }
    UEdGraphNode* Node = Create(Found[1]);
    const TArray<UEdGraphPin*> Ins = DataPins(Node, true);
    if (!Node || (Source && Ins.Num() > 0 && !Connect(Source, Ins[0])))
    {
        return false;
    }
    Out = DataPin(Node, false, Found[2]);
    return true;
}

// Epic's _eval_neg: 0 - value, the value wired into B first so the wildcard takes its type.
bool FTranspiler::Negate(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out)
{
    if (Call.Items.Num() != 2)
    {
        return Fail(TEXT("(- value) negates one value; (- a b) subtracts."));
    }
    UEdGraphPin* Pre = nullptr;
    if (Call.Items[1].Type == FSExpr::EType::List && !Expr(Call.Items[1], Bindings, Flow, Pre))
    {
        return false;
    }
    UEdGraphNode* Node = Create(TEXT("Utilities|Operators|Subtract"));
    const TArray<UEdGraphPin*> Ins = DataPins(Node, true);
    if (!Node)
    {
        return false;
    }
    if (Ins.Num() < 2)
    {
        return Fail(TEXT("Subtract has no second input."));
    }
    if (!WireWithPre(Call.Items[1], Ins[1], Pre, Bindings, Flow))
    {
        return false;
    }
    // In whole numbers beside a byte, as BinOp reckons: a byte holds no negative number.
    FSExpr Zero;
    Zero.Type = FSExpr::EType::Int;
    Zero.Text = TEXT("0");
    UEdGraphPin* Whole = Ins[0]->PinType.PinCategory == UEdGraphSchema_K2::PC_Byte ? MakeLiteral(Zero) : nullptr;
    if (Whole ? !Connect(Whole, Ins[0]) : !SetValue(Ins[0], Zero.Text))
    {
        return false;
    }
    const TArray<UEdGraphPin*> Outs = DataPins(Node, false);
    Out = Outs.Num() > 0 ? Outs[0] : nullptr;
    return true;
}
} // namespace Write
} // namespace McpGraphCode

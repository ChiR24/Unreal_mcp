#include "Domains/BlueprintGraph/Code/McpGraphCodeEmit.h"
#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"
#include "K2Node_PromotableOperator.h"

namespace McpGraphCode
{
namespace Write
{
namespace WriteOpsParts
{
// Epic's _COMPONENT_ACCESS: (.attr value) reads one output of a Break node.
const TCHAR* const Components[][3] = {
    {TEXT("x"), TEXT("Math|Vector|BreakVector"), TEXT("X")}, {TEXT("y"), TEXT("Math|Vector|BreakVector"), TEXT("Y")},
    {TEXT("z"), TEXT("Math|Vector|BreakVector"), TEXT("Z")}, {TEXT("pitch"), TEXT("Math|Rotator|BreakRotator"), TEXT("Pitch")},
    {TEXT("yaw"), TEXT("Math|Rotator|BreakRotator"), TEXT("Yaw")}, {TEXT("roll"), TEXT("Math|Rotator|BreakRotator"), TEXT("Roll")},
    {TEXT("location"), TEXT("Math|Transform|BreakTransform"), TEXT("Location")},
    {TEXT("rotation"), TEXT("Math|Transform|BreakTransform"), TEXT("Rotation")},
    {TEXT("scale"), TEXT("Math|Transform|BreakTransform"), TEXT("Scale")}};

bool IsQuoted(const FSExpr& Value)
{
    return Value.Type == FSExpr::EType::String;
}

// A vector, a rotator or a colour as a literal: "0,0,100", or as the engine exports one, "(X=0.0,Y=0.0,Z=100.0)". A bare
// separator (", ") holds no number and is text.
bool IsTuple(const FString& Text)
{
    const auto IsDigit = [](TCHAR C) { return FChar::IsDigit(C); };
    return Text.Contains(TEXT(",")) && Algo::AnyOf(Text, IsDigit) && ((Text.StartsWith(TEXT("(")) && Text.Contains(TEXT("="))) ||
        Algo::AllOf(Text, [&IsDigit](TCHAR C) { return IsDigit(C) || FCString::Strchr(TEXT("+-.,eE "), C) != nullptr; }));
}

// How far a type is from being lifted to another by an operator: a byte to a whole number, that to a decimal one, that to a vector.
int32 LiftOf(FName Category)
{
    return Category == UEdGraphSchema_K2::PC_Byte ? 0 : Category == UEdGraphSchema_K2::PC_Int ? 1 : Category == UEdGraphSchema_K2::PC_Int64 ? 2
        : Category == UEdGraphSchema_K2::PC_Real ? 3 : 4;
}

// What helps after a refused value: the labels an enum takes, and how an operator takes a value of another type than what
// is wired into it.
FString ValueHint(const UEdGraphPin* Pin, const UEnum* Enum)
{
    FString Hint;
    for (int32 At = 0; Enum && At < FMath::Min(Enum->NumEnums() - 1, 24); ++At)
    {
        Hint += (At > 0 ? TEXT(", ") : TEXT(" It takes ")) + Enum->GetDisplayNameTextByIndex(At).ToString();
    }
    return Hint.IsEmpty() && Pin->GetOwningNode()->IsA<UK2Node_PromotableOperator>()
        ? FString(TEXT(" An operator takes the type of what is wired into it; one of two types goes by its title, (Math|Vector|vector*float \"0,0,100\" x).")) : Hint;
}
} // namespace WriteOpsParts

// The engine drops a value the pin cannot hold without a word and leaves the pin as it was: a path that loads nothing,
// "0,0,100" in a number, a name its enum lacks. Such code is refused with its line instead of written as a node that
// silently does something else. An unwired array or struct input reads as 0, which leaves it as it is.
bool FTranspiler::SetValue(UEdGraphPin* Pin, const FString& Value)
{
    const UEdGraphSchema* Schema = Graph->GetSchema();
    const FName Category = Pin->PinType.PinCategory;
    const FString Trimmed = Value.TrimStartAndEnd();
    if (Trimmed == TEXT("0") && (Pin->PinType.IsContainer() || Category == UEdGraphSchema_K2::PC_Struct))
    {
        return true;
    }
    const bool bNone = Trimmed.IsEmpty() || Trimmed.Equals(TEXT("None"), ESearchCase::IgnoreCase);
    const auto Where = [Pin]() { return Pin->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString() + TEXT(".") + Pin->PinName.ToString(); };
    const FString Before = Pin->DefaultValue;
    Pin->DefaultObject = nullptr; // one a new pin holds (a spawn's exposed mesh) is no sign that the text loaded
    Schema->TrySetDefaultValue(*Pin, Value);
    if (Category == UEdGraphSchema_K2::PC_Object || Category == UEdGraphSchema_K2::PC_Class || Category == UEdGraphSchema_K2::PC_Interface)
    {
        // A class pin takes a class however the rest of the tool names one (a Blueprint's asset path, a short name): the
        // engine itself takes only the class path, which for a Blueprint ends in _C.
        if (const UClass* Named = Category == UEdGraphSchema_K2::PC_Class && !Pin->DefaultObject && !bNone ? ResolveClassByName(Trimmed) : nullptr)
        {
            Schema->TrySetDefaultValue(*Pin, Named->GetPathName());
        }
        // A call written without its target gives that place its first value ((... SetMovementMode "MOVE_Falling")).
        const UClass* Acts = Pin->PinName == UEdGraphSchema_K2::PN_Self ? Cast<UClass>(Pin->PinType.PinSubCategoryObject.Get()) : nullptr;
        return Pin->DefaultObject || bNone ? true
            : Fail(Acts ? FString::Printf(TEXT("%s acts on a %s, which goes first or as :self, and \"%s\" is none."), *Where(), *Acts->GetName(), *Value)
                        : FString::Printf(TEXT("%s: nothing loads from \"%s\" (an asset's object path, or a Blueprint class path ending in _C)."), *Where(), *Value));
    }
    const bool bNoSoft = bNone && (Category == UEdGraphSchema_K2::PC_SoftObject || Category == UEdGraphSchema_K2::PC_SoftClass);
    const bool bDropped = Pin->DefaultValue == Before && !Trimmed.IsEmpty() && Trimmed != TEXT("0") && !bNoSoft;
    FString Why = bDropped ? Schema->IsPinDefaultValid(Pin, Value, nullptr, FText::GetEmpty()) : FString();
    // An enum's value goes by its label too ("Open"): a Blueprint enum's own names are NewEnumerator0 and on.
    const UEnum* Enum = Cast<UEnum>(Pin->PinType.PinSubCategoryObject.Get());
    int64 Labelled = 0;
    if (Why.IsEmpty() || (Enum && McpParseEnumToken(Enum, Trimmed, Labelled)))
    {
        if (!Why.IsEmpty()) Schema->TrySetDefaultValue(*Pin, Enum->GetNameStringByValue(Labelled));
        return true;
    }
    Why.RemoveFromEnd(TEXT("."));
    return Fail(FString::Printf(TEXT("%s cannot hold \"%s\": %s.%s"), *Where(), *Value, *Why, *WriteOpsParts::ValueHint(Pin, Enum)));
}

// Epic's _eval_binop and _eval_not: (op a b), (not a); a + with a quoted string is an Append, since Add takes numbers. More
// operands than two are more inputs on the one node, as the reader prints it: (and a b c).
bool FTranspiler::BinOp(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out)
{
    using namespace WriteOpsParts;
    const FString& Op = Call.Items[0].Text;
    const bool bNot = Op == TEXT("not");
    if (Op == TEXT("-") && Call.Items.Num() == 2)
    {
        return Negate(Call, Bindings, Flow, Out);
    }
    const int32 Takes = bNot ? 1 : 2;
    const int32 Given = Call.Items.Num() - 1;
    if (Given < Takes || (Given > Takes && !Emit::TakesMany(*Op)))
    {
        return Fail(FString::Printf(TEXT("(%s ...) takes %s %d argument(s), got %d."), *Op, Emit::TakesMany(*Op) ? TEXT("at least") : TEXT("exactly"), Takes, Given));
    }
    TArray<UEdGraphPin*> Pre;
    for (int32 At = 1; At < Call.Items.Num(); ++At)
    {
        UEdGraphPin*& Value = Pre.AddDefaulted_GetRef();
        // An operator is typed by its operands: a Select of literals is typed by them first (Make Literal nodes).
        if (Call.Items[At].Type == FSExpr::EType::List && (!Expr(Call.Items[At], Bindings, Flow, Value) || (Value && !SetWaitingLiterals(Value->GetOwningNode()))))
        {
            return false;
        }
    }
    // Beside a vector, a rotator or a colour a quoted tuple is one as well: (+ Where "0,0,100") was joined as text, and
    // (== Where "1,2,3") compared as text, which never matched. Other words beside one are text: (+ "at " Where).
    TArray<FName> Kinds;
    for (int32 At = 0; At < Pre.Num(); ++At)
    {
        Kinds.Add(OperandCategory(Call.Items[At + 1], Pre[At], Bindings));
    }
    const bool bStruct = Kinds.Contains(UEdGraphSchema_K2::PC_Struct);
    bool bText = false;
    for (int32 At = 0; At < Pre.Num(); ++At)
    {
        const bool bTuple = bStruct && IsQuoted(Call.Items[At + 1]) && IsTuple(Call.Items[At + 1].Text);
        Kinds[At] = bTuple ? UEdGraphSchema_K2::PC_Struct : Kinds[At];
        bText |= IsQuoted(Call.Items[At + 1]) && !bTuple;
    }
    const bool bAppend = Op == TEXT("+") && !Call.Items[0].bTyped && bText;
    const FString TypeId = bNot ? FString(TEXT("Math|Boolean|NOTBoolean")) : bAppend ? FString(TEXT("Utilities|String|Append"))
        : TypedOperator(Op, Kinds[0], Kinds[1]);
    UEdGraphNode* Node = Create(TypeId, true);
    while (Node && DataPins(Node, true).Num() < Given)
    {
        if (!AddPin(Node, FString()))
        {
            return Fail(FString::Printf(TEXT("(%s ...) holds %d operands at most, got %d: nest the rest."), *Op, DataPins(Node, true).Num(), Given));
        }
    }
    const TArray<UEdGraphPin*> Ins = DataPins(Node, true);
    // An operator takes its type from what is wired into it, so the wired operands go first. A literal set before them typed
    // it by itself through a Make Literal node: "" beside an object ((!= "" Pawn)), "0,40,70" beside a vector, and a whole
    // number beside a formula, where (* 260 (- 1 Phase)) became int * int and cut the formula's decimals without a word.
    // Among the wired, the lowest type first: an operator lifts what it holds when a higher type comes, while a lower one that
    // comes after it is made to fit. Beside a vector (* 2.3 x) became vector * vector, and lost the float input it also fed.
    TArray<int32> Order;
    for (int32 At = 0; At < Pre.Num() && At < Ins.Num(); ++At)
    {
        Order.Add(At);
    }
    Order.StableSort([&Kinds](int32 A, int32 B) { return LiftOf(Kinds[A]) < LiftOf(Kinds[B]); });
    for (const bool bLiterals : {false, true})
    {
        for (const int32 At : Order)
        {
            const FSExpr& Value = Call.Items[At + 1];
            const bool bLiteral = Value.Type != FSExpr::EType::List && Value.Type != FSExpr::EType::Symbol;
            if (bLiteral != bLiterals)
            {
                continue;
            }
            // Beside a byte a whole number is reckoned as one (Make Literal Int types the operator): a byte's own + - * / wraps at
            // 256, and its pin drops a number over 255. An operator read from a title (Byte+Byte) keeps its bytes while the number fits.
            const bool bByte = Value.Type == FSExpr::EType::Int && Ins[At]->PinType.PinCategory == UEdGraphSchema_K2::PC_Byte;
            const int64 Number = bByte ? FCString::Atoi64(*Value.Text) : 0;
            const bool bWraps = !Call.Items[0].bTyped && FCString::Strstr(TEXT("+-*/"), *Op) != nullptr;
            UEdGraphPin* Whole = bByte && (bWraps || Number < 0 || Number > 255) ? MakeLiteral(Value) : nullptr;
            if (Whole ? !Connect(Whole, Ins[At]) : !WireWithPre(Value, Ins[At], Pre[At], Bindings, Flow))
            {
                return false;
            }
        }
    }
    const TArray<UEdGraphPin*> Outs = DataPins(Node, false);
    Out = Outs.Num() > 0 ? Outs[0] : nullptr;
    return Node != nullptr;
}

bool FTranspiler::Component(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out)
{
    using namespace WriteOpsParts;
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
    FString Outputs;
    for (UEdGraphPin* Pin : Beside)
    {
        const FString Name = Emit::SanitizePinName(Pin->PinName.ToString());
        if (Beside.Num() > 1 && Name == Emit::SanitizePinName(Attr) && (!Found || Call.Items[1].Type == FSExpr::EType::List))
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

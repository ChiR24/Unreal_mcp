#include "Domains/BlueprintGraph/Code/McpGraphCodeEmit.h"
#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"
#include "K2Node_PromotableOperator.h"
#include "Kismet/KismetMathLibrary.h"

namespace McpGraphCode
{
namespace Write
{
namespace WriteOpsParts
{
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

bool IsNumber(FName Category)
{
    return Category == UEdGraphSchema_K2::PC_Byte || Category == UEdGraphSchema_K2::PC_Int || Category == UEdGraphSchema_K2::PC_Int64 || Category == UEdGraphSchema_K2::PC_Real;
}

// The library's own function of a struct and a number (Multiply_VectorFloat), by the id the reader prints; empty when it has none.
FString BesideNumber(const FString& Op, const UObject* Struct)
{
    const TCHAR* const Verb = Op == TEXT("+") ? TEXT("Add") : Op == TEXT("-") ? TEXT("Subtract") : Op == TEXT("*") ? TEXT("Multiply") : Op == TEXT("/") ? TEXT("Divide") : nullptr;
    const UFunction* const Function = Verb && Struct ? UKismetMathLibrary::StaticClass()->FindFunctionByName(*FString::Printf(TEXT("%s_%sFloat"), Verb, *Struct->GetName())) : nullptr;
    return Function ? (MemberCategory(Function, nullptr) + TEXT("|") + Function->GetMetaData(TEXT("DisplayName"))).Replace(TEXT(" "), TEXT("")) : FString();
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
    const UObject* Struct = nullptr;
    for (int32 At = 0; At < Pre.Num(); ++At)
    {
        const FEdGraphPinType Type = OperandType(Call.Items[At + 1], Pre[At], Bindings);
        Kinds.Add(Type.PinCategory);
        Struct = !Struct && Type.PinCategory == UEdGraphSchema_K2::PC_Struct ? Type.PinSubCategoryObject.Get() : Struct;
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
    // Beside a number a vector goes by the library's own function: the operator takes its type from what is wired first, so it refused a
    // vector that another operator made ((* (* Speed Flat) Left)), and so what the reader had printed of such a node. Of more than two, two at
    // a time; a number first trades places where it may.
    const FString Own = bStruct && !bText && Algo::AnyOf(Kinds, &IsNumber) ? BesideNumber(Op, Struct) : FString();
    const bool bNumberFirst = IsNumber(Kinds[0]);
    if (!Own.IsEmpty() && (Given > 2 || !bNumberFirst || Emit::TakesMany(*Op)))
    {
        FBindings Named = Bindings;
        FSExpr Twos = Call;
        for (int32 At = 0; At < Pre.Num(); ++At)
        {
            if (Pre[At]) // made already: it goes by a name, which no code can hold
            {
                Twos.Items[At + 1].Type = FSExpr::EType::Symbol;
                Twos.Items[At + 1].Text = FString::Printf(TEXT(" %d"), Named.Num());
                Named.Add(Twos.Items[At + 1].Text, Pre[At]);
            }
        }
        if (Given > 2)
        {
            const FSExpr Last = Twos.Items.Pop();
            const FSExpr Before = Twos;
            Twos.Items = {Call.Items[0], Before, Last};
            return BinOp(Twos, Named, Flow, Out);
        }
        if (bNumberFirst)
        {
            Twos.Items.Swap(1, 2);
        }
        Twos.Items[0].Text = Own;
        const TArray<UEdGraphPin*> Results = DataPins(CallNode(Twos, Named, Flow, {}, true), false);
        Out = Results.Num() > 0 ? Results[0] : nullptr;
        return Out != nullptr;
    }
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
} // namespace Write
} // namespace McpGraphCode

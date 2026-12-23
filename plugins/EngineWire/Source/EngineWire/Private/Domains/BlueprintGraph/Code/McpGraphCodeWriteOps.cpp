#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "BlueprintActionFilter.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"
#include "K2Node_PromotableOperator.h"
#include "UObject/UnrealType.h"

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

// The class a function's node takes first: a member function's own class (its target), else its first parameter that is
// not the hidden world context, when that is an object. Null otherwise.
const UClass* FirstTaken(const UFunction* Function)
{
    if (!Function || !Function->HasAnyFunctionFlags(FUNC_Static))
    {
        return Function ? Function->GetOwnerClass() : nullptr;
    }
    const FString Context = Function->GetMetaData(TEXT("WorldContext"));
    for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
    {
        if (!It->HasAnyPropertyFlags(CPF_ReturnParm | CPF_OutParm) && It->GetName() != Context)
        {
            const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(*It);
            return Object ? Object->PropertyClass : nullptr;
        }
    }
    return nullptr;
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
        return Pin->DefaultObject || bNone ? true
            : Fail(FString::Printf(TEXT("%s: nothing loads from \"%s\" (an asset's object path, or a Blueprint class path ending in _C)."), *Where(), *Value));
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

// Several entries can share one id (Rendering|Material|SetVectorParameterValue: a Material Instance Dynamic's own, and
// the Kismet Material Library's for a parameter collection), and the first by owner path was taken whatever the code
// passed. An object first argument decides: the entry whose node takes that object's class.
// With no object given, the call is on the Blueprint itself: Pawn|GetControlRotation is both the pawn's and the
// controller's, and the controller's (first by owner path) left a pawn's node with a Target no one could wire.
const FMenuEntry* ByFirstArgument(const TArray<FMenuEntry>& Menu, const FMenuEntry* Found, const UEdGraphPin* First, const UClass* Self)
{
    using namespace WriteOpsParts;
    const UClass* Given = First && First->PinType.PinCategory == UEdGraphSchema_K2::PC_Object
                              ? Cast<UClass>(First->PinType.PinSubCategoryObject.Get()) : nullptr;
    const auto MemberOf = [](const FMenuEntry& Entry) -> const UClass*
    {
        const UFunction* Function = FBlueprintActionInfo(Entry.Owner, Entry.Spawner).GetAssociatedFunction();
        return Function && !Function->HasAnyFunctionFlags(FUNC_Static) ? Function->GetOwnerClass() : nullptr;
    };
    const UClass* FoundMember = Found && !Given ? MemberOf(*Found) : nullptr;
    for (int32 At = 0; FoundMember && Self && !Self->IsChildOf(FoundMember) && At < Menu.Num(); ++At)
    {
        const UClass* Member = MemberOf(Menu[At]);
        if (Menu[At].Id.Equals(Found->Id, ESearchCase::CaseSensitive) && Member && Self->IsChildOf(Member))
        {
            return &Menu[At];
        }
    }
    if (!Found || !Given)
    {
        return Found;
    }
    for (const FMenuEntry& Entry : Menu)
    {
        const UClass* Takes = FirstTaken(FBlueprintActionInfo(Entry.Owner, Entry.Spawner).GetAssociatedFunction());
        if (Entry.Id.Equals(Found->Id, ESearchCase::CaseSensitive) && Takes && Given->IsChildOf(Takes))
        {
            return &Entry;
        }
    }
    // A class's own variant is often titled apart: an editable text box's GetText reads Widget|GetText(TextBox) beside the
    // text block's Widget|GetText, so the plain id gave a node the box could not be wired to. The variant whose title
    // is the id plus a parenthesised qualifier and whose node takes the given object stands in.
    const UClass* FoundTakes = FirstTaken(FBlueprintActionInfo(Found->Owner, Found->Spawner).GetAssociatedFunction());
    if (FoundTakes && !Given->IsChildOf(FoundTakes))
    {
        for (const FMenuEntry& Entry : Menu)
        {
            const UClass* Takes = FirstTaken(FBlueprintActionInfo(Entry.Owner, Entry.Spawner).GetAssociatedFunction());
            if (Entry.Id.StartsWith(Found->Id + TEXT("("), ESearchCase::CaseSensitive) && Takes && Given->IsChildOf(Takes))
            {
                return &Entry;
            }
        }
    }
    return Found;
}

// Epic's _eval_binop and _eval_not: (op a b), (not a); a + with a quoted string is an Append, since Add takes numbers.
bool FTranspiler::BinOp(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out)
{
    using namespace WriteOpsParts;
    const FString& Op = Call.Items[0].Text;
    const bool bNot = Op == TEXT("not");
    if (Op == TEXT("-") && Call.Items.Num() == 2)
    {
        return Negate(Call, Bindings, Flow, Out);
    }
    if (Call.Items.Num() != (bNot ? 2 : 3))
    {
        return Fail(FString::Printf(TEXT("(%s ...) takes exactly %d argument(s), got %d."), *Op, bNot ? 1 : 2, Call.Items.Num() - 1));
    }
    const bool bAppend = Op == TEXT("+") && !Call.Items[0].bTyped && (IsQuoted(Call.Items[1]) || IsQuoted(Call.Items[2]));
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
    const FString TypeId = bNot ? FString(TEXT("Math|Boolean|NOTBoolean")) : bAppend ? FString(TEXT("Utilities|String|Append"))
        : TypedOperator(Op, OperandCategory(Call.Items[1], Pre[0], Bindings), OperandCategory(Call.Items[2], Pre[1], Bindings));
    UEdGraphNode* Node = Create(TypeId, true);
    const TArray<UEdGraphPin*> Ins = DataPins(Node, true);
    // An operator takes its type from what is wired into it, so the wired operands go first. A literal set before them typed
    // it by itself through a Make Literal node: "" beside an object ((!= "" Pawn)), "0,40,70" beside a vector, and a whole
    // number beside a formula, where (* 260 (- 1 Phase)) became int * int and cut the formula's decimals without a word.
    for (const bool bLiterals : {false, true})
    {
        for (int32 At = 0; Node && At < Pre.Num() && At < Ins.Num(); ++At)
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
    if (!Found)
    {
        return Fail(FString::Printf(TEXT("No component .%s; there are .x .y .z .pitch .yaw .roll .location .rotation .scale."), *Attr));
    }
    UEdGraphPin* Source = nullptr;
    if (Call.Items.Num() > 1 && !Expr(Call.Items[1], Bindings, Flow, Source))
    {
        return false;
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

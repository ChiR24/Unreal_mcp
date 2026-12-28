#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Algo/AllOf.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "K2Node_AddPinInterface.h"
#include "K2Node_Variable.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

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

// An object, class or interface pin: compared with == or != only to another reference, or to "" (None).
bool IsReference(FName Category)
{
    return Category == UEdGraphSchema_K2::PC_Object || Category == UEdGraphSchema_K2::PC_Class || Category == UEdGraphSchema_K2::PC_SoftObject
        || Category == UEdGraphSchema_K2::PC_SoftClass || Category == UEdGraphSchema_K2::PC_Interface;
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

FEdGraphPinType FTranspiler::OperandType(const FSExpr& Value, const UEdGraphPin* Pre, const FBindings& Bindings) const
{
    const bool bName = Value.Type == FSExpr::EType::Symbol;
    const UEdGraphPin* const From = Pre ? Pre : bName ? Bindings.FindRef(MeantName(Value.Text, Bindings)) : nullptr;
    FEdGraphPinType Type;
    if (const FProperty* const Own = !From && bName ? OwnMember(Value.Text) : nullptr)
    {
        GetDefault<UEdGraphSchema_K2>()->ConvertPropertyToPinType(Own, Type);
        return Type;
    }
    Type.PinCategory = Value.Type == FSExpr::EType::String ? UEdGraphSchema_K2::PC_String : Value.Type == FSExpr::EType::Float ? UEdGraphSchema_K2::PC_Real
                     : Value.Type == FSExpr::EType::Int ? UEdGraphSchema_K2::PC_Int : NAME_None;
    return From ? From->PinType : Type;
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
    // A quoted value beside a reference is a null check, (!= Pawn ""): the operator, which takes on the reference's type and
    // reads "" as None. read_graph_as_code prints an unwired object operand so.
    if ((Op == TEXT("==") || Op == TEXT("!=")) && (A == UEdGraphSchema_K2::PC_String || B == UEdGraphSchema_K2::PC_String) && !IsReference(A) && !IsReference(B))
    {
        return Op == TEXT("==") ? TEXT("Utilities|String|EqualExactly(String)") : TEXT("Utilities|String|NotEqualExactly(String)");
    }
    const TCHAR* Id = OperatorTypeId(Op);
    return Id ? FString(Id) : FString();
}

// read_graph_as_code prints a math operator node by its title (Math|Vector|vector+vector, Math|Integer|int/int,
// Math|Float|float<float), but the menu offers each operator once, typed by what is wired into it: a head of that shape
// with two arguments is written as the operator form, (+ a b), so read, edit, write gives the same node. With a quoted
// operand it stays the function its title names: the operator gave "0,0,100" beside a wired number that number's type
// ((Math|Vector|vector*float "0,0,100" x)), and the vector was dropped. A title of two types stays its function too: the
// operator makes a vector times a number vector * vector, with the number made a vector as it compiles.
void OperatorHeadsToForms(TArray<FSExpr>& Exprs)
{
    static const TCHAR* const Ops[] = {TEXT("=="), TEXT("!="), TEXT("<="), TEXT(">="), TEXT("+"), TEXT("-"), TEXT("*"), TEXT("/"), TEXT("<"), TEXT(">")};
    const auto IsTypeWord = [](const FString& Word)
    {
        return !Word.IsEmpty() && Algo::AllOf(Word, [](TCHAR C) { return FChar::IsAlnum(C); });
    };
    for (FSExpr& Each : Exprs)
    {
        // Nothing, as other languages write it, is what the reader prints for an object input left empty.
        const bool bNull = Each.Type == FSExpr::EType::Symbol && (Each.Text == TEXT("null") || Each.Text == TEXT("nullptr") || Each.Text == TEXT("nil"));
        if (&Each != &Exprs[0] && (bNull || (Each.Type == FSExpr::EType::Symbol && Each.Text == TEXT("None"))))
        {
            Each.Type = FSExpr::EType::String;
            Each.Text = bNull ? FString() : Each.Text;
        }
        if (Each.Type != FSExpr::EType::List)
        {
            continue;
        }
        OperatorHeadsToForms(Each.Items);
        FSExpr* Head = Each.Items.Num() == 3 ? &Each.Items[0] : nullptr;
        const bool bQuoted = Head && (Each.Items[1].Type == FSExpr::EType::String || Each.Items[2].Type == FSExpr::EType::String);
        FString Title;
        if (!Head || Head->Type != FSExpr::EType::Symbol || !Head->Text.StartsWith(TEXT("Math|"))
            || !Head->Text.Split(TEXT("|"), nullptr, &Title, ESearchCase::CaseSensitive, ESearchDir::FromEnd) || (bQuoted && MathFunctionOf(Head->Text)))
        {
            continue;
        }
        for (const TCHAR* Op : Ops)
        {
            FString Left, Right;
            if (Title.Split(Op, &Left, &Right, ESearchCase::CaseSensitive) && IsTypeWord(Left) && IsTypeWord(Right))
            {
                if (Left.Equals(Right, ESearchCase::IgnoreCase) || !MathFunctionOf(Head->Text))
                {
                    Head->Text = Op;
                    Head->bTyped = true;
                }
                break;
            }
        }
    }
}

// Epic's _create_call_node, past the node: positional arguments into the data inputs in order, then each :Pin by its name.
// The inputs are read again for every argument, since one can add pins: a class set or wired into Create Widget, Spawn
// Actor from Class or Construct Object from Class gives the node that class's expose-on-spawn pins (the node's
// PinDefaultValueChanged, as in the editor), which the arguments after it fill. A :Pin the node has only once another
// argument ran (a spawn pin named before :Class) waits for it. A call on the Blueprint itself keeps its target (self, an
// impure call's first input) unwired, as read_graph_as_code leaves it out: the target takes the first positional argument
// only when every input has one or its type says so, and :self names it otherwise. Epic's writer always gave it that.
bool FTranspiler::Fill(UEdGraphNode* Node, const FString& TypeId, TArray<FArg> Args, const FBindings& Bindings, FFlow& Flow)
{
    const int32 Positional = Args.FilterByPredicate([](const FArg& Each) { return Each.Pin.IsEmpty(); }).Num();
    // A member variable made on self (Variables|Actor|SetCustomTimeDilation in an Actor Blueprint) given one argument more
    // than it shows is about another object: its reference turns external, as the node made off another actor's pin is,
    // and its Target takes the argument after the value, in pin order as read_graph_as_code prints such a node
    // ((Variables|Actor|SetCustomTimeDilation 0.5 Other)), or named :self as any call's Target is. Only the self form was on the menu.
    UK2Node_Variable* Member = Cast<UK2Node_Variable>(Node);
    const bool bNamedTarget = Args.ContainsByPredicate([](const FArg& Each) { return Each.Pin == TEXT("self"); });
    if (Member && Member->VariableReference.IsSelfContext() &&
        (bNamedTarget || Positional == DataPins(Node, true).FilterByPredicate([](const UEdGraphPin* Pin) { return !Pin->bHidden; }).Num() + 1))
    {
        Member->VariableReference.SetExternalMember(Member->GetVarName(), Member->VariableReference.GetMemberParentClass(Member->GetBlueprintClassFromNode()));
        // ReconstructNode makes the node's pins anew: the flow's pending exec output (its then, taken when it was wired)
        // is looked up again by name, else the next statement wired from a freed pin and the editor crashed.
        TArray<TPair<int32, FName>> Pending;
        for (int32 At = 0; At < Flow.Pending.Num(); ++At)
        {
            if (Flow.Pending[At] && Flow.Pending[At]->GetOwningNodeUnchecked() == Member)
            {
                Pending.Add({At, Flow.Pending[At]->PinName});
            }
        }
        Member->ReconstructNode();
        for (const TPair<int32, FName>& Each : Pending)
        {
            Flow.Pending[Each.Key] = Member->FindPin(Each.Value, EGPD_Output);
        }
    }
    const auto NamesOf = [](const TArray<UEdGraphPin*>& Pins) { return FString::JoinBy(Pins, TEXT(", "), [](const UEdGraphPin* Each) { return Each->PinName.ToString(); }); };
    const TArray<UEdGraphPin*> First = DataPins(Node, true);
    // A target written first with trailing defaults left out ((Transformation|SetActorLocation Rider Where)) is known by its
    // type: the target takes it and the first input does not.
    const UEdGraphPin* Lead = Positional == 0 ? nullptr : Args[0].Pre ? Args[0].Pre
                              : Args[0].Value->Type == FSExpr::EType::Symbol ? Bindings.FindRef(MeantName(Args[0].Value->Text, Bindings)) : nullptr;
    const auto Takes = [this, Lead](const UEdGraphPin* In) { return Graph->GetSchema()->CanCreateConnection(Lead, In).Response != CONNECT_RESPONSE_DISALLOW; };
    const bool bTargetFirst = Lead && First.Num() > 1 && !Takes(First[1]) && Takes(First[0]);
    // A setter shows its value before its target. Written the way every call is, (SetMaxWalkSpeed Movement 600), it is known by type as well.
    if (Member && Lead && Args.Num() == 2 && Positional == 2 && First.Num() == 2 && !Takes(First[0]) && Takes(First[1]))
    {
        Args.Swap(0, 1);
    }
    const int32 Skipped = First.Num() > 0 && Positional < First.Num() && IsSelfTarget(Blueprint, First[0]) && !bTargetFirst ? 1 : 0;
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
                return Fail(FString::Printf(TEXT("%s took %d positional argument(s) but has %d data input(s): %s."), *TypeId, Positional, Ins.Num(), *NamesOf(Ins)));
            }
            if (!Pin && Pass == 0)
            {
                ++At;
                continue;
            }
            if (!Pin)
            {
                // The names it does take, so a near miss (HideCursorDuringCapture for bHideCursorDuringCapture) is fixed in one go.
                return Fail(FString::Printf(TEXT("%s has no input pin %s; its inputs are %s."), *TypeId, *Arg.Pin, Ins.Num() > 0 ? *NamesOf(Ins) : TEXT("none")));
            }
            Next += Arg.Pin.IsEmpty() ? 1 : 0;
            if (!WireWithPre(*Arg.Value, Pin, Arg.Pre, Bindings, Flow))
            {
                // Code written with a target first and trailing defaults left out lands here: say why the target was skipped. Else an input was
                // passed over, a sound's Rotation before its volume: the names in their order mend it in one go.
                const TArray<UEdGraphPin*> Now = DataPins(Node, true); // the try may have made them anew
                const bool bOrder = Arg.Pin.IsEmpty() && Now.Num() > 2 && !Error.Contains(TEXT("Undefined variable"));
                Error += Skipped && Arg.Pin.IsEmpty() && Next == 2 ? FString(TEXT(" The call's Target (self) was left unwired, the Blueprint itself: a Target "
                                                                                  "takes the first argument only when every input has one, else :self names it."))
                         : bOrder ? FString::Printf(TEXT(" Its inputs in order: %s. By name (:%s value) one goes past those before it."), *NamesOf(Now), *Now.Last()->PinName.ToString()) : FString();
                return false;
            }
            Args.RemoveAt(At);
        }
    }
    return true;
}

UEdGraphPin* FTranspiler::MakeLiteral(const FSExpr& Value)
{
    // A whole number written where a Make Literal Float stood keeps that node.
    const TCHAR* Kind = WriteValueParts::LiteralNode(Value.Type);
    const TCHAR* Decimal = WriteValueParts::LiteralNode(FSExpr::EType::Float);
    UEdGraphNode* Node = Create(Value.Type == FSExpr::EType::Int && ReusableOf(Decimal) ? Decimal : Kind);
    const TArray<UEdGraphPin*> Ins = DataPins(Node, true);
    const TArray<UEdGraphPin*> Outs = DataPins(Node, false);
    if (Ins.Num() > 0 && !SetValue(Ins[0], LiteralText(Value)))
    {
        return nullptr;
    }
    return Outs.Num() > 0 ? Outs[0] : nullptr;
}
TSharedPtr<FJsonObject> PlayCheck(const TArray<FSExpr>& Forms, const UBlueprint* Blueprint)
{
    TArray<FString> Expect;
    TFunction<void(const FSExpr&)> Walk = [&](const FSExpr& E) {
        if (E.Type != FSExpr::EType::List || Expect.Num() >= 8) return;
        const bool bPrint = E.Items.Num() > 1 && E.Items[0].Type == FSExpr::EType::Symbol && E.Items[0].Text.EndsWith(TEXT("PrintString"));
        if (bPrint && E.Items[1].Type == FSExpr::EType::String && !E.Items[1].Text.IsEmpty())
        {
            Expect.AddUnique(FString::Printf(TEXT("logged \"%s\" >= 1"), *E.Items[1].Text.ReplaceCharWithEscapedChar()));
        }
        for (const FSExpr& Item : E.Items) Walk(Item);
    };
    for (const FSExpr& Form : Forms)
    {
        if (Form.Items.Num() > 0 && Form.Items[0].Text == TEXT("event")) Walk(Form);
    }
    if (Expect.Num() == 0) return nullptr;
    // The Blueprint's actors in the open level: with none, an actor Blueprint is spawned into the Play world for the check.
    UClass* Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
    const FString SpawnClass = Class && Class->IsChildOf(AActor::StaticClass()) ? Blueprint->GetPathName() : FString();
    UWorld* EditorWorld = McpHandlerUtils::GetEditorWorld();
    int32 Instances = 0;
    if (EditorWorld && !SpawnClass.IsEmpty())
    {
        for (TActorIterator<AActor> It(EditorWorld, TSubclassOf<AActor>(Class)); It; ++It) ++Instances;
    }
    TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
    Params->SetArrayField(TEXT("assertions"), McpHandlerUtils::ToJsonStringArray(Expect));
    // With no instance placed, the check brings one into the Play world alone: placing one was a level edit that a task
    // forbidding it made the model decline, so the logic went unchecked.
    const bool bSpawn = Instances == 0 && !SpawnClass.IsEmpty();
    if (bSpawn)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("class"), SpawnClass);
        Params->SetArrayField(TEXT("spawn"), {MakeShared<FJsonValueObject>(Row)});
    }
    TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>();
    Check->SetStringField(TEXT("why"), Instances > 0
        ? TEXT("Compiling proves the nodes connect, not that the events run: this call plays the open level and judges what the code prints in the running game.")
        : bSpawn ? TEXT("Compiling proves the nodes connect, not that the events run: this call plays the open level with one of this Blueprint spawned into the Play world only (the level and the disk are not changed) and judges what the code prints.")
        : TEXT("Compiling proves the nodes connect, not that the events run, and no instance of this Blueprint is in the open level, so none would: place one (control_actor.spawn_blueprint), then run this call."));
    Check->SetObjectField(TEXT("nextCall"), McpHandlerUtils::MakeExecuteCall(TEXT("control_editor"), TEXT("run_play_tests"), Params));
    return Check;
}
} // namespace Write
} // namespace McpGraphCode

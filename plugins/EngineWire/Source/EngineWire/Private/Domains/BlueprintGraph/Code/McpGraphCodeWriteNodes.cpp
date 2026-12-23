#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Domains/BlueprintGraph/Expression/McpBPGraphMathExpr.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Foundation/BridgeHelpers/Blueprints/McpStandardMacros.h"

#include "BlueprintActionFilter.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_MathExpression.h"
#include "K2Node_PromotableOperator.h"
#include "UObject/UnrealType.h"

namespace McpGraphCode
{
namespace Write
{
namespace WriteNodeParts
{
// The reader prints a Math Expression node as |formula (it has no menu category): one is made with that formula, as
// edit_graph's set_node_property Expression makes it. Null when the formula leaves the node no output (it did not parse),
// and for a bare title with no operator or call in it: that is a node id the menu lacks, not a formula.
UEdGraphNode* MathExpression(UEdGraph* Graph, const FString& Formula)
{
    if (Formula.FindLastCharByPredicate([](TCHAR Ch) { return FCString::Strchr(TEXT("+-*/%()<>=!&^"), Ch) != nullptr; }) == INDEX_NONE)
    {
        return nullptr;
    }
    FGraphNodeCreator<UK2Node_MathExpression> Creator(*Graph);
    UK2Node_MathExpression* Node = Creator.CreateNode(false);
    Creator.Finalize();
    McpBlueprintGraphHandlers::McpTrySetNodeAssetPropertyForMcp(Node, TEXT("Expression"), McpBlueprintMathExpression::RewriteUnaryMinus(Formula));
    if (Node->Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin && Pin->Direction == EGPD_Output && !Pin->bOrphanedPin; }))
    {
        return Node;
    }
    Node->DestroyNode();
    return nullptr;
}

// A loop or gate the action menu does not name: the StandardMacros graph of that title.
UEdGraphNode* StandardMacro(UEdGraph* Graph, const FString& TitleKey)
{
    UBlueprint* Macros = McpStandardMacros();
    UEdGraph* Macro = nullptr;
    if (!Macros)
    {
        return nullptr;
    }
    for (UEdGraph* Each : Macros->MacroGraphs)
    {
        if (Each && MenuTitleKey(Each->GetName()) == TitleKey)
        {
            Macro = Each;
            break;
        }
    }
    if (!Macro)
    {
        return nullptr;
    }
    FGraphNodeCreator<UK2Node_MacroInstance> Creator(*Graph);
    UK2Node_MacroInstance* Node = Creator.CreateNode(false);
    Node->SetMacroGraph(Macro);
    Creator.Finalize();
    return Node;
}
} // namespace WriteNodeParts

TArray<UEdGraphPin*> DataPins(UEdGraphNode* Node, bool bInputs)
{
    TArray<UEdGraphPin*> Pins;
    if (!Node)
    {
        return Pins;
    }
    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (Pin && !Pin->bHidden && (Pin->Direction == EGPD_Input) == bInputs && Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Exec &&
            !(Pin->Direction == EGPD_Output && Pin->PinName == TEXT("OutputDelegate")))
        {
            Pins.Add(Pin);
        }
    }
    return Pins;
}

UEdGraphPin* DataPin(UEdGraphNode* Node, bool bInput, const TCHAR* Name)
{
    for (UEdGraphPin* Pin : DataPins(Node, bInput))
    {
        if (Pin->PinName == Name)
        {
            return Pin;
        }
    }
    return nullptr;
}

UEdGraphPin* ExecPin(UEdGraphNode* Node, bool bInput, const FString& Name)
{
    if (!Node)
    {
        return nullptr;
    }
    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (Pin && !Pin->bHidden && (Pin->Direction == EGPD_Input) == bInput && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec &&
            (Name.IsEmpty() || Pin->PinName.ToString().Equals(Name, ESearchCase::CaseSensitive)))
        {
            return Pin;
        }
    }
    return nullptr;
}

bool FTranspiler::Fail(const FString& Message)
{
    Error = Line > 0 ? FString::Printf(TEXT("Line %d: %s"), Line, *Message) : Message;
    return false;
}

// Epic's create_node: a named custom event, else the menu entry with that id (FindMenuEntry: any case when no exact one,
// a value-giving function first for a value), else a StandardMacros graph of that title.
UEdGraphNode* FTranspiler::Create(const FString& TypeId, bool bValue, const UEdGraphPin* First)
{
    using namespace WriteNodeParts;
    if (UEdGraphNode* Reused = Reuse(TypeId))
    {
        return Reused;
    }
    UEdGraphNode* Node = nullptr;
    const FString CustomEvent = TEXT("AddEvent|Custom|");
    if (TypeId.StartsWith(CustomEvent, ESearchCase::CaseSensitive))
    {
        FGraphNodeCreator<UK2Node_CustomEvent> Creator(*Graph);
        UK2Node_CustomEvent* Event = Creator.CreateNode(false);
        Event->CustomFunctionName = FName(*TypeId.Mid(CustomEvent.Len()));
        Creator.Finalize();
        Node = Event;
    }
    else
    {
        FollowMenu();
        const FMenuEntry* Found = ByFirstArgument(Menu, FindMenuEntry(Menu, TypeId, bValue), First,
                                                 Blueprint->SkeletonGeneratedClass ? Blueprint->SkeletonGeneratedClass : Blueprint->GeneratedClass);
        if (Found)
        {
            const FBlueprintActionInfo Info(Found->Owner, Found->Spawner);
            Node = Found->Spawner->Invoke(Graph, Info.GetBindings(), FVector2D::ZeroVector);
        }
        Node = Node ? Node : ComponentEvent(Blueprint, Graph, TypeId);
        Node = Node ? Node : MathFunction(Graph, TypeId);
        Node = Node ? Node : StandardMacro(Graph, MenuTitleKey(TypeId));
        Node = Node || !TypeId.StartsWith(TEXT("|"), ESearchCase::CaseSensitive) ? Node : MathExpression(Graph, TypeId.Mid(1));
    }
    if (!Node)
    {
        TArray<FString> Offered = OfferedIds(Blueprint, Graph, Menu, TypeId);
        // The reader prints an engine event as EventBeginPlay; BeginPlay and ReceiveBeginPlay are offered that id.
        FString EventTitle = TypeId;
        if (Offered.Num() == 0 && EventTitle.RemoveFromStart(TEXT("AddEvent|")) && !EventTitle.StartsWith(TEXT("Event")))
        {
            EventTitle.RemoveFromStart(TEXT("Receive"));
            Offered = OfferedIds(Blueprint, Graph, Menu, TEXT("AddEvent|Event") + EventTitle);
        }
        Fail(Offered.Num() > 0 ? FString::Printf(TEXT("the menu of graph %s has no %s; it offers %s."), *Graph->GetName(), *TypeId, *FString::Join(Offered, TEXT(", ")))
                               : FString::Printf(TEXT("the menu of graph %s has no node %s (a type id is Category|Title, spaces removed, as read_graph_as_code prints it)."), *Graph->GetName(), *TypeId));
        return nullptr;
    }
    Made.Add(Node, Line);
    return Node;
}

// A cast inside an expression is a value: made as a step, it ran in the flow and stopped it when the cast failed, so
// (if (IsValid (CastToGM_Brawl ...)) ...) never ran its false side and nothing after it ran either. The value a
// statement binds a name to stays a step, as read_graph_as_code prints a cast node that runs in the flow.
void PureCastAsValue(UEdGraphNode* Node, bool bValue)
{
    UK2Node_DynamicCast* CastNode = bValue ? Cast<UK2Node_DynamicCast>(Node) : nullptr;
    if (CastNode && !CastNode->IsNodePure())
    {
        CastNode->SetPurity(true);
    }
}

bool FTranspiler::Connect(UEdGraphPin* Out, UEdGraphPin* In)
{
    // A Select waiting with literal options (Select) takes In's type and then sets them; into a pin with no type of its
    // own, they type it first, but into another Select's option it waits with that Select.
    UEdGraphNode* Waiting = Out && In && WaitingLiterals.Contains(Out->GetOwningNode()) ? Out->GetOwningNode() : nullptr;
    const bool bTyped = In && In->PinType.PinCategory != UEdGraphSchema_K2::PC_Wildcard;
    if (Waiting && !bTyped && !IsSelectOption(In) && !SetWaitingLiterals(Waiting))
    {
        return false;
    }
    if (Out && In && Graph->GetSchema()->TryCreateConnection(Out, In))
    {
        return !Waiting || !bTyped || SetWaitingLiterals(Waiting);
    }
    return Fail(FString::Printf(TEXT("%s.%s cannot be wired to %s.%s."), Out ? *Out->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString() : TEXT("?"),
                                Out ? *Out->PinName.ToString() : TEXT("?"), In ? *In->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString() : TEXT("?"),
                                In ? *In->PinName.ToString() : TEXT("?")));
}

// Every exec output the flow waits on into the node's exec input; false when it has none or nothing waits.
bool FTranspiler::WireExec(UEdGraphNode* Node, FFlow& Flow)
{
    UEdGraphPin* In = ExecPin(Node, true, FString());
    if (In && !TagForExec.IsEmpty())
    {
        Tagged.FindOrAdd(TagForExec) = Node;
        TagForExec.Reset();
    }
    if (!In || Flow.Pending.Num() == 0)
    {
        return false;
    }
    for (UEdGraphPin* Out : Flow.Pending)
    {
        if (!Connect(Out, In))
        {
            return false;
        }
    }
    return true;
}

UEdGraphPin* FTranspiler::Bound(const FString& Name, const FBindings& Bindings)
{
    if (UEdGraphPin* const* Pin = Bindings.Find(Name))
    {
        return *Pin;
    }
    TArray<FString> Names;
    Bindings.GetKeys(Names);
    Names.Sort();
    // A variable of the Blueprint is no name the code binds: its getter and setter are menu entries.
    const UClass* Class = Blueprint ? Blueprint->SkeletonGeneratedClass.Get() : nullptr;
    const bool bMember = Class && FindFProperty<FProperty>(Class, FName(*Name)) != nullptr;
    Fail(Name.StartsWith(TEXT("/")) ? FString::Printf(TEXT("\"%s\" looks like a class path or asset reference: quote it, \"%s\"."), *Name, *Name)
         : bMember ? FString::Printf(TEXT("\"%s\" is a variable of the Blueprint, not a name this code binds: read it with its getter and write "
                                          "it with its setter, as read_graph_as_code prints them (Variables|Get%s and Variables|Set%s, with its "
                                          "category between when it has one)."), *Name, *Name, *Name)
                   : FString::Printf(TEXT("Undefined variable \"%s\". Available: %s."), *Name, *FString::Join(Names, TEXT(", "))));
    return nullptr;
}

bool FTranspiler::WireArg(const FSExpr& Value, UEdGraphPin* Pin, const FBindings& Bindings, FFlow& Flow)
{
    if (Value.Type == FSExpr::EType::Symbol)
    {
        // A bare value of the pin's enum (AlwaysSpawn) is that value, as the quoted one is: a small model wrote it bare
        // and was told it was an undefined variable. A bound name of the same spelling still wins.
        const UEnum* Enum = Cast<UEnum>(Pin->PinType.PinSubCategoryObject.Get());
        if (Enum && !Bindings.Contains(Value.Text) && Enum->GetIndexByNameString(Value.Text) != INDEX_NONE)
        {
            return SetValue(Pin, Value.Text);
        }
        UEdGraphPin* Source = Bound(Value.Text, Bindings);
        return Source && Connect(Source, Pin);
    }
    if (Value.Type == FSExpr::EType::List)
    {
        UEdGraphPin* Out = nullptr;
        return Expr(Value, Bindings, Flow, Out) && (!Out || Connect(Out, Pin));
    }
    // A literal into a pin with no type yet goes through a Make Literal node; others take it as the pin's value.
    // A number the pin's own type cannot hold (a float into an integer pin, any number into a vector) goes through a
    // Make Literal node too: a math operator takes it by changing that pin's type (vector * float, an integer divided
    // by a float made a float divide), and a pin that cannot take it refuses the code, where the engine would drop the
    // value silently and leave the pin at 0.
    const FName Category = Pin->PinType.PinCategory;
    const bool bNumber = Value.Type == FSExpr::EType::Int || Value.Type == FSExpr::EType::Float;
    const bool bIntegerPin = Category == UEdGraphSchema_K2::PC_Int || Category == UEdGraphSchema_K2::PC_Int64 || Category == UEdGraphSchema_K2::PC_Byte;
    // 0 for a struct input that holds nothing is how the reader prints one left unwired (a gameplay tag): it stays so.
    const bool bUnset = Value.Text == TEXT("0") && Pin->DefaultValue.IsEmpty() && !Pin->GetOwningNode()->IsA<UK2Node_PromotableOperator>();
    const bool bMismatch = bNumber && ((bIntegerPin && Value.Type == FSExpr::EType::Float) || (Category == UEdGraphSchema_K2::PC_Struct && !bUnset));
    if (Category == UEdGraphSchema_K2::PC_Wildcard || bMismatch)
    {
        UEdGraphPin* Literal = MakeLiteral(Value);
        return Literal && Connect(Literal, Pin);
    }
    return SetValue(Pin, LiteralText(Value));
}

bool FTranspiler::WireWithPre(const FSExpr& Value, UEdGraphPin* Pin, UEdGraphPin* Pre, const FBindings& Bindings, FFlow& Flow)
{
    if (Value.Type == FSExpr::EType::List)
    {
        return !Pre || Connect(Pre, Pin);
    }
    return WireArg(Value, Pin, Bindings, Flow);
}
} // namespace Write
} // namespace McpGraphCode

// Values in write_graph_from_code that take their meaning from the input they feed: a Select of literals takes its type
// ((select dead "Hidden" "Visible") into a visibility), and a delegate binds against its signature, an event by its id
// ((AddEvent|Custom|OnHit) into Bind Event to OnHit) or a Create Event naming the function it binds
// ((EventDispatchers|CreateEvent :Function "OnTick") into Set Timer by Event), as read_graph_as_code prints them.
#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPActorBinding.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node.h"
#include "K2Node_CallFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_CreateDelegate.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Select.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet2/KismetEditorUtilities.h"

namespace McpGraphCode
{
namespace Write
{
namespace WriteFedParts
{
// The delegate of the graph's event with this id, as the reader names an event wired into a delegate input.
UEdGraphPin* EventDelegate(UEdGraph* Graph, const FString& TypeId)
{
    for (UEdGraphNode* Each : Graph->Nodes)
    {
        const UK2Node* Node = Cast<UK2Node>(Each);
        UEdGraphPin* Delegate = Node ? Each->FindPin(TEXT("OutputDelegate"), EGPD_Output) : nullptr;
        if (Delegate && TypeIdOf(Node).Equals(TypeId, ESearchCase::CaseSensitive))
        {
            return Delegate;
        }
    }
    return nullptr;
}

// What a Create Event on the Blueprint itself can bind: a function graph, a custom event (one this write made too, before
// any skeleton has it), or a function of its class or a parent class.
bool CanBind(const UBlueprint* Blueprint, const FName Name)
{
    for (const UEdGraph* Graph : Blueprint->FunctionGraphs)
    {
        if (Graph && Graph->GetFName() == Name)
        {
            return true;
        }
    }
    for (const UEdGraph* Graph : Blueprint->UbergraphPages)
    {
        for (const UEdGraphNode* Node : Graph ? Graph->Nodes : TArray<UEdGraphNode*>())
        {
            const UK2Node_CustomEvent* Event = Cast<UK2Node_CustomEvent>(Node);
            if (Event && Event->CustomFunctionName == Name)
            {
                return true;
            }
        }
    }
    const UClass* Class = Blueprint->SkeletonGeneratedClass ? Blueprint->SkeletonGeneratedClass : Blueprint->GeneratedClass;
    return Class && Class->FindFunctionByName(Name);
}
} // namespace WriteFedParts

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
        // A bare word that names nothing here is a value of the enum the Select is wired into (HitTestInvisible), if it is anything.
        const bool bWord = Value.Type == FSExpr::EType::Symbol && MeantName(Value.Text, Bindings).IsEmpty() &&
                           !(Blueprint->SkeletonGeneratedClass && FindFProperty<FProperty>(Blueprint->SkeletonGeneratedClass, FName(*Value.Text)));
        if (bWord || (Value.Type != FSExpr::EType::List && Value.Type != FSExpr::EType::Symbol))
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
        // Wired to a value taken by reference (Set Array Elem's Item) it took that type with the reference, and the engine
        // keeps no plain value on such a pin: (select A 3 7) came out 0 and 0. By value it is the same type and keeps them.
        for (UEdGraphPin* Pin : Each->Pins)
        {
            Pin->PinType.bIsReference = false;
            Pin->PinType.bIsConst = false;
        }
        for (const TPair<UEdGraphPin*, FSExpr>& Literal : Literals)
        {
            const TGuardValue<int32> Its(Line, Literal.Value.Line); // it can be set as the body ends, long after its statement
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

const UFunction* MathFunctionOf(const FString& TypeId)
{
    for (TFieldIterator<UFunction> It(UKismetMathLibrary::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
    {
        const FString Id = MemberCategory(*It, nullptr) + TEXT("|") + It->GetMetaData(TEXT("DisplayName"));
        if (Id.Replace(TEXT(" "), TEXT("")).Equals(TypeId, ESearchCase::IgnoreCase))
        {
            return *It;
        }
    }
    return nullptr;
}

UEdGraphNode* MathFunction(UEdGraph* Graph, const FString& TypeId)
{
    const UFunction* Function = MathFunctionOf(TypeId);
    if (!Function)
    {
        return nullptr;
    }
    FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
    UK2Node_CallFunction* Node = Creator.CreateNode(false);
    Node->SetFromFunction(Function);
    Creator.Finalize();
    return Node;
}

UEdGraphNode* ComponentEvent(UBlueprint* Blueprint, UEdGraph* Graph, const FString& TypeId)
{
    FString Id = TypeId, Event, Component;
    if (!Id.RemoveFromStart(TEXT("AddEvent|")) || !Id.RemoveFromEnd(TEXT(")")) || !Id.Split(TEXT("("), &Event, &Component))
    {
        return nullptr;
    }
    FObjectProperty* Property = McpFindComponentProperty(Blueprint->GeneratedClass, Component, /*bWidgets=*/true);
    TArray<FString> Assignable;
    FMulticastDelegateProperty* Delegate = Property ? McpFindMulticastDelegate(Property->PropertyClass, Event, Assignable) : nullptr;
    if (!Delegate || !Delegate->HasAnyPropertyFlags(CPF_BlueprintAssignable))
    {
        return nullptr;
    }
    // The one the Blueprint has already, on any page, as an ordinary event's spawner gives it: a second node binds as well,
    // so a button's click ran twice.
    if (const UK2Node_ComponentBoundEvent* Bound = FKismetEditorUtilities::FindBoundEventForComponent(Blueprint, Delegate->GetFName(), Property->GetFName()))
    {
        return const_cast<UK2Node_ComponentBoundEvent*>(Bound);
    }
    FGraphNodeCreator<UK2Node_ComponentBoundEvent> Creator(*Graph);
    UK2Node_ComponentBoundEvent* Node = Creator.CreateNode(false);
    Node->InitializeComponentBoundEventParams(Property, Delegate);
    Creator.Finalize();
    return Node;
}

// (AddEvent|Custom|Name) as a value is that event bound to a delegate (Bind Event to OnFinished): the reader prints it so.
// Its own form made it before any body ran; a custom event no form names is made. Making a second one of the same name and
// reading its outputs, as a call, refused the reader's own text.
bool FTranspiler::EventValue(const FString& TypeId, UEdGraphPin*& Out)
{
    Out = WriteFedParts::EventDelegate(Graph, TypeId);
    UEdGraphNode* NewEvent = !Out && TypeId.StartsWith(TEXT("AddEvent|Custom|"), ESearchCase::CaseSensitive) ? Create(TypeId) : nullptr;
    Out = NewEvent ? NewEvent->FindPin(TEXT("OutputDelegate"), EGPD_Output) : Out;
    return Out ? true : Fail(FString::Printf(TEXT("%s names no event of graph %s whose delegate could be bound."), *TypeId, *Graph->GetName()));
}

// A Create Event's function is no pin: :Function "Name" names it, as the reader prints it. Without it the node bound nothing
// and the Blueprint did not compile (a timer set by that event never ran).
bool FTranspiler::TakeFunction(UEdGraphNode* Node, const FString& TypeId, TArray<FArg>& Args, FName& OutFunction)
{
    OutFunction = NAME_None;
    const int32 At = Node->IsA<UK2Node_CreateDelegate>() ? Args.IndexOfByPredicate([](const FArg& Each) { return Each.Pin == TEXT("Function"); }) : INDEX_NONE;
    if (At == INDEX_NONE)
    {
        return true;
    }
    const FSExpr& Name = *Args[At].Value;
    // On another object (a positional argument or :self) the function is that object's, checked when the Blueprint compiles.
    const bool bOwn = !Args.ContainsByPredicate([](const FArg& Each) { return Each.Pin.IsEmpty() || Each.Pin.Equals(TEXT("self"), ESearchCase::IgnoreCase); });
    const bool bWord = Name.Type == FSExpr::EType::String || Name.Type == FSExpr::EType::Symbol;
    if (!bWord || Name.Text.IsEmpty() || (bOwn && !WriteFedParts::CanBind(Blueprint, FName(*Name.Text))))
    {
        return Fail(FString::Printf(TEXT("(%s :Function \"Name\") names the function or custom event it binds: %s is no function or custom event "
                                         "of %s."), *TypeId, bWord ? *Name.Text : TEXT("an expression"), *Blueprint->GetName()));
    }
    OutFunction = FName(*Name.Text);
    Args.RemoveAt(At);
    return true;
}

// Set once its object is wired: wiring the object of a Create Event whose delegate goes nowhere yet clears its function.
// Wiring the delegate then resolves it against the signature it is wired to.
void BindFunction(UEdGraphNode* Node, const FName Function)
{
    if (UK2Node_CreateDelegate* CreateEvent = Function.IsNone() ? nullptr : Cast<UK2Node_CreateDelegate>(Node))
    {
        CreateEvent->SetFunction(Function);
    }
}

UEdGraphPin* CreatedDelegate(UEdGraphNode* Node)
{
    const UK2Node_CreateDelegate* CreateEvent = Cast<UK2Node_CreateDelegate>(Node);
    return CreateEvent ? CreateEvent->GetDelegateOutPin() : nullptr;
}
} // namespace Write
} // namespace McpGraphCode

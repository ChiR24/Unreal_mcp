#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_Knot.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodePlanTest, "EngineWire.BlueprintGraph.Code.WritePlan",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
UK2Node_CallFunction* AddPrint(UEdGraph* Graph)
{
    FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
    UK2Node_CallFunction* Call = Creator.CreateNode();
    Call->SetFromFunction(UKismetSystemLibrary::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, PrintString)));
    Creator.Finalize();
    return Call;
}

UEdGraphPin* ExecPin(UEdGraphNode* Node, EEdGraphPinDirection Direction)
{
    for (UEdGraphPin* Pin : Node ? Node->Pins : TArray<UEdGraphPin*>())
    {
        if (Pin && Pin->Direction == Direction && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
        {
            return Pin;
        }
    }
    return nullptr;
}
} // namespace

// What a refused write names, and what it counts. An event Fire runs through a reroute into two prints; a function's entry
// shares the first print's leading GUID digits, so the reader (the whole Blueprint, its default) gives that print a longer
// id than this graph alone would: the refusal must name it by the id the caller read. The reroute is no statement (the code
// never prints it), so it is never listed as a node the write would remove. And an event whose entry name a name is wins
// over another event whose function goes by that name, and reads that event alone. A read of one graph names each node
// by the id the whole Blueprint's read gives it.
bool FMcpGraphCodePlanTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodePlan_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Plan"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Events))
    {
        Package->MarkAsGarbage();
        return false;
    }
    UEdGraph* Function = FBlueprintEditorUtils::CreateNewGraph(Blueprint, TEXT("Helper"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Function, true, nullptr);

    FGraphNodeCreator<UK2Node_CustomEvent> EventCreator(*Events);
    UK2Node_CustomEvent* Fire = EventCreator.CreateNode();
    Fire->CustomFunctionName = TEXT("Fire");
    EventCreator.Finalize();
    FGraphNodeCreator<UK2Node_Knot> KnotCreator(*Events);
    UK2Node_Knot* Knot = KnotCreator.CreateNode();
    KnotCreator.Finalize();
    UK2Node_CallFunction* First = AddPrint(Events);
    UK2Node_CallFunction* Last = AddPrint(Events);
    const UEdGraphSchema* Schema = Events->GetSchema();
    Schema->TryCreateConnection(ExecPin(Fire, EGPD_Output), Knot->GetInputPin());
    Schema->TryCreateConnection(Knot->GetOutputPin(), ExecPin(First, EGPD_Input));
    Schema->TryCreateConnection(ExecPin(First, EGPD_Output), ExecPin(Last, EGPD_Input));
    TestTrue(TEXT("Fire runs through the reroute into the first print"), ExecPin(First, EGPD_Input)->LinkedTo.Contains(Knot->GetOutputPin()));

    // The first print and the function's entry share seven leading digits: read together, each id needs eight.
    First->NodeGuid = FGuid(0xABCDEF10, 1, 2, 3);
    for (UEdGraphNode* Node : Function->Nodes)
    {
        Node->NodeGuid = Node->IsA<UK2Node_FunctionEntry>() ? FGuid(0xABCDEF11, 4, 5, 6) : Node->NodeGuid;
    }
    TestEqual(TEXT("the first print's id as the whole Blueprint reads it"), IdsAsRead(Events).FindRef(First->NodeGuid.ToString()),
              FString(TEXT("nabcdef10")));
    // A read of the event graph alone gives it that id too: one id for a node, whichever graphs a read takes.
    const TSharedPtr<FJsonObject> Scoped = MakeShared<FJsonObject>();
    TArray<FString> Names;
    ReadAsCode(Blueprint, {Events}, {}, false, *Scoped, Names);
    FString ScopedId;
    for (const TSharedPtr<FJsonValue>& Row : Scoped->GetArrayField(TEXT("nodes")))
    {
        ScopedId = Row->AsObject()->GetStringField(TEXT("nodeId")) == First->NodeGuid.ToString() ? Row->AsObject()->GetStringField(TEXT("id")) : ScopedId;
    }
    TestEqual(TEXT("the event graph read alone names the first print as the whole Blueprint's read does"), ScopedId, FString(TEXT("nabcdef10")));

    // Fire rewritten with no statement kept: the plan would remove both prints, named by the ids read, and not the reroute.
    TArray<FSExpr> Forms;
    FString Error;
    TestTrue(TEXT("the code parses"), ParseSExpr(TEXT("(event Custom|Fire\n  (Development|PrintString \"new\"))"), Forms, Error));
    Write::FGraphPlan Plan;
    Plan.Graph = Events;
    Plan.Forms = {0};
    TestTrue(FString::Printf(TEXT("the write is planned (%s)"), *Error), Forms.Num() == 1 && Write::PlanGraph(Forms, Plan, Error));
    TestTrue(TEXT("the rewrite takes Fire's body: the reroute and both prints"),
             Plan.Old.Contains(Knot) && Plan.Old.Contains(First) && Plan.Old.Contains(Last));
    TArray<FString> Listed;
    for (const TSharedPtr<FJsonValue>& Row : Write::RemovalRows({Plan}))
    {
        Listed.Add(Row->AsObject()->GetStringField(TEXT("id")) + TEXT(" ") + Row->AsObject()->GetStringField(TEXT("nodeId")));
    }
    TestEqual(TEXT("two statement nodes would be removed, the reroute not among them"), Listed.Num(), 2);
    TestTrue(TEXT("the first print is named by the id the caller read"),
             Listed.Contains(FString(TEXT("nabcdef10 ")) + First->NodeGuid.ToString()));

    // An event goes by its entry name or its function's name; a name that is one event's entry name is that event's.
    int32 Y = 0;
    UK2Node_Event* BeginPlay = nullptr;
    for (UEdGraphNode* Node : Events->Nodes)
    {
        UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
        BeginPlay = Event && Event->EventReference.GetMemberName() == TEXT("ReceiveBeginPlay") ? Event : BeginPlay;
    }
    BeginPlay = BeginPlay ? BeginPlay : FKismetEditorUtilities::AddDefaultEventNode(Blueprint, Events, TEXT("ReceiveBeginPlay"), AActor::StaticClass(), Y);
    const FString Entry = BeginPlay ? EntryName(TypeIdOf(BeginPlay)) : FString();
    FGraphNodeCreator<UK2Node_CustomEvent> NamedCreator(*Events);
    UK2Node_CustomEvent* Named = NamedCreator.CreateNode();
    Named->CustomFunctionName = FName(*Entry);
    NamedCreator.Finalize();
    Events->Nodes.Remove(Named);
    Events->Nodes.Insert(Named, 0); // looked at first
    TestFalse(TEXT("BeginPlay has an entry name"), Entry.IsEmpty());
    TestEqual(TEXT("BeginPlay's entry name finds BeginPlay, not the custom event whose function has that name"),
              EntryOfEventFunction({Events}, Entry), Entry);
    TestEqual(TEXT("its function's name still finds it"), EntryOfEventFunction({Events}, TEXT("ReceiveBeginPlay")), Entry);
    // Read by that entry, BeginPlay comes back alone: the custom event whose own name the entry is stays out.
    const TSharedPtr<FJsonObject> ByEntry = MakeShared<FJsonObject>();
    Names.Reset();
    ReadAsCode(Blueprint, {Events}, {Entry}, true, *ByEntry, Names);
    const FString Code = ByEntry->GetStringField(TEXT("code"));
    TestTrue(FString::Printf(TEXT("BeginPlay's entry reads BeginPlay alone, not Custom|%s:\n%s"), *Entry, *Code),
             Code.Contains(TEXT("(event ") + Entry) && !Code.Contains(TEXT("Custom|") + Entry));
    // The Blueprint with its package: left alive and dirty, the next Play In Editor compiled it first, and a test that
    // started Play failed for a fixture it never made.
    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif

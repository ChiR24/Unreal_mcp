#include "Domains/BlueprintGraph/Lint/McpBPLintRules.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPEveryRun.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Event.h"
#include "K2Node_ExecutionSequence.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_SpawnActorFromClass.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPLintEveryFrameTest, "EngineWire.BlueprintGraph.Lint.EveryFrame",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Pins first: Finalize calls PostPlacedNewNode before it makes the pins, and a spawn node's sets its scale pin there.
template <typename TNode>
TNode* AddNode(UEdGraph* Graph)
{
    FGraphNodeCreator<TNode> Creator(*Graph);
    TNode* Node = Creator.CreateNode();
    Node->AllocateDefaultPins();
    Creator.Finalize();
    return Node;
}

UK2Node_CallFunction* AddCall(UEdGraph* Graph, UClass* Owner, FName Function)
{
    FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
    UK2Node_CallFunction* Call = Creator.CreateNode();
    Call->SetFromFunction(Owner->FindFunctionByName(Function));
    Creator.Finalize();
    return Call;
}

UEdGraphPin* Exec(UEdGraphNode* Node, FName Name)
{
    return Node->FindPinChecked(Name);
}
} // namespace

// What runs every frame, as ChatGPT's drone met it: a spawn behind a Branch (range and fire rate checked first) was named
// as spawning every frame. Tick -> Sequence: the first exit goes through a Branch to a spawn (only some frames); the
// second through a Branch whose two ways meet again at a level search (every frame), then a spawn (every frame), then a
// Delay to another search (a later frame).
bool FMcpBPLintEveryFrameTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpLintEveryFrame_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Drone"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Graph = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Graph))
    {
        Package->MarkAsGarbage();
        return false;
    }
    UK2Node_Event* Tick = AddNode<UK2Node_Event>(Graph);
    Tick->EventReference.SetExternalMember(TEXT("ReceiveTick"), AActor::StaticClass());
    Tick->bOverrideFunction = true;
    Tick->ReconstructNode();
    UK2Node_ExecutionSequence* Sequence = AddNode<UK2Node_ExecutionSequence>(Graph);
    UK2Node_IfThenElse* InRange = AddNode<UK2Node_IfThenElse>(Graph);
    UK2Node_SpawnActorFromClass* Fire = AddNode<UK2Node_SpawnActorFromClass>(Graph);
    UK2Node_IfThenElse* Either = AddNode<UK2Node_IfThenElse>(Graph);
    UK2Node_CallFunction* Print = AddCall(Graph, UKismetSystemLibrary::StaticClass(), GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, PrintString));
    UK2Node_CallFunction* Search = AddCall(Graph, UGameplayStatics::StaticClass(), GET_FUNCTION_NAME_CHECKED(UGameplayStatics, GetAllActorsOfClass));
    UK2Node_SpawnActorFromClass* Flood = AddNode<UK2Node_SpawnActorFromClass>(Graph);
    UK2Node_CallFunction* Wait = AddCall(Graph, UKismetSystemLibrary::StaticClass(), GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, Delay));
    UK2Node_CallFunction* Later = AddCall(Graph, UGameplayStatics::StaticClass(), GET_FUNCTION_NAME_CHECKED(UGameplayStatics, GetAllActorsOfClass));
    const UEdGraphSchema* Schema = Graph->GetSchema();
    const FName Then = UEdGraphSchema_K2::PN_Then;
    const FName Execute = UEdGraphSchema_K2::PN_Execute;
    Schema->TryCreateConnection(Exec(Tick, Then), Exec(Sequence, Execute));
    Schema->TryCreateConnection(Sequence->GetThenPinGivenIndex(0), Exec(InRange, Execute));
    Schema->TryCreateConnection(InRange->GetThenPin(), Exec(Fire, Execute));
    Schema->TryCreateConnection(Sequence->GetThenPinGivenIndex(1), Exec(Either, Execute));
    Schema->TryCreateConnection(Either->GetThenPin(), Exec(Print, Execute));
    Schema->TryCreateConnection(Exec(Print, Then), Exec(Search, Execute));
    Schema->TryCreateConnection(Either->GetElsePin(), Exec(Search, Execute));
    Schema->TryCreateConnection(Exec(Search, Then), Exec(Flood, Execute));
    Schema->TryCreateConnection(Exec(Flood, Then), Exec(Wait, Execute));
    Schema->TryCreateConnection(Exec(Wait, Then), Exec(Later, Execute));
    TestEqual(TEXT("the level search is reached from both ways of the second Branch"), Exec(Search, Execute)->LinkedTo.Num(), 2);

    TestTrue(TEXT("Tick is an every-frame event"), McpIsEveryFrameEvent(Tick));
    const TSet<const UEdGraphNode*> Runs = McpRunsEveryTime(Tick);
    TestTrue(TEXT("every frame: the Sequence and both Branches"), Runs.Contains(Sequence) && Runs.Contains(InRange) && Runs.Contains(Either));
    TestTrue(TEXT("every frame: the search where both ways meet, the spawn after it, the Delay"),
             Runs.Contains(Search) && Runs.Contains(Flood) && Runs.Contains(Wait));
    TestFalse(TEXT("not every frame: the spawn behind the range check"), Runs.Contains(Fire));
    TestFalse(TEXT("not every frame: the print on one way only"), Runs.Contains(Print));
    TestFalse(TEXT("not every frame: the search past the Delay"), Runs.Contains(Later));

    TArray<McpBPLint::FFinding> Findings;
    McpBPLint::TickHeavy(Graph, Findings);
    TArray<const UEdGraphNode*> Named;
    for (const McpBPLint::FFinding& Finding : Findings)
    {
        Named.Add(Finding.Node);
    }
    TestEqual(TEXT("tick_heavy names two nodes"), Named.Num(), 2);
    TestTrue(TEXT("the search every frame and the spawn every frame"), Named.Contains(Search) && Named.Contains(Flood));
    TestFalse(TEXT("not the spawn behind the range check, nor the search after the wait"), Named.Contains(Fire) || Named.Contains(Later));
    Package->MarkAsGarbage();
    return true;
}
#endif

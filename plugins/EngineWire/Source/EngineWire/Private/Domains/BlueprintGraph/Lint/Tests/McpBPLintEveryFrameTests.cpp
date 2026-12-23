#include "Domains/BlueprintGraph/Lint/McpBPLintRules.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPEveryRun.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "BlueprintFunctionNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "GameFramework/AsyncActionHandleSaveGame.h"
#include "K2Node_BaseAsyncTask.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Event.h"
#include "K2Node_ExecutionSequence.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_SpawnActorFromClass.h"
#include "K2Node_SwitchEnum.h"
#include "K2Node_SwitchInteger.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPLintEveryFrameTest, "EngineWire.BlueprintGraph.Lint.EveryFrame",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPLintEveryFrameWaysTest, "EngineWire.BlueprintGraph.Lint.EveryFrameWays",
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

// A Switch on Integer with one case, 0, and its Default exit on or off.
UK2Node_SwitchInteger* AddSwitch(UEdGraph* Graph, bool bDefault)
{
    FGraphNodeCreator<UK2Node_SwitchInteger> Creator(*Graph);
    UK2Node_SwitchInteger* Switch = Creator.CreateNode();
    Switch->bHasDefaultPin = bDefault;
    Switch->AllocateDefaultPins();
    Creator.Finalize();
    Switch->AddPinToSwitchNode();
    return Switch;
}

UK2Node_CallFunction* AddLintPrint(UEdGraph* Graph)
{
    return AddCall(Graph, UKismetSystemLibrary::StaticClass(), GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, PrintString));
}

// The editor's own node for an async action's factory (Async Save Game to Slot), made by the palette's spawner.
UEdGraphNode* AddAsync(UEdGraph* Graph, const UFunction* Factory)
{
    for (const auto& Entry : FBlueprintActionDatabase::Get().GetAllActions())
    {
        for (UBlueprintNodeSpawner* Raw : Entry.Value)
        {
            const UBlueprintFunctionNodeSpawner* Spawner = Cast<UBlueprintFunctionNodeSpawner>(Raw);
            UClass* NodeClass = Spawner ? Spawner->NodeClass.Get() : nullptr;
            if (Factory && NodeClass && Spawner->GetFunction() == Factory && NodeClass->IsChildOf(UK2Node_BaseAsyncTask::StaticClass()))
            {
                return Spawner->Invoke(Graph, IBlueprintNodeBinder::FBindingSet(), FVector2D::ZeroVector);
            }
        }
    }
    return nullptr;
}

// Drops a test's Blueprint with its package. Marking the package garbage alone leaves the Blueprint loaded (it is
// standalone), and a later Play In Editor compiles every Blueprint not up to date, logging this one's deliberate errors
// into whatever runs then; Play skips one that is garbage.
void DropLintBlueprint(UBlueprint* Blueprint, UPackage* Package)
{
    if (Blueprint)
    {
        McpLetGoBlueprint(Blueprint);
    }
    Package->MarkAsGarbage();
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
        DropLintBlueprint(Blueprint, Package);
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
    const TSet<const UEdGraphNode*> May = McpMayRunWithReads(Tick);
    TestTrue(TEXT("may run: the spawn behind the range check and the print on one way"), May.Contains(Fire) && May.Contains(Print));
    TestFalse(TEXT("may not run in Tick's own run: the search past the Delay"), May.Contains(Later));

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
    DropLintBlueprint(Blueprint, Package);
    TestFalse(TEXT("and its Blueprint is dropped, so a later Play does not compile it"), IsValid(Blueprint));
    return true;
}

// The ways a run can leave a node, as a reviewer met them: a Switch whose value can match no case, a loop reached first
// from either way of a Branch, a pure value read on both ways of a Branch, an async task's then and its Completed.
bool FMcpBPLintEveryFrameWaysTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpLintEveryFrameWays_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Ways"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Graph = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Graph))
    {
        DropLintBlueprint(Blueprint, Package);
        return false;
    }
    const UEdGraphSchema* Schema = Graph->GetSchema();
    const FName Then = UEdGraphSchema_K2::PN_Then;
    const FName Execute = UEdGraphSchema_K2::PN_Execute;
    const FName SearchName = GET_FUNCTION_NAME_CHECKED(UGameplayStatics, GetAllActorsOfClass);

    // A Switch on Integer with only case 0: a value of 1 runs nothing, so the spawn on case 0 runs only some times.
    UK2Node_CallFunction* Start = AddLintPrint(Graph);
    UK2Node_SwitchInteger* NoDefault = AddSwitch(Graph, false);
    UK2Node_SpawnActorFromClass* OnZero = AddNode<UK2Node_SpawnActorFromClass>(Graph);
    Schema->TryCreateConnection(Exec(Start, Then), Exec(NoDefault, Execute));
    Schema->TryCreateConnection(Exec(NoDefault, TEXT("0")), Exec(OnZero, Execute));
    TestTrue(TEXT("no Default exit, one case: the Switch runs, the spawn on its case does not every time"),
             McpRunsEveryTime(Start).Contains(NoDefault) && !McpRunsEveryTime(Start).Contains(OnZero));

    // With the Default exit wired to where case 0 goes, that node runs every time.
    UK2Node_CallFunction* StartDefault = AddLintPrint(Graph);
    UK2Node_SwitchInteger* WithDefault = AddSwitch(Graph, true);
    UK2Node_CallFunction* Met = AddCall(Graph, UGameplayStatics::StaticClass(), SearchName);
    Schema->TryCreateConnection(Exec(StartDefault, Then), Exec(WithDefault, Execute));
    Schema->TryCreateConnection(Exec(WithDefault, TEXT("0")), Exec(Met, Execute));
    Schema->TryCreateConnection(WithDefault->GetDefaultPin(), Exec(Met, Execute));
    TestTrue(TEXT("case 0 and Default meet: every time"), McpRunsEveryTime(StartDefault).Contains(Met));

    // A Switch on an enum has a case for each value and no Default: where all its cases meet runs every time.
    UK2Node_CallFunction* StartEnum = AddLintPrint(Graph);
    FGraphNodeCreator<UK2Node_SwitchEnum> EnumCreator(*Graph);
    UK2Node_SwitchEnum* OnEnum = EnumCreator.CreateNode();
    // Through the enum node interface: SetEnum itself is not exported from BlueprintGraph on older engines.
    static_cast<INodeDependingOnEnumInterface*>(OnEnum)->ReloadEnum(StaticEnum<EComponentMobility::Type>());
    OnEnum->AllocateDefaultPins();
    EnumCreator.Finalize();
    UK2Node_CallFunction* AllCases = AddCall(Graph, UGameplayStatics::StaticClass(), SearchName);
    Schema->TryCreateConnection(Exec(StartEnum, Then), Exec(OnEnum, Execute));
    int32 Cases = 0;
    for (UEdGraphPin* Pin : OnEnum->Pins)
    {
        if (Pin->Direction == EGPD_Output && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
        {
            Cases += Schema->TryCreateConnection(Pin, Exec(AllCases, Execute)) ? 1 : 0;
        }
    }
    TestTrue(TEXT("an enum Switch's cases all lead to the search"), Cases >= 2);
    TestTrue(TEXT("every case of an enum Switch meets: every time"), McpRunsEveryTime(StartEnum).Contains(AllCases));

    // Start -> Branch: one way to B, the other to A, and A -> B; B -> C (a Branch) whose true way goes back to A. Every
    // run reaches B, whichever way of the first Branch is walked first.
    for (const bool bBFirst : {true, false})
    {
        UK2Node_CallFunction* Root = AddLintPrint(Graph);
        UK2Node_IfThenElse* Split = AddNode<UK2Node_IfThenElse>(Graph);
        UK2Node_CallFunction* A = AddLintPrint(Graph);
        UK2Node_CallFunction* B = AddCall(Graph, UGameplayStatics::StaticClass(), SearchName);
        UK2Node_IfThenElse* C = AddNode<UK2Node_IfThenElse>(Graph);
        Schema->TryCreateConnection(Exec(Root, Then), Exec(Split, Execute));
        Schema->TryCreateConnection(Split->GetThenPin(), Exec(bBFirst ? static_cast<UEdGraphNode*>(B) : A, Execute));
        Schema->TryCreateConnection(Split->GetElsePin(), Exec(bBFirst ? static_cast<UEdGraphNode*>(A) : B, Execute));
        Schema->TryCreateConnection(Exec(A, Then), Exec(B, Execute));
        Schema->TryCreateConnection(Exec(B, Then), Exec(C, Execute));
        Schema->TryCreateConnection(C->GetThenPin(), Exec(A, Execute));
        const TSet<const UEdGraphNode*> Runs = McpRunsEveryTime(Root);
        TestTrue(bBFirst ? TEXT("loop, B's way first: B and C run every time, A does not")
                         : TEXT("loop, A's way first: B and C run every time, A does not"),
                 Runs.Contains(B) && Runs.Contains(C) && !Runs.Contains(A));
    }

    // Start -> Branch: true -> Print X (reads the game name) -> Print Z (reads the user name); false -> Print Y (reads the
    // game name). The game name is read every time; the user name only on one way.
    UK2Node_CallFunction* ReadRoot = AddLintPrint(Graph);
    UK2Node_IfThenElse* Ways = AddNode<UK2Node_IfThenElse>(Graph);
    UK2Node_CallFunction* PrintX = AddLintPrint(Graph);
    UK2Node_CallFunction* PrintY = AddLintPrint(Graph);
    UK2Node_CallFunction* PrintZ = AddLintPrint(Graph);
    UK2Node_CallFunction* GameName = AddCall(Graph, UKismetSystemLibrary::StaticClass(), GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, GetGameName));
    UK2Node_CallFunction* UserName = AddCall(Graph, UKismetSystemLibrary::StaticClass(), GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, GetPlatformUserName));
    Schema->TryCreateConnection(Exec(ReadRoot, Then), Exec(Ways, Execute));
    Schema->TryCreateConnection(Ways->GetThenPin(), Exec(PrintX, Execute));
    Schema->TryCreateConnection(Exec(PrintX, Then), Exec(PrintZ, Execute));
    Schema->TryCreateConnection(Ways->GetElsePin(), Exec(PrintY, Execute));
    const FName InString = TEXT("InString");
    TestTrue(TEXT("the game name feeds both prints"), Schema->TryCreateConnection(GameName->GetReturnValuePin(), PrintX->FindPinChecked(InString)) &&
                                                       Schema->TryCreateConnection(GameName->GetReturnValuePin(), PrintY->FindPinChecked(InString)));
    TestTrue(TEXT("the user name feeds the print on one way"), Schema->TryCreateConnection(UserName->GetReturnValuePin(), PrintZ->FindPinChecked(InString)));
    const TSet<const UEdGraphNode*> WithReads = McpRunsEveryTimeWithReads(ReadRoot);
    TestTrue(TEXT("read on both ways: the game name runs every time"), WithReads.Contains(GameName));
    TestFalse(TEXT("read on one way: the user name does not"), WithReads.Contains(UserName));
    TestFalse(TEXT("neither print runs every time"), WithReads.Contains(PrintX) || WithReads.Contains(PrintY) || WithReads.Contains(PrintZ));
    TestFalse(TEXT("without reads, no pure node is listed"), McpRunsEveryTime(ReadRoot).Contains(GameName));
    const TSet<const UEdGraphNode*> MayRead = McpMayRunWithReads(ReadRoot);
    TestTrue(TEXT("may run: both reads and all three prints"), MayRead.Contains(GameName) && MayRead.Contains(UserName) &&
                                                                   MayRead.Contains(PrintX) && MayRead.Contains(PrintY) && MayRead.Contains(PrintZ));

    // Start -> Async Save Game to Slot: its then -> a print of the game name (runs now, every time the save starts); its
    // Completed -> a print of the user name (runs on a later frame, once the save is written).
    UK2Node_CallFunction* AsyncRoot = AddLintPrint(Graph);
    UEdGraphNode* Save = AddAsync(Graph, UAsyncActionHandleSaveGame::StaticClass()->FindFunctionByName(
                                             GET_FUNCTION_NAME_CHECKED(UAsyncActionHandleSaveGame, AsyncSaveGameToSlot)));
    UEdGraphPin* Completed = Save ? Save->FindPin(TEXT("Completed")) : nullptr;
    if (TestNotNull(TEXT("an Async Save Game to Slot node with a Completed exit"), Completed))
    {
        UK2Node_CallFunction* OnThen = AddLintPrint(Graph);
        UK2Node_CallFunction* OnDone = AddLintPrint(Graph);
        Schema->TryCreateConnection(Exec(AsyncRoot, Then), Exec(Save, Execute));
        Schema->TryCreateConnection(Exec(Save, Then), Exec(OnThen, Execute));
        Schema->TryCreateConnection(Completed, Exec(OnDone, Execute));
        Schema->TryCreateConnection(GameName->GetReturnValuePin(), OnThen->FindPinChecked(InString));
        Schema->TryCreateConnection(UserName->GetReturnValuePin(), OnDone->FindPinChecked(InString));
        const TSet<const UEdGraphNode*> AsyncEvery = McpRunsEveryTimeWithReads(AsyncRoot);
        TestTrue(TEXT("every time: the save, the print on its then and the game name it reads"),
                 AsyncEvery.Contains(Save) && AsyncEvery.Contains(OnThen) && AsyncEvery.Contains(GameName));
        const TSet<const UEdGraphNode*> AsyncMay = McpMayRunWithReads(AsyncRoot);
        TestTrue(TEXT("may run: the print on then"), AsyncMay.Contains(OnThen));
        TestFalse(TEXT("not in this run: the print on Completed and the user name it reads"),
                  AsyncEvery.Contains(OnDone) || AsyncMay.Contains(OnDone) || AsyncMay.Contains(UserName));
    }
    DropLintBlueprint(Blueprint, Package);
    return true;
}
#endif

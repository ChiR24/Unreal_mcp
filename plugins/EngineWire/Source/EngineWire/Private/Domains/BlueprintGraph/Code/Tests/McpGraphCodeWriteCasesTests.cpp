#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "Components/SphereComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptBlueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpGraphCodeWriteCases
{
using namespace McpGraphCode;

UPackage* ScratchPackage()
{
    return CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeWriteCases_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
}

// An Actor Blueprint of its own, in memory only.
struct FScratch
{
    UPackage* Package = ScratchPackage();
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Cases"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;

    void AddVariable(const TCHAR* Name, const FName Category)
    {
        FEdGraphPinType Type;
        Type.PinCategory = Category;
        FBlueprintEditorUtils::AddMemberVariable(Blueprint, Name, Type);
    }

    // Compiled, and its actions on the menu: an asset the registry never heard of is not listed by itself.
    void List()
    {
        McpSafeCompileBlueprint(Blueprint);
        FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);
    }

    ~FScratch()
    {
        if (Blueprint)
        {
            FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
            McpLetGoBlueprint(Blueprint);
        }
        Package->MarkAsGarbage();
    }
};

// Code written into Graph as write_graph_from_code writes it: why it was refused, empty when it was not.
FString WriteInto(UBlueprint* Blueprint, UEdGraph* Graph, const FString& Code)
{
    TArray<FSExpr> Forms;
    FString Error;
    if (!ParseSExpr(Code, Forms, Error))
    {
        return Error;
    }
    Write::OperatorHeadsToForms(Forms);
    Write::FGraphPlan Plan;
    Plan.Graph = Graph;
    for (int32 At = 0; At < Forms.Num(); ++At)
    {
        Plan.Forms.Add(At);
    }
    const TSet<FString> Titles = Write::CodeTitles(Forms);
    TArray<FMenuEntry> Candidates = MenuCandidates(Titles);
    TMap<UEdGraphNode*, int32> Made;
    TArray<TSharedPtr<FJsonValue>> Rows;
    const bool bWritten = Write::PlanGraph(Forms, Plan, Error) && Write::BuildForms(Blueprint, Forms, Candidates, Titles, Plan, Made, Rows, Error);
    return bWritten ? FString() : Error;
}

FString ReadOf(UBlueprint* Blueprint, UEdGraph* Graph, const TCHAR* Entry)
{
    const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
    TArray<FString> Names;
    ReadAsCode(Blueprint, {Graph}, {Entry}, true, *Read, Names);
    FString Text;
    Read->TryGetStringField(TEXT("code"), Text);
    return Text;
}

// An input of the first call of Function in Graph; null when nothing calls it.
const UEdGraphPin* InputOf(const UEdGraph* Graph, const TCHAR* Function, const TCHAR* Pin)
{
    for (const UEdGraphNode* Node : Graph->Nodes)
    {
        const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
        if (Call && Call->FunctionReference.GetMemberName() == FName(Function))
        {
            return Call->FindPin(Pin, EGPD_Input);
        }
    }
    return nullptr;
}
} // namespace McpGraphCodeWriteCases

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeLiteralsTest, "EngineWire.BlueprintGraph.Code.Literals",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A value for an input of another type is written as it stands or refused with its line, since the engine drops it without
// a word: "0,0,100" beside a wired number (as read_graph_as_code prints vector * float) was written as 0, a number over 255
// beside a byte as 0, an enum's label as its first value. An array input left unwired, which reads as 0, stays empty.
bool FMcpGraphCodeLiteralsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeWriteCases;
    FScratch Scratch;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Scratch.Events))
    {
        return false;
    }
    Scratch.AddVariable(TEXT("Ammo"), UEdGraphSchema_K2::PC_Int);
    Scratch.AddVariable(TEXT("Rank"), UEdGraphSchema_K2::PC_Byte);
    Scratch.List();
    const FString Scaled = TEXT("(Math|Vector|vector*float \"0,0,100\" (Utilities|Time|GetWorldDeltaSeconds))");
    const FString Trace = TEXT("(Collision|SphereTraceByChannel \"0,0,0\" \"0,0,100\" 10.0 \"TraceTypeQuery1\" false 0 \"ForDuration\")");
    const FString Code = TEXT("(event Custom|Move\n  (Transformation|SetActorLocation ") + Scaled + TEXT(")\n  ") + Trace
        + TEXT("\n  (Transformation|DetachFromActor \"Keep World\"))\n(event Custom|Count\n"
               "  (Variables|Default|SetAmmo (* 2 (Variables|Default|GetRank)))\n  (Variables|Default|SetAmmo (+ (Variables|Default|GetRank) 300)))");
    TestEqual(TEXT("the code is written"), WriteInto(Scratch.Blueprint, Scratch.Events, Code), FString());
    FString CompileError;
    const bool bCompiled = McpSafeCompileBlueprint(Scratch.Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compiles (%s)"), *CompileError), bCompiled);

    const UEdGraphPin* Vector = InputOf(Scratch.Events, TEXT("Multiply_VectorFloat"), TEXT("A"));
    const UEdGraphPin* Factor = InputOf(Scratch.Events, TEXT("Multiply_VectorFloat"), TEXT("B"));
    TestTrue(TEXT("the vector beside the wired number is kept"), Vector && Vector->DefaultValue == TEXT("0,0,100") && Factor && Factor->LinkedTo.Num() == 1);
    const FString Text = ReadOf(Scratch.Blueprint, Scratch.Events, TEXT("Custom|Move"));
    TestTrue(FString::Printf(TEXT("and reads back as written:\n%s"), *Text), Text.Contains(Scaled));
    TestTrue(TEXT("so does a trace with no actors to ignore"), Text.Contains(Trace));
    const UEdGraphPin* Ignored = InputOf(Scratch.Events, TEXT("SphereTraceSingle"), TEXT("ActorsToIgnore"));
    TestTrue(TEXT("whose array holds nothing"), Ignored && Ignored->DefaultValue.IsEmpty() && Ignored->LinkedTo.Num() == 0);
    const UEdGraphPin* Rule = InputOf(Scratch.Events, TEXT("K2_DetachFromActor"), TEXT("LocationRule"));
    TestTrue(TEXT("an enum takes its value by the label"), Rule && Rule->DefaultValue == TEXT("KeepWorld"));
    TestNotNull(TEXT("twice a byte is reckoned in whole numbers"), InputOf(Scratch.Events, TEXT("Multiply_IntInt"), TEXT("A")));
    TestNotNull(TEXT("and so is a byte and 300"), InputOf(Scratch.Events, TEXT("Add_IntInt"), TEXT("A")));

    const FString Bare = WriteInto(Scratch.Blueprint, Scratch.Events,
                                   TEXT("(event Custom|Bare (Transformation|SetActorLocation (* \"0,0,100\" (Utilities|Time|GetWorldDeltaSeconds))))"));
    TestTrue(FString::Printf(TEXT("a vector a bare operator cannot take is refused (%s)"), *Bare), Bare.Contains(TEXT("cannot hold \"0,0,100\"")));
    const FString Wrong = WriteInto(Scratch.Blueprint, Scratch.Events, TEXT("(event Custom|Wrong (Transformation|DetachFromActor \"Keep It\"))"));
    TestTrue(FString::Printf(TEXT("a value the enum lacks is refused with those it has (%s)"), *Wrong), Wrong.Contains(TEXT("It takes Keep Relative, Keep World")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeOperandTypesTest, "EngineWire.BlueprintGraph.Code.OperandTypes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A number worked out beside a vector stays a number, and a whole one beside a decimal one a whole one: the vector, wired first,
// made (* 2.0 x) a vector * vector of its own, whose wire to a float input elsewhere the engine cut without a word.
bool FMcpGraphCodeOperandTypesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeWriteCases;
    FScratch Scratch;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Scratch.Events))
    {
        return false;
    }
    Scratch.AddVariable(TEXT("Ammo"), UEdGraphSchema_K2::PC_Int);
    Scratch.AddVariable(TEXT("Gear"), UEdGraphSchema_K2::PC_Byte);
    Scratch.List();
    const FString Code = TEXT("(event Custom|Grow\n  (Variables|Default|SetAmmo (+ (Variables|Default|GetAmmo) (Variables|Default|GetGear)))\n  (bind s (* 2.0 (Utilities|Time|GetWorldDeltaSeconds)))\n  (Utilities|FlowControl|Delay s)\n"
        "  (Transformation|SetActorScale3D (* (Transformation|GetActorScale3D) s))\n"
        "  (Transformation|SetActorLocation (Math|Vector|vector*float (Transformation|GetActorLocation) (- 1.0 (Utilities|Time|GetWorldDeltaSeconds))))\n"
        "  (Utilities|FlowControl|Delay (* (Utilities|Time|GetWorldDeltaSeconds) (/ (Variables|Default|GetAmmo) 2))))");
    TestEqual(TEXT("the code is written"), WriteInto(Scratch.Blueprint, Scratch.Events, Code), FString());
    FString CompileError;
    const bool bCompiled = McpSafeCompileBlueprint(Scratch.Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compiles (%s)"), *CompileError), bCompiled);
    const FString Text = ReadOf(Scratch.Blueprint, Scratch.Events, TEXT("Custom|Grow"));
    TestTrue(FString::Printf(TEXT("the numbers stay numbers, and the node is the one its title names:\n%s"), *Text), InputOf(Scratch.Events, TEXT("Multiply_VectorFloat"), TEXT("A")) &&
             InputOf(Scratch.Events, TEXT("Subtract_DoubleDouble"), TEXT("A")) && !InputOf(Scratch.Events, TEXT("Subtract_VectorVector"), TEXT("A")));
    const UEdGraphPin* Wait = InputOf(Scratch.Events, TEXT("Delay"), TEXT("Duration"));
    TestTrue(TEXT("the number read twice keeps both its wires"), Wait && Wait->LinkedTo.Num() == 1 && Wait->LinkedTo[0]->LinkedTo.Num() == 2);
    TestNotNull(TEXT("a whole number is divided as one beside a decimal one"), InputOf(Scratch.Events, TEXT("Divide_IntInt"), TEXT("A")));
    TestNotNull(TEXT("a byte beside a whole number is added as one"), InputOf(Scratch.Events, TEXT("Add_IntInt"), TEXT("B")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeBindTest, "EngineWire.BlueprintGraph.Code.Bind",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A value under a name is a Make Literal node, as the reader prints one that two nodes read: refused, no event with one could be
// written back. Several names need no list of their own around them.
bool FMcpGraphCodeBindTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeWriteCases;
    FScratch Scratch;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Scratch.Events))
    {
        return false;
    }
    Scratch.List();
    TestEqual(TEXT("a value takes a name"), WriteInto(Scratch.Blueprint, Scratch.Events,
        TEXT("(event Custom|Named\n  (bind wait 2.5)\n  (Utilities|FlowControl|Delay wait)\n  (Utilities|FlowControl|Delay wait))")), FString());
    const int32 Nodes = Scratch.Events->Nodes.Num();
    const FString Text = ReadOf(Scratch.Blueprint, Scratch.Events, TEXT("Custom|Named"));
    TestTrue(FString::Printf(TEXT("and is read with one:\n%s"), *Text), Text.Contains(TEXT(" 2.5)  ; n")));
    TestEqual(TEXT("what was read is written, another value in it"),
              WriteInto(Scratch.Blueprint, Scratch.Events, Text.Replace(TEXT(" 2.5)  ; n"), TEXT(" 3)  ; n"))), FString());
    const UEdGraphPin* Value = InputOf(Scratch.Events, TEXT("MakeLiteralDouble"), TEXT("Value"));
    TestTrue(TEXT("into the nodes that were there"), Scratch.Events->Nodes.Num() == Nodes && Value && FCString::Atod(*Value->DefaultValue) == 3.0);
    TestEqual(TEXT("an event's delegate may be named, as it once read"), WriteInto(Scratch.Blueprint, Scratch.Events,
        TEXT("(event Custom|Later\n  (Utilities|Time|SetTimerbyEvent (.outputdelegate (AddEvent|Custom|Named)) 2.0))")), FString());
    TestEqual(TEXT("three outputs take their names"), WriteInto(Scratch.Blueprint, Scratch.Events,
        TEXT("(event Custom|Parts\n  (bind x y z (Math|Vector|BreakVector (Transformation|GetActorLocation)))\n  (Utilities|FlowControl|RetriggerableDelay y))")), FString());
    const UEdGraphPin* Wait = InputOf(Scratch.Events, TEXT("RetriggerableDelay"), TEXT("Duration"));
    TestTrue(TEXT("each its own"), Wait && Wait->LinkedTo.Num() == 1 && Wait->LinkedTo[0]->PinName == TEXT("Y"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeEventElsewhereTest, "EngineWire.BlueprintGraph.Code.EventElsewhere",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A component's event the Blueprint has on another page is named there, as any other event is: made a second time, both nodes
// were bound and the event ran twice.
bool FMcpGraphCodeEventElsewhereTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeWriteCases;
    FScratch Scratch;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Scratch.Events))
    {
        return false;
    }
    UEdGraph* Page = FBlueprintEditorUtils::CreateNewGraph(Scratch.Blueprint, TEXT("Fights"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddUbergraphPage(Scratch.Blueprint, Page);
    USimpleConstructionScript* Components = Scratch.Blueprint->SimpleConstructionScript;
    Components->AddNode(Components->CreateNode(USphereComponent::StaticClass(), TEXT("Zone")));
    Scratch.List();
    const FString Code = TEXT("(event OnComponentBeginOverlap(Zone)\n  (Development|PrintString \"in\"))");
    TestEqual(TEXT("the event is written on the page Fights"), WriteInto(Scratch.Blueprint, Page, Code), FString());
    const FString Refused = WriteInto(Scratch.Blueprint, Scratch.Events, Code);
    TestTrue(FString::Printf(TEXT("on the first page it is refused, naming where it is (%s)"), *Refused), Refused.Contains(TEXT("graphName Fights")));
    TArray<UK2Node_ComponentBoundEvent*> Bound;
    FBlueprintEditorUtils::GetAllNodesOfClass(Scratch.Blueprint, Bound);
    TestEqual(TEXT("one node is bound to it"), Bound.Num(), 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeLevelBlueprintTest, "EngineWire.BlueprintGraph.Code.LevelBlueprint",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The engine lists a level Blueprint's own members under its world. Asked for under the Blueprint, a custom event the code
// had just made could not be called ("no CallFunction|OpenGate; it offers CallFunction|OpenGate"), and its bOpen read back
// under a name the writer does not find.
bool FMcpGraphCodeLevelBlueprintTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeWriteCases;
    UPackage* Package = ScratchPackage();
    Package->SetFlags(RF_Transient);
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*FPackageName::GetShortName(Package)), Package, true);
    if (!TestNotNull(TEXT("a level of its own"), World))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World); // the action menu follows the worlds that have one
    UBlueprint* Level = World->PersistentLevel->GetLevelScriptBlueprint(false);
    UEdGraph* Events = Level && Level->UbergraphPages.Num() > 0 ? Level->UbergraphPages[0] : nullptr;
    if (TestNotNull(TEXT("its Blueprint has an event graph"), Events))
    {
        FEdGraphPinType Flag;
        Flag.PinCategory = UEdGraphSchema_K2::PC_Boolean;
        FBlueprintEditorUtils::AddMemberVariable(Level, TEXT("bOpen"), Flag);
        const FString Code = TEXT("(event Custom|OpenGate\n  (Variables|Default|SetOpen true))\n(event Custom|Knock\n  (CallFunction|OpenGate))");
        TestEqual(TEXT("an event the code makes can be called by the code"), WriteInto(Level, Events, Code), FString());
        TestTrue(TEXT("and is"), Events->Nodes.ContainsByPredicate([](const UEdGraphNode* Node) {
            const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
            return Call && Call->FunctionReference.GetMemberName() == FName(TEXT("OpenGate"));
        }));
        const FString Text = ReadOf(Level, Events, TEXT("Custom|OpenGate"));
        TestTrue(FString::Printf(TEXT("its variable reads back as the menu names it:\n%s"), *Text), Text.Contains(TEXT("(Variables|Default|SetOpen true)")));
    }
    if (Level)
    {
        FBlueprintActionDatabase::Get().ClearAssetActions(Level);
        McpLetGoBlueprint(Level); // left behind changed, it was compiled by the next Play in a world gone by then
    }
    FBlueprintActionDatabase::Get().ClearAssetActions(World);
    World->DestroyWorld(false);
    GEngine->DestroyWorldContext(World);
    Package->MarkAsGarbage();
    return true;
}
#endif

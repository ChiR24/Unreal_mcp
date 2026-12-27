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
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "K2Node_ComponentBoundEvent.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeReadBackTest, "EngineWire.BlueprintGraph.Code.ReadBack",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Lines read_graph_as_code prints that a write refused: a Math Expression whose formula starts with a bracket (cut after
// that bracket, the rest an undefined variable), a vector + with a literal operand, first or second (written as a string
// Append), and a component's event (the menu has it only while the component is selected). Each is written, compiles, and
// reads back as it was, as does a typed comparison the menu hides behind the operator, and an output that is not a pure
// node's first (it read as the call alone, which is written as the first), and an event bound to a delegate, which read as
// (.outputdelegate (AddEvent|...)): no event with a binding could be changed. A whole number beside a formula takes
// the formula's type, so no decimals are cut.
bool FMcpGraphCodeReadBackTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeReadBack_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_ReadBack"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Events))
    {
        Package->MarkAsGarbage();
        return false;
    }
    USCS_Node* Zone = Blueprint->SimpleConstructionScript->CreateNode(USphereComponent::StaticClass(), TEXT("Zone"));
    Blueprint->SimpleConstructionScript->AddNode(Zone);
    FEdGraphPinType Int;
    Int.PinCategory = UEdGraphSchema_K2::PC_Int;
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Ammo"), Int);
    McpSafeCompileBlueprint(Blueprint);
    FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint); // an asset the registry never heard of is not listed by itself
    const FString Formula = TEXT("(|((A>(B-5))&&(A<(B+5)))&&(B>(0-1)) ");
    const FString After = TEXT("(Math|Vector|vector+vector (Transformation|GetActorLocation) \"0,40,70\")");
    const FString Before = TEXT("(Math|Vector|vector+vector \"0,40,70\" (Transformation|GetActorLocation))");
    const FString Second = TEXT("(.impactnormal (Collision|BreakHitResult _outhit))");
    const FString Timer = TEXT("(Utilities|Time|SetTimerbyEvent (AddEvent|Custom|Gone)");
    const FString Code = TEXT("(event OnComponentBeginOverlap(Zone)\n  (if (Utilities|Name|NotEqual(Name) \"One\" \"Two\")\n    (Development|PrintString \"in\"))\n  (Transformation|SetActorLocation (Math|Vector|MakeVector (* 260 (- (Math|Float|SelectFloat 1.0 0.5 true) 0.1)) 0 0)))\n(event Custom|Hop\n  (if ") + Formula + TEXT("3.0 4.0)\n    (Variables|Default|SetAmmo 5)\n    (Transformation|SetActorLocation ") + After
        + TEXT(")\n    (Transformation|SetActorLocation ") + Before + TEXT(")))\n(event Custom|Look\n  (bind _outhit (Collision|LineTraceByChannel \"0,0,0\" \"0,0,90\"))\n  (Transformation|SetActorLocation ") + Second + TEXT(")\n  ") + Timer + TEXT(" 1.5 true))\n(event Custom|Gone)");

    // As write_graph_from_code writes it.
    TArray<FSExpr> Forms;
    FString Error;
    TestTrue(TEXT("the code parses"), ParseSExpr(Code, Forms, Error) && Forms.Num() == 4);
    Write::OperatorHeadsToForms(Forms);
    Write::FGraphPlan Plan;
    Plan.Graph = Events;
    Plan.Forms = {0, 1, 2, 3};
    const TSet<FString> Titles = Write::CodeTitles(Forms);
    TArray<FMenuEntry> Candidates = MenuCandidates(Titles);
    TMap<UEdGraphNode*, int32> Made;
    TArray<TSharedPtr<FJsonValue>> Rows;
    const bool bWritten = Forms.Num() == 4 && Write::PlanGraph(Forms, Plan, Error)
        && Write::BuildForms(Blueprint, Forms, Candidates, Titles, Plan, Made, Rows, Error);
    TestTrue(FString::Printf(TEXT("the code is written (%s)"), *Error), bWritten);
    FString CompileError;
    const bool bCompiled = bWritten && McpSafeCompileBlueprint(Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compiles (%s)"), *CompileError), bCompiled);

    const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
    TArray<FString> Names;
    ReadAsCode(Blueprint, {Events}, {TEXT("Custom|Hop"), TEXT("Custom|Look"), TEXT("OnComponentBeginOverlap(Zone)")}, true, *Read, Names);
    FString Text;
    Read->TryGetStringField(TEXT("code"), Text);
    TestTrue(FString::Printf(TEXT("the formula reads back whole:\n%s"), *Text), Text.Contains(Formula));
    TestTrue(TEXT("a member of the Blueprint is found after a formula made its skeleton anew"), Text.Contains(TEXT("(Variables|Default|SetAmmo 5)")));
    TestTrue(TEXT("the vector literal reads back as the second operand"), Text.Contains(After));
    TestTrue(TEXT("a comparison of names reads back"), Text.Contains(TEXT("(Utilities|Name|NotEqual(Name) \"One\" \"Two\")")));
    TestTrue(TEXT("the component's event reads back"), Text.Contains(TEXT("(event OnComponentBeginOverlap(Zone) ")));
    TestTrue(TEXT("as the component's own event node"), Events->Nodes.ContainsByPredicate([](const UEdGraphNode* Node) {
        const UK2Node_ComponentBoundEvent* Bound = Cast<UK2Node_ComponentBoundEvent>(Node);
        return Bound && Bound->ComponentPropertyName == FName(TEXT("Zone"));
    }));
    TestTrue(TEXT("260 beside a formula is a decimal number"), Events->Nodes.ContainsByPredicate([](const UEdGraphNode* Node) {
        const UEdGraphPin* A = Node ? Node->FindPin(TEXT("A")) : nullptr;
        return A && A->LinkedTo.Num() == 0 && A->DefaultValue.StartsWith(TEXT("260")) && A->PinType.PinCategory == UEdGraphSchema_K2::PC_Real;
    }));
    TestTrue(TEXT("and as the first"), Text.Contains(Before));
    TestTrue(TEXT("an output that is not the first reads back by its name"), Text.Contains(Second));
    TestTrue(TEXT("an event bound to a delegate reads back as the event"), Text.Contains(Timer));
    TestTrue(TEXT("and is the one wired"), Events->Nodes.ContainsByPredicate([](const UEdGraphNode* Node) {
        const UEdGraphPin* Normal = Node ? Node->FindPin(TEXT("ImpactNormal"), EGPD_Output) : nullptr;
        return Normal && Normal->LinkedTo.Num() == 1;
    }));

    FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif

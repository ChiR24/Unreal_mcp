#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeReadBackTest, "EngineWire.BlueprintGraph.Code.ReadBack",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Lines read_graph_as_code prints that a write refused: a Math Expression whose formula starts with a bracket (cut after
// that bracket, the rest an undefined variable), and a vector + with a literal operand, first or second (written as a
// string Append). Each is written, compiles, and reads back as it was.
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
    const FString Formula = TEXT("(|((A>(B-5))&&(A<(B+5)))&&(B>(0-1)) ");
    const FString After = TEXT("(Math|Vector|vector+vector (Transformation|GetActorLocation) \"0,40,70\")");
    const FString Before = TEXT("(Math|Vector|vector+vector \"0,40,70\" (Transformation|GetActorLocation))");
    const FString Code = TEXT("(event Custom|Hop\n  (if ") + Formula + TEXT("3.0 4.0)\n    (Transformation|SetActorLocation ") + After
        + TEXT(")\n    (Transformation|SetActorLocation ") + Before + TEXT(")))");

    // As write_graph_from_code writes it.
    TArray<FSExpr> Forms;
    FString Error;
    TestTrue(TEXT("the code parses"), ParseSExpr(Code, Forms, Error) && Forms.Num() == 1);
    Write::OperatorHeadsToForms(Forms);
    Write::FGraphPlan Plan;
    Plan.Graph = Events;
    Plan.Forms = {0};
    const TSet<FString> Titles = Write::CodeTitles(Forms);
    TArray<FMenuEntry> Candidates = MenuCandidates(Titles);
    TMap<UEdGraphNode*, int32> Made;
    TArray<TSharedPtr<FJsonValue>> Rows;
    const bool bWritten = Forms.Num() == 1 && Write::PlanGraph(Forms, Plan, Error)
        && Write::BuildForms(Blueprint, Forms, Candidates, Titles, Plan, Made, Rows, Error);
    TestTrue(FString::Printf(TEXT("the code is written (%s)"), *Error), bWritten);
    FString CompileError;
    const bool bCompiled = bWritten && McpSafeCompileBlueprint(Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compiles (%s)"), *CompileError), bCompiled);

    const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
    TArray<FString> Names;
    ReadAsCode(Blueprint, {Events}, {TEXT("Custom|Hop")}, true, *Read, Names);
    FString Text;
    Read->TryGetStringField(TEXT("code"), Text);
    TestTrue(FString::Printf(TEXT("the formula reads back whole:\n%s"), *Text), Text.Contains(Formula));
    TestTrue(TEXT("the vector literal reads back as the second operand"), Text.Contains(After));
    TestTrue(TEXT("and as the first"), Text.Contains(Before));

    Blueprint->ClearFlags(RF_Public | RF_Standalone);
    Blueprint->MarkAsGarbage();
    Package->MarkAsGarbage();
    return true;
}
#endif

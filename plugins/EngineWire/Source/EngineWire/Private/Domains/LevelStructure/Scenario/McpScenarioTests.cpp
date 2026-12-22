// Copyright (c) 2025 EngineWire Contributors

#include "Domains/LevelStructure/Scenario/McpScenario.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScenarioSolveTest, "EngineWire.LevelStructure.Scenario",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
TSharedPtr<FJsonObject> JsonOf(const FString& Text)
{
    TSharedPtr<FJsonObject> Json;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json);
    return Json;
}

// The scenario posed with every choice a 1 m cube; false when it does not parse or pose.
bool Posed(const FString& Text, McpScenario::FProblem& Out, FString& Error)
{
    McpScenario::FSpec Spec;
    const TSharedPtr<FJsonObject> Json = JsonOf(Text);
    if (!Json.IsValid() || !McpScenario::Parse(Json, Spec, Error))
    {
        return false;
    }
    for (McpScenario::FObject& Object : Spec.Objects)
    {
        Object.LocalBoxes.Init(FBox(FVector(-50.0), FVector(50.0)), Object.Meshes.Num() + Object.Classes.Num());
    }
    return McpScenario::Pose(Spec, Out, Error);
}

// Flat ground 100 up everywhere; or none at all.
const McpScenario::FGround Floor = [](const FVector2D&, double, double, double& OutZ) { OutZ = 100.0; return true; };
const McpScenario::FGround Nothing = [](const FVector2D&, double, double, double&) { return false; };

McpScenario::FSolved Solved(const McpScenario::FProblem& Problem, int32 Seed, const McpScenario::FGround& Ground, const FVector& Offset = FVector::ZeroVector)
{
    McpScenario::FDraw Draw;
    McpScenario::Prepare(Problem, Seed, Offset, Ground, TNumericLimits<double>::Max(), Draw);
    return McpScenario::Solve(Problem, Draw, 120.0); // seconds alone; beside a build the proof that a conflict is minimal took over 20
}

const TCHAR* ScenarioRegion = TEXT("\"region\":{\"min\":{\"x\":0,\"y\":0,\"z\":0},\"max\":{\"x\":2000,\"y\":2000,\"z\":500}}");
const FString Crates = FString::Printf(TEXT("{\"name\":\"Crates\",%s,\"objects\":[{\"id\":\"crate\",\"mesh\":\"/Engine/BasicShapes/Cube\",\"count\":[3,6],")
                                       TEXT("\"yaw\":[0,90],\"scale\":[0.8,1.2]},{\"id\":\"goal\",\"class\":\"/Script/Engine.TargetPoint\"}],")
                                       TEXT("\"require\":[{\"between\":[\"crate\",\"goal\"],\"min\":300},{\"between\":[\"crate\",\"crate\"],\"min\":150}]}"), ScenarioRegion);
} // namespace

// Known answers: the same seed places the same variant and another seed another; every placement keeps each rule on
// its real coordinates and stands on the ground; a placement rejection sampling all but never draws is found; a rule
// nothing can meet, and ground that is not there, are proved impossible with the rules that conflict; an overlap
// conflict is named but not claimed proved; a mistyped field and a lattice too fine are refused.
bool FMcpScenarioSolveTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpScenario;
    FProblem Scene;
    FString Error;
    TestTrue(TEXT("the scenario poses"), Posed(Crates, Scene, Error));
    TestEqual(TEXT("on a 1 m lattice by default (2000 / 20)"), Scene.Step, 100.0);
    const FSolved First = Solved(Scene, 7, Floor);
    const FSolved Again = Solved(Scene, 7, Floor);
    const FSolved Other = Solved(Scene, 8, Floor);
    TestTrue(TEXT("both seeds are placed"), First.Outcome == EOutcome::Found && Other.Outcome == EOutcome::Found);
    TestTrue(TEXT("the same seed, the same variant"), First.Placed.Num() == Again.Placed.Num() && First.Placed.Num() >= 4 &&
                                                          First.Placed.Last().Location.Equals(Again.Placed.Last().Location));
    TestFalse(TEXT("another seed, another variant"), Other.Placed.Num() == First.Placed.Num() && Other.Placed[0].Location.Equals(First.Placed[0].Location) &&
                                                         Other.Placed.Last().Location.Equals(First.Placed.Last().Location));
    for (const FSolved* Variant : {&First, &Other})
    {
        FDraw Draw;
        Prepare(Scene, Variant == &First ? 7 : 8, FVector::ZeroVector, Floor, TNumericLimits<double>::Max(), Draw);
        TestEqual(TEXT("the independent check finds nothing broken"), Check(Scene, Draw, Variant->Placed).Num(), 0);
        for (const FPlaced& A : Variant->Placed)
        {
            TestTrue(TEXT("set on the ground, its bottom at 100"), FMath::IsNearlyEqual(A.Location.Z, 100.0 + 50.0 * A.Scale, 1e-6));
            for (const FPlaced& B : Variant->Placed)
            {
                if (&A != &B && A.Object != B.Object)
                {
                    TestTrue(TEXT("each crate 300 or more from the goal"), FVector2D::Distance(FVector2D(A.Location), FVector2D(B.Location)) >= 300.0);
                }
                if (&A != &B)
                {
                    TestFalse(TEXT("no two overlap"), Overlaps(A.Plan, FVector2D(A.Location), B.Plan, FVector2D(B.Location)));
                }
            }
        }
    }
    const FSolved Moved = Solved(Scene, 7, Floor, FVector(5000.0, 0.0, 0.0));
    TestTrue(TEXT("a variant offset moves the same placement"),
             Moved.Placed.Num() == First.Placed.Num() && Moved.Placed[0].Location.Equals(First.Placed[0].Location + FVector(5000.0, 0.0, 0.0)));

    FProblem Tight;
    TestTrue(TEXT("nine crates 6 m apart pose"), Posed(FString::Printf(TEXT("{%s,\"objects\":[{\"id\":\"crate\",\"mesh\":\"/Engine/BasicShapes/Cube\",\"count\":9}],")
                                                                       TEXT("\"require\":[{\"between\":[\"crate\",\"crate\"],\"min\":600}]}"), ScenarioRegion), Tight, Error));
    const FSolved Packed = Solved(Tight, 3, Floor);
    TestTrue(TEXT("nine crates 6 m apart in a 20 m square are found"), Packed.Outcome == EOutcome::Found && Packed.Placed.Num() == 9);

    FProblem Far = Scene;
    Far.Spec.Requires[0].Min = 50000.0; // farther than the region allows
    const FSolved Never = Solved(Far, 1, Floor);
    TestTrue(TEXT("a rule nothing meets is impossible"), Never.Outcome == EOutcome::Impossible && Never.bMinimal);
    TestTrue(TEXT("and it names the rules that conflict"), Never.Conflict.Contains(Far.Spec.Requires[0].Label()) &&
                                                               Never.Conflict.Contains(TEXT("count(crate) >= 3")) && Never.Conflict.Contains(TEXT("count(goal) >= 1")) &&
                                                               Never.Conflict.Num() == 3);
    const FSolved Void = Solved(Scene, 1, Nothing);
    TestTrue(TEXT("no ground under it"), Void.Outcome == EOutcome::Impossible &&
                                             (Void.Conflict.Contains(TEXT("on_ground(crate)")) || Void.Conflict.Contains(TEXT("on_ground(goal)"))));

    FProblem Crowd;
    TestTrue(TEXT("two crates whose centres keep within half a metre pose"),
             Posed(TEXT("{\"region\":{\"min\":{\"x\":0,\"y\":0,\"z\":0},\"max\":{\"x\":50,\"y\":50,\"z\":500}},\"latticeCm\":25,")
                   TEXT("\"objects\":[{\"id\":\"crate\",\"mesh\":\"/Engine/BasicShapes/Cube\",\"count\":2}]}"), Crowd, Error));
    const FSolved Crowded = Solved(Crowd, 1, Floor);
    TestTrue(TEXT("an overlap conflict is named, not claimed proved"), Crowded.Outcome == EOutcome::Unsatisfied &&
                                                                           Crowded.Conflict.Contains(TEXT("no_overlap(crate, crate)")));

    FSpec Bad;
    TestFalse(TEXT("a rule naming an unknown object is refused"),
              Parse(JsonOf(TEXT("{\"objects\":[{\"id\":\"a\",\"mesh\":\"/Engine/BasicShapes/Cube\"}],\"require\":[{\"between\":[\"a\",\"b\"],\"min\":1}]}")), Bad, Error));
    TestFalse(TEXT("onGround that is no Boolean is refused"),
              Parse(JsonOf(TEXT("{\"objects\":[{\"id\":\"a\",\"mesh\":\"/Engine/BasicShapes/Cube\",\"onGround\":\"yes\"}]}")), Bad, Error));
    TestTrue(TEXT("and says which field"), Error.Contains(TEXT("onGround")));
    TestFalse(TEXT("a min that is no number is refused"),
              Parse(JsonOf(TEXT("{\"objects\":[{\"id\":\"a\",\"mesh\":\"/Engine/BasicShapes/Cube\"}],\"require\":[{\"between\":[\"a\",\"a\"],\"min\":\"far\"}]}")), Bad, Error));
    TestFalse(TEXT("an id that is no string is refused"), Parse(JsonOf(TEXT("{\"objects\":[{\"id\":7,\"mesh\":\"/Engine/BasicShapes/Cube\"}]}")), Bad, Error));
    FProblem Fine;
    TestFalse(TEXT("a lattice too fine for its region is refused"),
              Posed(FString::Printf(TEXT("{%s,\"latticeCm\":1,\"objects\":[{\"id\":\"a\",\"mesh\":\"/Engine/BasicShapes/Cube\"}]}"), ScenarioRegion), Fine, Error));
    return true;
}
#endif

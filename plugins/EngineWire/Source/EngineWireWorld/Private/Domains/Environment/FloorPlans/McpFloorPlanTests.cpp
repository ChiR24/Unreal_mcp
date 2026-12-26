// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFloorPlanTest, "EngineWire.Environment.FloorPlan.KnownAnswers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Two storeys of 300 cm: a hall and a kitchen side by side with a living room across both; above, a bedroom over the hall
// and kitchen and a landing over the living room, stairs from the living room up to the landing.
McpFloorPlan::FPlan TwoStoreys()
{
    using namespace McpFloorPlan;
    FPlan Plan;
    Plan.Heights = {300.0, 300.0};
    const auto Room = [&](const TCHAR* Name, int32 Storey, double X0, double Y0, double X1, double Y1) {
        Plan.Rooms.Add({Name, Storey, FRect{FVector2D(X0, Y0), FVector2D(X1, Y1)}});
        return Plan.Rooms.Num() - 1;
    };
    const int32 Hall = Room(TEXT("Hall"), 0, 0, 0, 600, 400), Kitchen = Room(TEXT("Kitchen"), 0, 600, 0, 1000, 400), Living = Room(TEXT("Living"), 0, 0, 400, 1000, 900);
    const int32 Bed = Room(TEXT("Bed"), 1, 0, 0, 1000, 400), Landing = Room(TEXT("Landing"), 1, 0, 400, 1000, 900);
    const auto Door = [&](int32 A, int32 B, int32 Side) {
        FOpening O;
        O.A = A;
        O.B = B;
        O.Side = Side;
        Plan.Openings.Add(O);
    };
    Door(Hall, Kitchen, INDEX_NONE);
    Door(Hall, Living, INDEX_NONE);
    Door(Hall, INDEX_NONE, 3); // the front door, -Y
    Door(Bed, Landing, INDEX_NONE);
    FOpening Window;
    Window.A = Living;
    Window.Side = 2;
    Window.bWindow = true;
    Window.Width = 150.0;
    Window.Height = 120.0;
    Window.Sill = 90.0;
    Plan.Openings.Add(Window);
    FStair Up;
    Up.From = Living;
    Up.To = Landing;
    Plan.Stairs.Add(Up);
    return Plan;
}

double Area(const TArray<McpFloorPlan::FPiece>& Pieces, McpFloorPlan::EKind Kind, int32 Storey)
{
    double Sum = 0.0;
    for (const McpFloorPlan::FPiece& P : Pieces) Sum += P.Kind == Kind && P.Storey == Storey ? P.Size.X * P.Size.Y : 0.0;
    return Sum;
}
} // namespace

// Known answers: a union less a hole is cut into rectangles of the right area; a two-storey plan's openings and stairs are
// placed (the flight inside both rooms), its shell shares no volume, each storey's floor is its rooms (to the wall's
// middle) less the stairwell, a wall two rooms share is built once (cut round its door), a window leaves a sill and a
// lintel, nothing above is a ceiling only where no room stands over it, and the roof's eaves reach past it; a door wider
// than its wall is refused with what it needs; a plane laid as a wall turns its flat side across the wall, as a step
// lies level on its top, as a ceiling under it facing down.
bool FMcpFloorPlanTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpFloorPlan;
    const TArray<TPair<FRect, int32>> Parts = Region({FRect{FVector2D(0, 0), FVector2D(400, 200)}, FRect{FVector2D(200, 0), FVector2D(600, 300)}}, {FRect{FVector2D(100, 50), FVector2D(150, 100)}});
    double Sum = 0.0;
    for (const TPair<FRect, int32>& P : Parts) Sum += P.Key.Size().X * P.Key.Size().Y;
    TestEqual(TEXT("two rectangles' union less a hole, by area"), Sum, 400.0 * 200.0 + 400.0 * 300.0 - 200.0 * 200.0 - 50.0 * 50.0, 1e-6);

    FPlan Plan = TwoStoreys();
    FString Why;
    TestTrue(FString::Printf(TEXT("openings placed (%s)"), *Why), PlaceOpenings(Plan, Why));
    TestTrue(FString::Printf(TEXT("stairs placed (%s)"), *Why), PlaceStairs(Plan, Why));
    const FStair& S = Plan.Stairs[0];
    TestEqual(TEXT("17 steps of 30 cm climb 300 cm"), S.Length, 510.0, 1e-6);
    TArray<FPiece> Pieces;
    LaySlabs(Plan, Pieces);
    LayWalls(Plan, Pieces);
    LayStairs(Plan, Pieces);
    const TArray<FIntPoint> Shared = Overlapping(Pieces);
    TestEqual(TEXT("no two boxes share volume"), Shared.Num(), 0);
    TestEqual(TEXT("ground floor: 1020 x 920"), Area(Pieces, EKind::Floor, 0), 1020.0 * 920.0, 1e-3);
    TestEqual(TEXT("upper floor: 1020 x 920 less a 510 x 120 stairwell and the 20 cm strip it leaves under the outer wall"), Area(Pieces, EKind::Floor, 1), 1020.0 * 920.0 - 510.0 * 120.0 - 1020.0 * 20.0, 1e-3);
    TestTrue(TEXT("that strip laid as the wall's footing"), Pieces.ContainsByPredicate([](const FPiece& P) { return P.Kind == EKind::Wall && P.Storey == 1 && FMath::Abs(P.Size.X - 1020.0) < 1e-3 && FMath::Abs(P.Size.Y - 20.0) < 1e-3; }));
    TestEqual(TEXT("no ceiling under the upper storey"), Area(Pieces, EKind::Ceiling, 0), 0.0, 1e-3);
    TestEqual(TEXT("a ceiling over the upper storey"), Area(Pieces, EKind::Ceiling, 1), 1020.0 * 920.0, 1e-3);
    TestEqual(TEXT("its roof 30 cm past it all round"), Area(Pieces, EKind::Roof, 1), 1080.0 * 980.0, 1e-3);
    TestEqual(TEXT("and no roof over the ground storey, whose top is all floor above"), Area(Pieces, EKind::Roof, 0), 0.0, 1e-3);
    int32 HallKitchen = 0, Sills = 0, Steps = 0;
    for (const FPiece& P : Pieces)
    {
        HallKitchen += P.Kind == EKind::Wall && P.Storey == 0 && FMath::Abs(P.Center.X - 600.0) < 1.0 && P.Size.X < 30.0 ? 1 : 0;
        Sills += P.Kind == EKind::Wall && P.Storey == 0 && FMath::Abs(P.Center.Y - 900.0) < 1.0 && P.Size.Z < 100.0 ? 1 : 0;
        Steps += P.Kind == EKind::Stairs ? 1 : 0;
    }
    TestEqual(TEXT("the hall-kitchen wall once: beside the door twice and a lintel"), HallKitchen, 3);
    TestEqual(TEXT("the living room window: a sill and a lintel"), Sills, 2);
    TestEqual(TEXT("17 steps"), Steps, 17);

    // With the agent's passage set, the flight still finds a place that leaves both rooms joined.
    FPlan Walked = TwoStoreys();
    Walked.Passage = 114.0;
    TestTrue(FString::Printf(TEXT("joined with a 114 cm passage (%s)"), *Why), PlaceOpenings(Walked, Why) && PlaceStairs(Walked, Why));

    FPlan Wide = TwoStoreys();
    Wide.Openings[0].Width = 400.0;
    TestFalse(TEXT("a 400 cm door in a 400 cm wall is refused"), PlaceOpenings(Wide, Why));
    TestTrue(FString::Printf(TEXT("naming what it needs (%s)"), *Why), Why.Contains(TEXT("needs 440 cm")));

    if (UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")))
    {
        FPiece Wall;
        Wall.Kind = EKind::Wall;
        Wall.Center = FVector(0, 0, 150);
        Wall.Size = FVector(20, 400, 280);
        const FTransform Fit = FitMesh(*Plane, Wall);
        TestTrue(TEXT("a plane as a wall: its flat side across the wall"), FMath::Abs(FVector::DotProduct(Fit.GetRotation().RotateVector(FVector::UpVector), FVector::ForwardVector)) > 0.99);
        const FBox Drawn = Plane->GetBoundingBox().TransformBy(Fit);
        TestTrue(TEXT("and it spans the wall"), FMath::Abs(Drawn.GetSize().Y - 400.0) < 1.0 && FMath::Abs(Drawn.GetSize().Z - 280.0) < 1.0);
        // A step taller than its tread: the plane is its tread, level on top and facing up; a ceiling's faces down.
        FPiece Step;
        Step.Kind = EKind::Stairs;
        Step.Center = FVector(0, 0, 88);
        Step.Size = FVector(30, 160, 176);
        const FTransform Tread = FitMesh(*Plane, Step);
        const FBox Top = Plane->GetBoundingBox().TransformBy(Tread);
        TestTrue(TEXT("a plane as a step: its tread, level and facing up"), Tread.GetRotation().RotateVector(FVector::UpVector).Z > 0.99 && FMath::Abs(Top.Max.Z - 176.0) < 1.0 && FMath::Abs(Top.GetSize().X - 30.0) < 1.0);
        Step.Kind = EKind::Ceiling;
        TestTrue(TEXT("a plane as a ceiling: under it, facing down"), FitMesh(*Plane, Step).GetRotation().RotateVector(FVector::UpVector).Z < -0.99 && FMath::Abs(Plane->GetBoundingBox().TransformBy(FitMesh(*Plane, Step)).Min.Z) < 1.0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveShellRetirement, "EngineWire.Preservation.ShellRetirement",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPreserveShellRetirement::RunTest(const FString&)
{
    TestFalse(TEXT("skipped spawn retains old shell"), McpFloorPlan::CompleteSpawn(false, false, 3, 2));
    TestFalse(TEXT("a failed proof retains old solid"), McpFloorPlan::CompleteSpawn(true, false, 3, 1));
    TestTrue(TEXT("complete shell may replace"), McpFloorPlan::CompleteSpawn(false, false, 3, 3));
    return true;
}
#endif

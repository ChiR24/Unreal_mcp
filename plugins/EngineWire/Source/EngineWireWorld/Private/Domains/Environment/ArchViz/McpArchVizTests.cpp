// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/ArchViz/McpArchViz.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/Solvers/CpSat/McpCpSat.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpArchVizTest, "EngineWire.Environment.ArchViz",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: a 90 degree view on a full-frame sensor is an 18 mm lens, 75 degrees about 23.5 mm, and its vertical
// view at 16:9 is 58.7 degrees. The frustum holds what is ahead within both half angles and past the near limit, and
// not what is behind or above. A room's samples cover its floor grid and each wall level's ring once; spots stand
// evenly off both walls. Greedy coverage takes the largest set, then the most new, and stops under the least gain. The
// exposure round-trips: f/8 at 1/125 s and ISO 100 is EV100 12.97.
bool FMcpArchVizTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpArchViz;
  FLens Wide;
  Wide.HFovDeg = 90.0;
  TestTrue(TEXT("90 degrees is 18 mm"), FMath::IsNearlyEqual(Wide.FocalMm(), 18.0, 1e-6));
  TestTrue(TEXT("its vertical view at 16:9"), FMath::IsNearlyEqual(Wide.VFovDeg(), 58.72, 0.01));
  const FLens Normal;
  TestTrue(TEXT("75 degrees is about 23.5 mm"), FMath::IsNearlyEqual(Normal.FocalMm(), 23.46, 0.01));

  const FVector Cam(0, 0, 0);
  TestTrue(TEXT("ahead is seen"), InFrustum(Cam, 0.0, Normal, FVector(100, 0, 0), 30.0));
  TestFalse(TEXT("behind is not"), InFrustum(Cam, 0.0, Normal, FVector(-100, 0, 0), 30.0));
  TestTrue(TEXT("42 degrees off is in a 90 degree view"), InFrustum(Cam, 0.0, Wide, FVector(100, 90, 0), 30.0));
  TestFalse(TEXT("but not a 75 degree one"), InFrustum(Cam, 0.0, Normal, FVector(100, 90, 0), 30.0));
  TestTrue(TEXT("turned to face it, it is"), InFrustum(Cam, 42.0, Normal, FVector(100, 90, 0), 30.0));
  TestTrue(TEXT("a little up is in"), InFrustum(Cam, 0.0, Wide, FVector(100, 0, 50), 30.0));
  TestFalse(TEXT("steeply up is out"), InFrustum(Cam, 0.0, Wide, FVector(100, 0, 70), 30.0));
  TestFalse(TEXT("too near is out"), InFrustum(Cam, 0.0, Wide, FVector(10, 0, 0), 30.0));

  McpInterior::FRoom Room;
  Room.Min = FVector2D(0, 0);
  Room.Max = FVector2D(100, 100);
  Room.Height = 100.0;
  const TArray<FVector> Points = Samples(Room, 50.0, 0.0);
  TestEqual(TEXT("9 on the floor and two rings of 8 on the walls"), Points.Num(), 25);
  TSet<FVector> Unique(Points);
  TestEqual(TEXT("each once"), Unique.Num(), Points.Num());
  bool bInside = true;
  for (const FVector &P : Points) {
    bInside &= P.X >= 0 && P.X <= 100 && P.Y >= 0 && P.Y <= 100 && P.Z >= 0 && P.Z <= 100;
  }
  TestTrue(TEXT("all within the room"), bInside);

  Room.Max = FVector2D(260, 260);
  const TArray<FVector> Stands = Spots(Room, 100.0, 40.0, 160.0);
  TestEqual(TEXT("2 by 2 spots"), Stands.Num(), 4);
  TestTrue(TEXT("evenly off both walls"), Stands.Num() == 4 && FMath::IsNearlyEqual(Stands[0].X, 80.0) && FMath::IsNearlyEqual(Stands[3].X, 180.0));
  TestTrue(TEXT("at eye height"), Stands.Num() > 0 && FMath::IsNearlyEqual(Stands[0].Z, 160.0));
  Room.Max = FVector2D(60, 60);
  TestEqual(TEXT("no spot in a room narrower than its clearance"), Spots(Room, 100.0, 40.0, 160.0).Num(), 0);

  auto Set = [](std::initializer_list<int32> Members) {
    TBitArray<> Out(false, 6);
    for (const int32 M : Members) {
      Out[M] = true;
    }
    return Out;
  };
  const TArray<TBitArray<>> Sets = {Set({0, 1, 2, 3}), Set({0, 1}), Set({4, 5}), Set({3, 4, 5})};
  TestTrue(TEXT("the largest, then the most new"), Greedy(Sets, 5, 1) == TArray<int32>({0, 2}));
  TestTrue(TEXT("at most MaxPicks"), Greedy(Sets, 1, 1) == TArray<int32>({0}));
  TestTrue(TEXT("none adding MinGain stops it"), Greedy(Sets, 5, 3) == TArray<int32>({0}));
  TestEqual(TEXT("nothing from nothing"), Greedy(TArray<TBitArray<>>(), 5, 1).Num(), 0);

  // Where greedy is short of the best: it takes the middle four, then one more (5 of 6); the two halves cover all six.
  // CP-SAT proves the halves optimal; barring them as near-duplicates leaves greedy's answer as the best there is.
  const TArray<TBitArray<>> Trap = {Set({0, 1, 2}), Set({3, 4, 5}), Set({1, 2, 3, 4})};
  TestTrue(TEXT("greedy takes the middle first"), Greedy(Trap, 2, 1) == TArray<int32>({2, 0}));
  FString NoSolver;
  if (McpCpSat::Available(NoSolver)) {
    const FPicks Best = PickViews(Trap, {{}, {}, {}}, 2, 1, 5.0);
    TestTrue(TEXT("CP-SAT covers all six with the halves"), Best.Solver == TEXT("cp-sat") && Best.bOptimal && Best.Covered == 6 && Best.GreedyCovered == 5);
    const FPicks Apart = PickViews(Trap, {{1}, {0}, {}}, 2, 1, 5.0);
    TestTrue(TEXT("with the halves too alike, five"), Apart.bOptimal && Apart.Covered == 5 && Apart.Views.Num() == 2);
    const FPicks Worth = PickViews(Trap, {{}, {}, {}}, 3, 2, 5.0);
    TestTrue(TEXT("a third view adding nothing is not shown"), Worth.bOptimal && Worth.Views.Num() == 2 && Worth.Covered == 6);
  } else {
    AddWarning(FString::Printf(TEXT("CP-SAT is not here (%s): its known answers were skipped"), *NoSolver));
  }
  const TArray<TArray<int32>> Near = Conflicts({{FVector(0, 0, 0), 0.0}, {FVector(50, 0, 0), 22.5}, {FVector(50, 0, 0), 90.0}, {FVector(500, 0, 0), 0.0}}, 100.0, 45.0);
  TestTrue(TEXT("near and facing alike conflict; turned or far do not"), Near[0] == TArray<int32>({1}) && Near[2].Num() == 0 && Near[3].Num() == 0);

  TestTrue(TEXT("f/1, 1 s, ISO 100 is EV100 0"), FMath::IsNearlyEqual(Ev100Of(1.0, 1.0, 100.0), 0.0, 1e-9));
  TestTrue(TEXT("f/8, 1/125 s is EV100 12.97"), FMath::IsNearlyEqual(Ev100Of(1.0 / 125.0, 8.0, 100.0), 12.97, 0.01));
  TestTrue(TEXT("the shutter round-trips"), FMath::IsNearlyEqual(ShutterFor(Ev100Of(1.0 / 125.0, 8.0, 400.0), 8.0, 400.0), 1.0 / 125.0, 1e-9));
  TestTrue(TEXT("ISO 200 halves the shutter"), FMath::IsNearlyEqual(ShutterFor(10.0, 8.0, 200.0), 0.5 * ShutterFor(10.0, 8.0, 100.0), 1e-12));
  return true;
}
#endif

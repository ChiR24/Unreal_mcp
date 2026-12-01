// Copyright (c) 2025 EngineWire Contributors

#include "Domains/LevelStructure/Arena/McpArena.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpArenaTest, "EngineWire.LevelStructure.Arena", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The distance transform against brute force on a floor with a pillar, and the surfaces with no way back.
bool FMcpArenaTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpArena;
  const int32 Nx = 9, Ny = 7;
  TArray<bool> Floor;
  Floor.Init(true, Nx * Ny);
  Floor[3 * Nx + 5] = false; // a pillar
  Floor[0] = false;
  const TArray<double> Clear = Clearance(Floor, Nx, Ny);
  bool bExact = Clear.Num() == Nx * Ny;
  for (int32 Y = 0; bExact && Y < Ny; ++Y) {
    for (int32 X = 0; X < Nx; ++X) {
      double Best = DBL_MAX;
      for (int32 By = -1; By <= Ny; ++By) {
        for (int32 Bx = -1; Bx <= Nx; ++Bx) {
          const bool bInside = Bx >= 0 && By >= 0 && Bx < Nx && By < Ny;
          if (!bInside || !Floor[By * Nx + Bx]) {
            Best = FMath::Min(Best, FMath::Sqrt(double((Bx - X) * (Bx - X) + (By - Y) * (By - Y))));
          }
        }
      }
      bExact = bExact && FMath::IsNearlyEqual(Clear[Y * Nx + X], Best, 1e-9);
    }
  }
  TestTrue(TEXT("clearance is the exact distance to the nearest wall or pillar"), bExact);
  TestEqual(TEXT("the pillar has none"), Clear[3 * Nx + 5], 0.0);
  TestEqual(TEXT("an edge cell is one from outside"), Clear[3 * Nx + 0], 1.0);

  // 0 main; 0 -> 1 -> 0 (a ledge with a way back); 0 -> 2 (a pit); 2 -> 3 (deeper); 4 unreached and leads to 0.
  const TArray<TArray<int32>> Edges = {{1, 2}, {0}, {3}, {}, {0}};
  TArray<int32> Trap = Trapped(Edges, 0);
  Trap.Sort();
  TestTrue(TEXT("the pit and below it are traps"), Trap == TArray<int32>({2, 3}));
  const TArray<bool> Back = ComesBack(Edges, 0);
  TestTrue(TEXT("the ledge and the unreached surface come back, the pit does not"), Back[0] && Back[1] && !Back[2] && !Back[3] && Back[4]);
  TestEqual(TEXT("a main outside the graph has no traps"), Trapped(Edges, 9).Num(), 0);
  return true;
}
#endif

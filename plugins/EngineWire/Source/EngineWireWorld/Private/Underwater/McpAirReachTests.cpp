// Copyright (c) 2025 EngineWire Contributors

#include "Underwater/McpAirReach.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAirReachTest, "EngineWire.World.AirReach",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAirReachTest::RunTest(const FString& Parameters)
{
	using namespace McpAirReach;
	{
		// A pool 10 deep under a layer of air: the bottom is 10 cells from air straight up.
		FGrid Pool;
		Pool.X = 5; Pool.Y = 5; Pool.Z = 11;
		Pool.Cells.Init(ECell::Water, Pool.Num());
		for (int32 J = 0; J < 5; ++J) for (int32 I = 0; I < 5; ++I) { Pool.Cells[Pool.Index(I, J, 10)] = ECell::Air; }
		const FReach Reach = Solve(Pool);
		TestEqual(TEXT("pool: every water cell reaches air"), Reach.Reachable, 250);
		TestEqual(TEXT("pool: the farthest is 1000 cm down"), Reach.FarthestCm, 1000.0, 1e-6);
		TestEqual(TEXT("pool: its way up is 11 cells long"), Reach.PathToAir.Num(), 11);
		TestEqual(TEXT("pool: a 2500 cm breath explores it all"), Traps(Pool, Reach, 2500.0).Num(), 0);
		TestTrue(TEXT("pool: a 1500 cm breath does not reach the bottom and back"), Traps(Pool, Reach, 1500.0).Num() > 0);
	}
	{
		// A flooded tunnel under rock: 1 cell high, 30 long, open to air only at one end.
		FGrid Tunnel;
		Tunnel.X = 31; Tunnel.Y = 1; Tunnel.Z = 3;
		Tunnel.Cells.Init(ECell::Solid, Tunnel.Num());
		for (int32 I = 0; I < 31; ++I) { Tunnel.Cells[Tunnel.Index(I, 0, 0)] = ECell::Water; }
		Tunnel.Cells[Tunnel.Index(0, 0, 1)] = ECell::Water;
		Tunnel.Cells[Tunnel.Index(0, 0, 2)] = ECell::Air;
		const FReach Reach = Solve(Tunnel);
		TestEqual(TEXT("tunnel: the far end is 30 cells along and 2 up (no corner cut through rock)"), Reach.FarthestCm, 3200.0, 1e-6);
		// An air pocket half way shortens it.
		Tunnel.Cells[Tunnel.Index(15, 0, 1)] = ECell::Air;
		const FReach Pocket = Solve(Tunnel);
		TestEqual(TEXT("tunnel: an air pocket at 15 makes the far end 16 cells from air"), Pocket.FarthestCm, 1600.0, 1e-6);
	}
	{
		// Water sealed in rock never reaches air.
		FGrid Sealed;
		Sealed.X = 3; Sealed.Y = 3; Sealed.Z = 3;
		Sealed.Cells.Init(ECell::Solid, Sealed.Num());
		Sealed.Cells[Sealed.Index(1, 1, 1)] = ECell::Water;
		const FReach Reach = Solve(Sealed);
		TestEqual(TEXT("sealed: one water cell, none reachable"), Reach.Reachable, 0);
	}
	return true;
}
#endif

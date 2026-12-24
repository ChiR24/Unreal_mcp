// Copyright (c) 2025 EngineWire Contributors

#include "Locomotion/McpFootPlan.h"
#include "Locomotion/McpLocomotion.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLocomotionTest, "EngineWire.Character.Locomotion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFootBankTest, "EngineWire.Character.FootBank", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A body that root motion takes round a circle leans the same at every key, the first and the last too, where fewer keys say
// how it turns.
bool FMcpFootBankTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpLocomotion;
	constexpr double Radius = 300.0, Speed = 300.0;
	FFootInput In;
	In.bRootMotion = true;
	In.bLoop = false;
	In.Dt = 1.0 / 30.0;
	for (int32 K = 0; K <= 30; ++K)
	{
		const double At = Speed / Radius * K * In.Dt;
		In.Pose.Add({FTransform(FVector(Radius * FMath::Sin(At), Radius * (1.0 - FMath::Cos(At)), 100.0))});
		In.Frames.Key.Add(FTransform::Identity);
	}
	FFootPlan Plan;
	PlanBody(In, FLegs(), Plan);
	const double Lean = BankAngleDeg(Speed, Speed / Radius, 980.0, In.MaxBankDeg);
	if (TestEqual(TEXT("a lean a key"), Plan.Bank.Num(), 31))
	{
		TestTrue(FString::Printf(TEXT("%.2f degrees at the first key, %.2f in the middle, %.2f at the last (%.2f asked)"), Plan.Bank[0], Plan.Bank[15], Plan.Bank[30], Lean),
			FMath::IsNearlyEqual(Plan.Bank[0], Lean, 0.1) && FMath::IsNearlyEqual(Plan.Bank[15], Lean, 0.1) && FMath::IsNearlyEqual(Plan.Bank[30], Lean, 0.1));
	}
	return true;
}

bool FMcpLocomotionTest::RunTest(const FString& Parameters)
{
	using namespace McpLocomotion;
	// The trigger: a foot hovering between the thresholds holds its state; only crossing the far one changes it.
	{
		FTrigger T;
		const TArray<double> H = {0.0, 1.0, 4.0, 5.0, 4.0, 7.0, 5.0, 4.0, 2.0, 1.0};
		const TArray<bool> C = Contacts(H, TArray<double>(), TArray<double>(), T, 1.0, false);
		TestTrue(TEXT("planted until above the release height"), C == TArray<bool>({true, true, true, true, true, false, false, false, true, true}));
		// With speed: a planted foot that starts moving fast is released at once, whatever its height.
		T.bSpeed = true;
		const TArray<bool> S = Contacts({0, 0, 0, 0}, TArray<double>(), {10, 60, 120, 10}, T, 1.0, false);
		TestTrue(TEXT("released above the unlock speed"), S == TArray<bool>({true, true, false, true}));
		// A loop starts from the state its end leaves: the first sample, between the thresholds, follows the wrap.
		const TArray<bool> L = Contacts({5.0, 7, 7, 1, 1, 4.5}, TArray<double>(), TArray<double>(), FTrigger(), 1.0, true);
		TestTrue(TEXT("a loop's first sample planted after its planted end"), L[0]);
		// A heel rising off the ground at 30 cm/s is released while still low; one sliding level is not.
		const TArray<bool> Rise = Contacts({0, 0.5, 1.0, 1.5}, {0, 30, 30, 30}, TArray<double>(), FTrigger(), 1.0, false);
		TestTrue(TEXT("a lifting heel is released"), Rise == TArray<bool>({true, false, false, false}));
		// A foot skimming the ground for two samples at 120 Hz is no plant; the same at 10 Hz is.
		TestTrue(TEXT("a skim is dropped"), !Contacts({9, 1, 1, 9, 9}, TArray<double>(), TArray<double>(), FTrigger(), 1.0 / 120.0, false).Contains(true));
		TestTrue(TEXT("a dwell is kept"), Contacts({9, 1, 1, 9, 9}, TArray<double>(), TArray<double>(), FTrigger(), 0.1, false).Contains(true));
	}
	// Skate: a planted point sliding at 20 cm/s for half a second slides 10 cm and skates every planted sample.
	{
		TArray<FVector3d> P;
		TArray<bool> C;
		const double Dt = 1.0 / 100.0;
		for (int32 I = 0; I <= 100; ++I)
		{
			P.Add(FVector3d(I < 50 ? 0.2 * I : 10.0 + 5.0 * (I - 50), 0, 0));
			C.Add(I < 50);
		}
		const FSkate S = MeasureSkate(HorizontalSpeed(P, Dt, false), C, Dt, 12.0);
		TestEqual(TEXT("planted samples"), S.ContactSamples, 50);
		TestEqual(TEXT("every planted sample skates"), S.SkateSamples, 50);
		TestTrue(TEXT("slid ten centimetres"), FMath::IsNearlyEqual(S.Distance, 10.0, 0.3));
		TestTrue(TEXT("at 20 cm/s"), FMath::IsNearlyEqual(S.P95Speed, 20.0, 0.01));
	}
	// The carry: a full turn brings the turning path back to its start; a straight one goes V T.
	{
		FCarry C;
		C.Velocity = FVector2D(150.0, 0.0);
		C.TurnRate = PI / 2.0;
		TestTrue(TEXT("a full circle closes"), CarryOffset(C, 4.0).Size() < 1e-3); // PI is a float
		TestTrue(TEXT("radius v / w"), FMath::IsNearlyEqual(CarryOffset(C, 2.0).Size(), 2.0 * 150.0 / (PI / 2.0), 1e-6));
		C.TurnRate = 0.0;
		TestTrue(TEXT("straight"), CarryOffset(C, 2.0).Equals(FVector3d(300, 0, 0), 1e-9));
	}
	// The fitted carry: an in-place clip's planted feet slide back at the ground speed, turning with the capsule.
	{
		const double Dt = 1.0 / 120.0, W = 0.8;
		const FVector2D V(30.0, 140.0);
		FCarry C;
		C.Velocity = V;
		C.TurnRate = W;
		// A planted world point, seen from the carried frame, is the component path an ideal in-place clip has.
		TArray<TArray<FVector3d>> Paths;
		TArray<TArray<bool>> Planted;
		Paths.SetNum(1);
		Planted.SetNum(1);
		const FVector3d Fixed(20.0, 10.0, 0.0);
		for (int32 I = 0; I < 60; ++I)
		{
			const double T = I * Dt;
			Paths[0].Add(CarryTurn(C, T).UnrotateVector(Fixed - CarryOffset(C, T)));
			Planted[0].Add(true);
		}
		const FVector2D Fit = FitCarry(Paths, Planted, Dt, W);
		TestTrue(TEXT("the carry recovered"), (Fit - V).Size() < 0.5);
		// A heel landing fast for a few planted samples does not drag it: the median holds.
		TArray<TArray<FVector3d>> Landed = Paths;
		TArray<TArray<bool>> LandedPlanted = Planted;
		Landed.Add(TArray<FVector3d>());
		LandedPlanted.Add(TArray<bool>());
		for (int32 I = 0; I < 8; ++I)
		{
			Landed[1].Add(Paths[0][I] + FVector3d(0.0, 400.0 * I * Dt, 0.0));
			LandedPlanted[1].Add(true);
		}
		TestTrue(TEXT("robust to a landing heel"), (FitCarry(Landed, LandedPlanted, Dt, W) - V).Size() < 1.0);
		// Its world path then stands still.
		TArray<FVector3d> World;
		for (int32 I = 0; I < 60; ++I) World.Add(ToWorld(C, I * Dt, Paths[0][I]));
		const FSkate S = MeasureSkate(HorizontalSpeed(World, Dt, false), Planted[0], Dt, 12.0);
		TestTrue(TEXT("planted in the world"), S.MaxSpeed < 0.1);
	}
	// Coverage: four clips at the cardinal directions leave the diagonals of eight sectors open.
	{
		TArray<FClipMotion> Clips;
		for (double D : {0.0, 90.0, 180.0, -90.0}) Clips.Add({TEXT("walk"), D, 150.0});
		Clips.Add({TEXT("idle"), 0.0, 0.0});
		const FCoverage C = Cover(Clips, 8, TArray<double>(), 10.0);
		TestTrue(TEXT("idle"), C.bIdle);
		TestEqual(TEXT("one gait ring"), C.Rings.Num(), 1);
		TestEqual(TEXT("four diagonal holes"), C.Holes(), 4);
		TestTrue(TEXT("a 90 degree gap"), FMath::IsNearlyEqual(C.Rings[0].MaxGapDeg, 90.0, 1e-6));
		for (double D : {45.0, 135.0, -135.0, -45.0}) Clips.Add({TEXT("walk"), D, 150.0});
		TestEqual(TEXT("eight directions cover eight sectors"), Cover(Clips, 8, TArray<double>(), 10.0).Holes(), 0);
		TestEqual(TEXT("an asked run ring with no clip is all holes"), Cover(Clips, 8, {10.0, 250.0, 500.0}, 10.0).Holes(), 8);
	}
	// The bank: 150 cm/s turning at 90 deg/s leans atan(v w / g) = 13.5 degrees, into the turn.
	{
		const double B = BankAngleDeg(150.0, PI / 2.0, 980.0, 30.0);
		TestTrue(TEXT("atan(v w / g)"), FMath::IsNearlyEqual(B, FMath::RadiansToDegrees(FMath::Atan(150.0 * PI / 2.0 / 980.0)), 1e-9));
		TestTrue(TEXT("signed with the turn"), BankAngleDeg(150.0, -PI / 2.0, 980.0, 30.0) < 0.0);
		TestEqual(TEXT("clamped"), BankAngleDeg(1000.0, 3.0, 980.0, 30.0), 30.0);
	}
	// The follower: asked past the bound it still settles (it runs at nine tenths of it), without overshoot.
	{
		const double Dt = 1.0 / 30.0;
		FFollower F;
		F.Hz = 100.0;
		F.Reset(0.0);
		double Peak = 0.0;
		for (int32 I = 0; I < 300; ++I) Peak = FMath::Max(Peak, F.Step(1.0, Dt));
		TestTrue(TEXT("settled"), FMath::IsNearlyEqual(F.Value, 1.0, 1e-3));
		TestTrue(TEXT("bounded"), Peak < 1.2);
		TestTrue(TEXT("the Jury bound at z = 1 is 2(sqrt 2 - 1) / Dt"), FMath::IsNearlyEqual(JuryBoundHz(1.0, Dt) * 2.0 * PI * Dt, 2.0 * (FMath::Sqrt(2.0) - 1.0), 1e-9));
	}
	// Zero phase: a constant passes untouched, a pulse spreads evenly both ways; the envelope never rises above its input.
	{
		TArray<double> X;
		X.Init(0.0, 61);
		X[30] = -10.0;
		const TArray<double> Y = ZeroPhase(X, 4.0, 1.0 / 30.0, false);
		TestTrue(TEXT("symmetric"), FMath::IsNearlyEqual(Y[25], Y[35], 0.05));
		TArray<double> One;
		One.Init(3.0, 20);
		TestTrue(TEXT("a constant passes"), FMath::IsNearlyEqual(ZeroPhase(One, 4.0, 1.0 / 30.0, true)[7], 3.0, 1e-9));
		const TArray<double> E = LowerEnvelope(X, 4.0, 1.0 / 30.0, false);
		bool bBelow = true;
		for (int32 I = 0; I < X.Num(); ++I) bBelow &= E[I] <= X[I] + 1e-12;
		TestTrue(TEXT("the envelope holds every need"), bBelow && E[30] <= -10.0 + 1e-9);
	}
	// Stairs: 18 cm risers on 28 cm treads from 50 cm on.
	{
		FGround G;
		G.Start = 50.0;
		G.Rise = 18.0;
		G.Run = 28.0;
		TestEqual(TEXT("before the stairs"), G.HeightAt(FVector2D(40, 0)), 0.0);
		TestEqual(TEXT("the first step"), G.HeightAt(FVector2D(60, 0)), 18.0);
		TestEqual(TEXT("the third"), G.HeightAt(FVector2D(50 + 2 * 28 + 1, 0)), 54.0);
		G.Steps = 2;
		TestEqual(TEXT("the landing"), G.HeightAt(FVector2D(500, 0)), 36.0);
	}
	// Plants: a loop planted across its wrap is one plant.
	{
		const TArray<FPlant> P = Plants({true, true, false, false, true, true}, true);
		TestEqual(TEXT("one plant"), P.Num(), 1);
		TestTrue(TEXT("from the last run to the first"), P.Num() == 1 && P[0].First == 4 && P[0].Last == 1);
		TestEqual(TEXT("eases out"), ReleaseWeight(0.06, 0.12), 0.5);
	}
	return true;
}
#endif

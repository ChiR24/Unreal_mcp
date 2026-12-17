// Copyright (c) 2025 EngineWire Contributors

#include "Ragdoll/McpRagdoll.h"
#include "Locomotion/McpLocomotion.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRagdollTest, "EngineWire.Character.Ragdoll", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A drive x'' = -w^2 x - 2 z w x' stepped by symplectic Euler (velocity first, as a physics step does) for Steps steps
// of Dt from x = 1: the largest |x| over the last hundred steps.
double RgLateAmplitude(double W, double Zeta, double Dt, int32 Steps)
{
	double X = 1.0, V = 0.0, Late = 0.0;
	for (int32 I = 0; I < Steps; ++I)
	{
		V += Dt * (-W * W * X - 2.0 * Zeta * W * V);
		X += Dt * V;
		if (I >= Steps - 100) Late = FMath::Max(Late, FMath::Abs(X));
	}
	return Late;
}

McpRagdoll::FBody RgBody(const TCHAR* Class, int32 Parent, const FVector3d& Center, double Radius, double Length)
{
	McpRagdoll::FBody B;
	B.Class = Class;
	B.ParentBody = Parent;
	B.Center = Center;
	B.Axis = FVector3d::ZAxisVector;
	B.Radius = B.FittedRadius = Radius;
	B.Length = Length;
	return B;
}
} // namespace

bool FMcpRagdollTest::RunTest(const FString& Parameters)
{
	using namespace McpRagdoll;
	const double Dt = 1.0 / 60.0;
	// The bound: w Dt <= 2(sqrt(z^2 + 1) - z), the Jury condition of symplectic Euler on a damped drive.
	const double Bound = McpLocomotion::JuryBoundHz(1.0, Dt);
	TestTrue(TEXT("the critically damped bound at 60 Hz is 2(sqrt 2 - 1) per step"), FMath::IsNearlyEqual(2.0 * PI * Bound * Dt, 2.0 * (FMath::Sqrt(2.0) - 1.0), 1e-9));
	for (const double Zeta : {0.3, 1.0, 2.0})
	{
		const double W = 2.0 * PI * McpLocomotion::JuryBoundHz(Zeta, Dt);
		TestTrue(FString::Printf(TEXT("zeta %.1f: a drive just inside the bound settles"), Zeta), RgLateAmplitude(0.98 * W, Zeta, Dt, 4000) < 1e-3);
		TestTrue(FString::Printf(TEXT("zeta %.1f: a drive just past the bound diverges"), Zeta), RgLateAmplitude(1.02 * W, Zeta, Dt, 4000) > 10.0);
	}
	const TArray<FProfile> Profiles = PlanProfiles(Dt);
	const FDriveScale Scale = EngineDriveScale();
	TestEqual(TEXT("three profiles"), Profiles.Num(), 3);
	for (const FProfile& P : Profiles)
	{
		const double W = 2.0 * PI * P.Used;
		TestTrue(P.Name.ToString() + TEXT(" inside the bound with a tenth to spare"), P.Used <= 0.9 * Bound + 1e-9);
		TestTrue(P.Name.ToString() + TEXT(" reaches the solver as a critically damped spring"), FMath::IsNearlyEqual(P.OrientationStrength * Scale.AngularStiffness, W * W, 1e-6) && FMath::IsNearlyEqual(P.AngularVelocityStrength * Scale.AngularDamping, 2.0 * W, 1e-6));
	}
	// Masses: Dempster's fractions, then parent/child within 5:1, summing to the total.
	FCompiled C;
	C.Bodies.Add(RgBody(TEXT("pelvis"), INDEX_NONE, FVector3d(0, 0, 100), 15, 10));
	C.Bodies.Add(RgBody(TEXT("thigh"), 0, FVector3d(10, 0, 70), 8, 30));
	C.Bodies.Add(RgBody(TEXT("shank"), 1, FVector3d(10, 0, 30), 5, 30));
	C.Bodies.Add(RgBody(TEXT("foot"), 2, FVector3d(10, 5, 3), 1, 2));
	AllocateMass(C, 70.0, 5.0);
	double Sum = 0.0;
	for (const FBody& B : C.Bodies) Sum += B.Mass;
	TestTrue(TEXT("masses sum to the total"), FMath::IsNearlyEqual(Sum, 70.0, 1e-6));
	for (const FBody& B : C.Bodies)
	{
		if (B.ParentBody == INDEX_NONE) continue;
		const double Ratio = FMath::Max(B.Mass, C.Bodies[B.ParentBody].Mass) / FMath::Max(1e-12, FMath::Min(B.Mass, C.Bodies[B.ParentBody].Mass));
		TestTrue(FString::Printf(TEXT("%s to its parent within 5:1 (%.2f)"), *B.Class, Ratio), Ratio <= 5.0 + 1e-6);
	}
	TestTrue(TEXT("the pelvis outweighs the thigh, the thigh the shank (Dempster)"), C.Bodies[0].Mass > C.Bodies[1].Mass && C.Bodies[1].Mass > C.Bodies[2].Mass);
	{
		// Two mirror legs on sides -1 and +1, each foot with a toe: both sides take Dempster's fractions, so a body weighs
		// what its mirror does, and each segment's share of the whole is its fraction over the fractions present (the
		// pelvis's and two legs' 0.464), a foot's shared with its toe.
		FCompiled Legs;
		Legs.Bodies.Add(RgBody(TEXT("pelvis"), INDEX_NONE, FVector3d(0, 0, 100), 15, 10));
		for (const int32 Side : {-1, 1})
		{
			const int32 Thigh = Legs.Bodies.Add(RgBody(TEXT("thigh"), 0, FVector3d(10 * Side, 0, 70), 8, 30));
			const int32 Shank = Legs.Bodies.Add(RgBody(TEXT("shank"), Thigh, FVector3d(10 * Side, 0, 30), 5, 30));
			const int32 Foot = Legs.Bodies.Add(RgBody(TEXT("foot"), Shank, FVector3d(10 * Side, 5, 3), 3, 8));
			Legs.Bodies.Add(RgBody(TEXT("toe"), Foot, FVector3d(10 * Side, 15, 2), 2, 3));
			for (int32 K = Thigh; K < Legs.Bodies.Num(); ++K) Legs.Bodies[K].Side = Side;
		}
		AllocateMass(Legs, 70.0, 100.0);
		for (int32 K = 1; K <= 4; ++K)
		{
			TestTrue(FString::Printf(TEXT("the left %s weighs what the right one does (%.4f, %.4f kg)"), *Legs.Bodies[K].Class, Legs.Bodies[K].Mass, Legs.Bodies[K + 4].Mass), FMath::IsNearlyEqual(Legs.Bodies[K].Mass, Legs.Bodies[K + 4].Mass, 1e-9));
		}
		const double Present = 0.142 + 2.0 * (0.100 + 0.0465 + 0.0145);
		for (const int32 Leg : {0, 4})
		{
			TestTrue(TEXT("a thigh's share is Dempster's"), FMath::IsNearlyEqual(Legs.Bodies[1 + Leg].Mass / 70.0, 0.100 / Present, 1e-9));
			TestTrue(TEXT("a shank's share is Dempster's"), FMath::IsNearlyEqual(Legs.Bodies[2 + Leg].Mass / 70.0, 0.0465 / Present, 1e-9));
			TestTrue(TEXT("a foot and its toe share the foot's"), FMath::IsNearlyEqual((Legs.Bodies[3 + Leg].Mass + Legs.Bodies[4 + Leg].Mass) / 70.0, 0.0145 / Present, 1e-9));
		}
		TestTrue(TEXT("the pelvis's share is Dempster's"), FMath::IsNearlyEqual(Legs.Bodies[0].Mass / 70.0, 0.142 / Present, 1e-9));
	}
	// Chaos's swing cone, measured along the swing: inside it nothing; a hinge's swing 2 of 1 degree passed by a 3 degree
	// swing about Y by 2; a zero half passed by the whole swing; a corner inside both halves but outside the ellipse.
	TestEqual(TEXT("inside the cone"), PastSwingCone(30.0, 0.5, 70.0, 1.0), 0.0);
	TestTrue(TEXT("a hinge 3 degrees off its axis is 2 past a 1 degree half"), FMath::IsNearlyEqual(PastSwingCone(0.0, 3.0, 70.0, 1.0), 2.0, 1e-9));
	TestTrue(TEXT("a zero half admits no swing about its axis"), FMath::IsNearlyEqual(PastSwingCone(0.0, 3.0, 70.0, 0.0), 3.0, 1e-9));
	TestTrue(TEXT("(40, 40) is inside 45 by 50 axis by axis, outside the ellipse"), PastSwingCone(40.0, 40.0, 45.0, 50.0) > 5.0);
	{
		// Stage 4b on a hinge (no abduction: written at the 1 degree floor): a key bent 30 degrees about an axis 8 degrees
		// off its flexion axis (about 4 degrees of swing 2) is outside, so the joint is widened, re-centred and reported;
		// a key bent about the flexion axis alone, inside the range, widens nothing.
		McpAutoRig::FSkeleton Skeleton;
		Skeleton.Bones.SetNum(2);
		Skeleton.Bones[0].Name = TEXT("thigh_l");
		Skeleton.Bones[1].Name = TEXT("calf_l");
		Skeleton.Bones[1].Parent = 0;
		FCompiled Bent;
		Bent.Bodies.Add(RgBody(TEXT("thigh"), INDEX_NONE, FVector3d(0, 0, 70), 8, 30));
		Bent.Bodies.Add(RgBody(TEXT("shank"), 0, FVector3d(0, 0, 30), 5, 30));
		Bent.Bodies[0].Bone = 0;
		Bent.Bodies[1].Bone = 1;
		FJoint Knee;
		Knee.Body = 1;
		Knee.Parent = 0;
		Knee.Swing1 = 70.0;
		Knee.Twist = 5.0;
		const FVector3d OffAxis = FVector3d(0.0, FMath::Sin(FMath::DegreesToRadians(8.0)), FMath::Cos(FMath::DegreesToRadians(8.0)));
		auto Clip = [](const FQuat& Bend) { return TArray<TArray<TArray<FTransform>>>{{{FTransform::Identity, FTransform::Identity}, {FTransform::Identity, FTransform(Bend)}}}; };
		TArray<FJoint> Joints = {Knee};
		TArray<TSharedPtr<FJsonValue>> Rows;
		FitLimitsToClips(Skeleton, Bent, Clip(FQuat(FVector3d::ZAxisVector, FMath::DegreesToRadians(30.0))), 5.0, Joints, Rows);
		TestEqual(TEXT("a bend about the flexion axis inside its range widens nothing"), Rows.Num(), 0);
		FitLimitsToClips(Skeleton, Bent, Clip(FQuat(OffAxis, FMath::DegreesToRadians(30.0))), 5.0, Joints, Rows);
		TestEqual(TEXT("a bend off the flexion axis widens the hinge"), Rows.Num(), 1);
		TestTrue(TEXT("its swing 2 grown past the 1 degree floor"), Joints[0].Swing2 > 4.0);
		if (Rows.Num() == 1)
		{
			const TSharedPtr<FJsonObject> Row = Rows[0]->AsObject();
			TestEqual(TEXT("the row names the knee"), Row->GetStringField(TEXT("bone")), FString(TEXT("calf_l")));
			TestTrue(TEXT("it was past before"), Row->GetNumberField(TEXT("pastBefore")) > 1.0);
			TestTrue(TEXT("and is inside after"), Row->GetNumberField(TEXT("pastAfter")) <= 1e-3);
		}
	}
	// The tree's diameter: a leg is three joints, two legs off one pelvis six foot to foot; a lone body adds nothing.
	TestEqual(TEXT("one leg: three joints end to end"), TreeDiameter(4, {{1, 0}, {2, 1}, {3, 2}}), 3);
	TestEqual(TEXT("two legs: six joints foot to foot"), TreeDiameter(7, {{1, 0}, {2, 1}, {3, 2}, {4, 0}, {5, 4}, {6, 5}}), 6);
	TestEqual(TEXT("two trees: the longer one's"), TreeDiameter(6, {{1, 0}, {2, 1}, {4, 3}}), 2);
	// Iterations from Gauss-Seidel's convergence on a chain: a sweep of an error e^{i j pi/(D+1)} keeps cos^2 of it.
	for (const int32 D : {10, 16})
	{
		const int32 K = PositionIterationsFor(D);
		TestTrue(FString::Printf(TEXT("chain of %d: %d passes take the slowest error to a quarter"), D, K), FMath::Pow(FMath::Square(FMath::Cos(PI / (D + 1.0))), K) <= 0.25 + 1e-12 && FMath::Pow(FMath::Square(FMath::Cos(PI / (D + 1.0))), K - 1) > 0.25);
	}
	TestEqual(TEXT("a short tree takes the engine's eight"), PositionIterationsFor(3), 8);
	{
		// The model problem itself: Gauss-Seidel on x_j = (x_{j-1} + x_{j+1}) / 2 over D unknowns, ends held at zero,
		// from the slowest mode; after PositionIterationsFor(D) sweeps its error is about a quarter.
		const int32 D = 10;
		TArray<double> X;
		X.SetNum(D + 2);
		for (int32 J = 0; J < D + 2; ++J) X[J] = FMath::Sin(J * PI / (D + 1.0));
		const double Start = X[(D + 1) / 2];
		for (int32 Sweep = 0; Sweep < PositionIterationsFor(D); ++Sweep)
		{
			for (int32 J = 1; J <= D; ++J) X[J] = 0.5 * (X[J - 1] + X[J + 1]);
		}
		double Peak = 0.0;
		for (const double V : X) Peak = FMath::Max(Peak, FMath::Abs(V));
		TestTrue(FString::Printf(TEXT("a chain of ten relaxed to %.3f of its error"), Peak / Start), Peak / Start < 0.5);
	}
	// Capsule gaps and the rest overlap rule.
	FCompiled Pair;
	Pair.Bodies.Add(RgBody(TEXT("thigh"), INDEX_NONE, FVector3d(0, 0, 0), 5, 20));
	Pair.Bodies.Add(RgBody(TEXT("thigh"), INDEX_NONE, FVector3d(12, 0, 0), 5, 20));
	TestTrue(TEXT("parallel capsules 12 apart with radius 5 have a 2 cm gap"), FMath::IsNearlyEqual(CapsuleGap(Pair.Bodies[0], Pair.Bodies[1]), 2.0, 1e-9));
	TestEqual(TEXT("apart: no overlap"), Interpenetrating(Pair, 0.25).Num(), 0);
	Pair.Bodies[1].Center = FVector3d(9.5, 0, 0);
	TestEqual(TEXT("0.5 cm into each other: an overlap"), Interpenetrating(Pair, 0.25).Num(), 1);
	Pair.NoCollide.Add({0, 1});
	TestEqual(TEXT("kept from colliding: no overlap counted"), Interpenetrating(Pair, 0.25).Num(), 0);
	return true;
}
#endif

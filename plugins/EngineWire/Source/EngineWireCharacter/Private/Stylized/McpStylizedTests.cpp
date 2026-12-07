// Copyright (c) 2025 EngineWire Contributors

#include "Stylized/McpStylized.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpStylizedTest, "EngineWire.Character.Stylized", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpStylizedTest::RunTest(const FString& Parameters)
{
	using namespace McpStylized;
	// Bernstein: a partition of unity with linear precision.
	for (const double X : {0.0, 0.3, 0.71, 1.0})
	{
		double Sum = 0.0, Mean = 0.0;
		for (int32 I = 0; I <= 4; ++I)
		{
			Sum += Bernstein(4, I, X);
			Mean += Bernstein(4, I, X) * I / 4.0;
		}
		TestTrue(FString::Printf(TEXT("Bernstein sums to one at %.2f"), X), FMath::IsNearlyEqual(Sum, 1.0, 1e-12));
		TestTrue(FString::Printf(TEXT("Bernstein reproduces x at %.2f"), X), FMath::IsNearlyEqual(Mean, X, 1e-12));
	}
	// A tilted box around a cloud: at rest the lattice is the identity, and the basis morphs blend to the Bernstein sum.
	FRandomStream Random(7);
	TArray<FVector3d> Points;
	const FQuat Tilt(FVector3d(1, 2, 3).GetSafeNormal(), 0.6);
	for (int32 I = 0; I < 200; ++I) Points.Add(Tilt.RotateVector(FVector3d(Random.FRandRange(-40, 40), Random.FRandRange(-15, 15), Random.FRandRange(-5, 5))));
	FLattice L = FitBox(Points, 0.05);
	L.Name = TEXT("Test");
	L.Frozen = 1;
	TestTrue(TEXT("the box's long edge follows the cloud's long axis"), FMath::Abs(L.Edge[0].GetSafeNormal() | Tilt.RotateVector(FVector3d::XAxisVector)) > 0.99);
	TestTrue(TEXT("the box's edges are orthogonal and right-handed"), FMath::Abs(L.Edge[0] | L.Edge[1]) < 1e-6 && ((L.Edge[0] ^ L.Edge[1]) | L.Edge[2]) > 0.0);
	double Identity = 0.0;
	for (const FVector3d& P : Points)
	{
		const FVector3d S = L.Local(P);
		TestTrue(TEXT("every fitted point is inside its box"), S.X >= 0 && S.X <= 1 && S.Y >= 0 && S.Y <= 1 && S.Z >= 0 && S.Z <= 1);
		Identity = FMath::Max(Identity, FVector3d::Dist(L.Deform(S, [](const FIntVector&) { return FVector3d::ZeroVector; }), P));
	}
	TestTrue(FString::Printf(TEXT("the rest lattice is the identity (%.2g cm)"), Identity), Identity < 1e-9);
	TestEqual(TEXT("a 4-point lattice with its shell still moves 2 x 2 x 2 control points"), L.Movable().Num(), 8);
	TMap<FIntVector, FVector3d> Offset;
	TArray<FVector3d> Blend = Points;
	for (const FIntVector& C : L.Movable())
	{
		FVector3d O = FVector3d::ZeroVector;
		for (int32 A = 0; A < 3; ++A)
		{
			const double W = Random.FRandRange(-1, 1);
			O += L.Edge[A].GetSafeNormal() * (W * L.Spacing(A));
			const TArray<FVector3f> Morph = BasisMorph(L, Points, C, A);
			for (int32 V = 0; V < Points.Num(); ++V) Blend[V] += W * FVector3d(Morph[V]);
		}
		Offset.Add(C, O);
	}
	double Error = 0.0;
	for (int32 V = 0; V < Points.Num(); ++V)
	{
		const FVector3d Exact = L.Deform(L.Local(Points[V]), [&](const FIntVector& C) { const FVector3d* O = Offset.Find(C); return O ? *O : FVector3d::ZeroVector; });
		Error = FMath::Max(Error, FVector3d::Dist(Exact, Blend[V]));
	}
	TestTrue(FString::Printf(TEXT("blended basis morphs are the Bernstein sum (%.2g cm, float deltas)"), Error), Error < 1e-3);
	// A still shell: a point on the box's face does not move, whatever the inner control points do.
	const FVector3d Face = L.Deform(FVector3d(0.0, 0.4, 0.6), [&](const FIntVector& C) { const FVector3d* O = Offset.Find(C); return O ? *O : FVector3d::ZeroVector; });
	TestTrue(TEXT("a face of a lattice with a still shell stays put (C0)"), FVector3d::Dist(Face, L.Origin + 0.4 * L.Edge[1] + 0.6 * L.Edge[2]) < 1e-9);
	// A straight chain of three bones along X, stretched to twice its length: the tip twice as far, each segment bone
	// scaled 2 along itself and 1/sqrt 2 across (its volume kept), the tip bone and a side child back at their size.
	{
		const TArray<int32> Parents = {INDEX_NONE, 0, 1, 2, 1};
		TArray<FTransform> Local = {FTransform(FVector3d(0, 0, 100)), FTransform(FVector3d(10, 0, 0)), FTransform(FVector3d(10, 0, 0)), FTransform(FVector3d(10, 0, 0)), FTransform(FVector3d(0, 5, 0))};
		TArray<FTransform> Comp;
		ComposePose(Parents, Local, Comp);
		FChain Chain;
		Chain.Bones = {1, 2, 3};
		StretchPose(Parents, Chain, 2.0, FVector3d::ZeroVector, true, Local, Comp);
		const double InvSqrt2 = 1.0 / FMath::Sqrt(2.0);
		TestTrue(TEXT("the stretched chain's tip is twice as far"), FMath::IsNearlyEqual(FVector3d::Dist(Comp[1].GetLocation(), Comp[3].GetLocation()), 40.0, 1e-6));
		const FVector3d S1 = Comp[1].GetScale3D(), S2 = Comp[2].GetScale3D();
		TestTrue(TEXT("a segment bone is scaled 2 along and 1/sqrt 2 across"), S1.Equals(FVector3d(2.0, InvSqrt2, InvSqrt2), 1e-9) && S2.Equals(S1, 1e-9));
		TestTrue(TEXT("each segment keeps its volume"), FMath::IsNearlyEqual(S1.X * S1.Y * S1.Z, 1.0, 1e-9));
		TestTrue(TEXT("the last bone keeps its size"), Comp[3].GetScale3D().Equals(FVector3d::OneVector, 1e-9));
		TestTrue(TEXT("a side child keeps its size and rides the squashed cross-section"), Comp[4].GetScale3D().Equals(FVector3d::OneVector, 1e-9) && FMath::IsNearlyEqual(Comp[4].GetLocation().Y, 5.0 * InvSqrt2, 1e-9));
	}
	return true;
}
#endif

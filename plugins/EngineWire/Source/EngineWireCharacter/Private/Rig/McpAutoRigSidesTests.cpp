// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRig.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAutoRigSidesTest, "EngineWire.Character.AutoRigSides", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAutoRigSidesTest::RunTest(const FString& Parameters)
{
	using namespace McpAutoRig;
	// A biped whose mesh gave no mirror plane, its right arm held 3 cm higher than its left: legs at the hips, shoulders
	// at the chest, an arm below each shoulder and two fingers on each hand. Left is -X.
	FSkeleton K;
	TArray<FVector3d> Joint;
	auto Bone = [&](const TCHAR* Name, int32 Parent, const FVector3d& At)
	{
		FBone B;
		B.Name = FName(Name);
		B.Parent = Parent;
		B.Local = FTransform(Parent == INDEX_NONE ? At : At - Joint[Parent]);
		Joint.Add(At);
		return K.Bones.Add(B);
	};
	const int32 Pelvis = Bone(TEXT("pelvis"), INDEX_NONE, FVector3d(0, 0, 100));
	const int32 Chest = Bone(TEXT("spine_03"), Bone(TEXT("spine_02"), Bone(TEXT("spine_01"), Pelvis, FVector3d(0, 0, 115)), FVector3d(0, 0, 130)), FVector3d(0, 0, 145));
	Bone(TEXT("head"), Bone(TEXT("neck"), Chest, FVector3d(0, 0, 160)), FVector3d(0, 0, 172));
	for (const int32 S : {-1, 1})
	{
		const double X = S, Up = S > 0 ? 3.0 : 0.0;
		const int32 Foot = Bone(TEXT("foot"), Bone(TEXT("calf"), Bone(TEXT("thigh"), Pelvis, FVector3d(10 * X, 0, 95)), FVector3d(10 * X, 2, 52)), FVector3d(10 * X, 0, 10));
		Bone(TEXT("ball"), Foot, FVector3d(10 * X, 12, 2));
		const int32 Clavicle = Bone(TEXT("clavicle"), Chest, FVector3d(5 * X, 0, 150 + Up));
		const int32 Hand = Bone(TEXT("hand"), Bone(TEXT("lowerarm"), Bone(TEXT("upperarm"), Clavicle, FVector3d(18 * X, 0, 150 + Up)), FVector3d(45 * X, 0, 150 + Up)), FVector3d(70 * X, 0, 150 + Up));
		for (const double Y : {2.0, -2.0}) Bone(TEXT("finger_02"), Bone(TEXT("finger_01"), Hand, FVector3d(78 * X, Y, 150 + Up)), FVector3d(84 * X, Y, 150 + Up));
	}
	K.Resolve();
	const TArray<FChain> Chains = ClassifyChains(K, TArray<bool>(), FMirror());
	TMap<FString, int32> Sided;
	for (const FChain& C : Chains)
	{
		const double X = Joint[C.Bones[0]].X;
		const int32 Expected = C.Kind == TEXT("spine") || C.Kind == TEXT("neck") ? 0 : (X > 0 ? 1 : -1);
		TestEqual(FString::Printf(TEXT("the %s chain at x = %.0f is on side %d"), *C.Kind, X, Expected), C.Side, Expected);
		Sided.FindOrAdd(C.Kind) += C.Side != 0;
	}
	TestEqual(TEXT("both legs have a side"), Sided.FindRef(TEXT("leg")), 2);
	TestEqual(TEXT("both shoulders have a side"), Sided.FindRef(TEXT("shoulder")), 2);
	TestEqual(TEXT("both arms take their shoulder's side"), Sided.FindRef(TEXT("arm")), 2);
	TestEqual(TEXT("all four fingers take their hand's side"), Sided.FindRef(TEXT("finger")), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAutoRigMirrorCapsTest, "EngineWire.Character.AutoRigMirrorCaps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAutoRigMirrorCapsTest::RunTest(const FString& Parameters)
{
	using namespace McpAutoRig;
	FMirror Mirror;
	Mirror.Axis = 0;
	Mirror.Plane = 0.0;
	const double Eps = 1e-9;
	auto Near = [this](const TCHAR* What, const FVector3d& Got, const FVector3d& Want) { TestTrue(FString::Printf(TEXT("%s: (%.4f, %.4f, %.4f)"), What, Got.X, Got.Y, Got.Z), Got.Equals(Want, 1e-6)); };
	// A pair 0.5 cm off mirror images (-11 and 10.5), each capped at 0.25 cm: fitted to -10.75 and 10.5, the only
	// placement keeping both caps is -10.75 and 10.75, exact images (capping each after averaging gave -10.75 and 10.5).
	const TArray<FVector3d> From = {FVector3d(-11, 0, 0), FVector3d(10.5, 0, 0), FVector3d(0.2, 3, 0)};
	TArray<FVector3d> Out = From;
	const TArray<FVector3d> Fit = {FVector3d(-10.75, 0, 0), FVector3d(10.5, 0, 0), FVector3d(0.2, 3.5, 0)};
	TestTrue(TEXT("the pair can be mirrored within its caps"), PlaceMirrorPair(Mirror, 0, 1, From, {0.25, 0.25, 0.3}, Fit, Eps, Out));
	Near(TEXT("the left joint at its cap"), Out[0], FVector3d(-10.75, 0, 0));
	Near(TEXT("the right joint its exact image"), Out[1], FVector3d(10.75, 0, 0));
	TestTrue(TEXT("each within its cap"), FVector3d::Dist(Out[0], From[0]) <= 0.25 + 1e-9 && FVector3d::Dist(Out[1], From[1]) <= 0.25 + 1e-9);
	// Farther apart than the caps allow: refused, nothing moved.
	TArray<FVector3d> Kept = From;
	TestFalse(TEXT("a pair 0.6 cm off images under two 0.25 caps cannot be mirrored"),
		PlaceMirrorPair(Mirror, 0, 1, {FVector3d(-11, 0, 0), FVector3d(10.4, 0, 0), From[2]}, {0.25, 0.25, 0.3}, Fit, Eps, Kept));
	TestTrue(TEXT("and is left as it was"), Kept == From);
	// A bone 0.2 cm off the plane under a 0.3 cap: onto the plane, along it no farther than the rest of its cap.
	TestTrue(TEXT("a bone on the plane is placed"), PlaceMirrorPair(Mirror, 2, 2, From, {0.25, 0.25, 0.3}, Fit, Eps, Out));
	Near(TEXT("onto the plane, sqrt(0.3^2 - 0.2^2) along it"), Out[2], FVector3d(0, 3 + FMath::Sqrt(0.05), 0));
	// Both bounds binding: the nearest point of the circle where the spheres cross.
	FVector3d P;
	TestTrue(TEXT("two unit balls 1.5 apart meet"), NearestInLens(FVector3d(0.75, 5, 0), FVector3d::ZeroVector, 1.0, FVector3d(1.5, 0, 0), 1.0, Eps, P));
	Near(TEXT("on their circle, nearest the point"), P, FVector3d(0.75, FMath::Sqrt(1.0 - 0.5625), 0));
	TestFalse(TEXT("two unit balls 2.1 apart do not"), NearestInLens(FVector3d::ZeroVector, FVector3d::ZeroVector, 1.0, FVector3d(2.1, 0, 0), 1.0, Eps, P));
	// Two joints on one side whose nearest image is the same joint (0 and 1 both nearest 2, 2 nearest 0): 0 and 2 are the
	// pair, placed as images; 1 has no mirror of its own, stays where it was and is named, and no pair moves it.
	Mirror.Bone = {2, 2, 0};
	const TArray<FVector3d> Three = {FVector3d(-10, 0, 0), FVector3d(-10.3, 0.2, 0), FVector3d(10.1, 0, 0)};
	TArray<FVector3d> Joints = {FVector3d(-10.05, 0, 0), FVector3d(-10.5, 0.5, 0), FVector3d(10.1, 0, 0)};
	TArray<double> Caps = {0.5, 0.5, 0.5};
	TArray<bool> bPaired = {false, false, false};
	TArray<int32> Unmirrored;
	MirrorJoints(Mirror, [](int32) { return true; }, {true, true, true}, Three, Eps, Caps, Joints, bPaired, Unmirrored);
	Near(TEXT("the pair's left joint at the average of the two fits"), Joints[0], FVector3d(-10.075, 0, 0));
	Near(TEXT("its pair the exact image"), Joints[2], FVector3d(10.075, 0, 0));
	Near(TEXT("the joint without a mirror of its own where it was"), Joints[1], Three[1]);
	TestTrue(TEXT("and named alone in unmirrored"), Unmirrored == TArray<int32>{1});
	TestTrue(TEXT("each marked, so no later cap moves it"), bPaired[0] && bPaired[1] && bPaired[2]);
	return true;
}
#endif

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
#endif

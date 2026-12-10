// Copyright (c) 2025 EngineWire Contributors
//
// The auto-rig's anatomy: each classified chain's bones named by class (pelvis, thigh, shank, foot ...), the body's frame, and
// each class's anatomical joint range and flexion frame.

#include "Rig/McpAutoRig.h"

namespace McpAutoRig
{
bool ClassifyAnatomy(const FSurface& Surface, const FSkeleton& Skeleton, FAnatomy& Out, FString& OutError)
{
	const int32 NB = Skeleton.Bones.Num();
	McpSpatial::FWindingNumber Winding;
	Winding.Build(Surface.Positions, Surface.Triangles);
	Out = FAnatomy();
	for (const FBone& B : Skeleton.Bones) Out.bInside.Add(FMath::Abs(Winding.Query(B.Component.GetLocation())) >= 0.5);
	Out.Mirror = FindMirror(Surface, Skeleton);
	Out.Chains = ClassifyChains(Skeleton, Out.bInside, Out.Mirror);
	if (Out.Chains.Num() == 0 || Out.Chains[0].Kind != TEXT("spine"))
	{
		OutError = TEXT("no spine was found in the skeleton (no bone tree with its root inside the mesh)");
		return false;
	}
	Out.ClassOf.Init(FString(), NB);
	Out.SideOf.Init(0, NB);
	for (const FChain& C : Out.Chains)
	{
		const int32 N = C.Bones.Num();
		for (int32 I = 0; I < N; ++I)
		{
			FString Class;
			if (C.Kind == TEXT("spine")) Class = I == 0 ? TEXT("pelvis") : (I <= (N - 1) / 2 ? TEXT("abdomen") : TEXT("thorax"));
			else if (C.Kind == TEXT("neck")) Class = I == N - 1 ? TEXT("head") : TEXT("neck");
			else if (C.Kind == TEXT("shoulder")) Class = TEXT("clavicle");
			else if (C.Kind == TEXT("arm")) Class = I == 0 ? TEXT("upperarm") : (I == 1 ? TEXT("forearm") : TEXT("hand"));
			else if (C.Kind == TEXT("leg") && C.Parent >= 0 && Out.Chains[C.Parent].Kind == TEXT("spine") && Out.Chains[C.Parent].Bones.Last() == Skeleton.Bones[C.Bones[0]].Parent)
			{
				// A front leg (it hangs from the chest): scapula, humerus, radius, metacarpus, toes; without the
				// scapula when it is four bones or fewer.
				const int32 J = N >= 5 ? I : I + 1;
				Class = J == 0 ? TEXT("clavicle") : (J == 1 ? TEXT("upperarm") : (J == 2 ? TEXT("forearm") : (J == 3 ? TEXT("hand") : TEXT("toe"))));
			}
			else if (C.Kind == TEXT("leg")) Class = I == 0 ? TEXT("thigh") : (I == 1 ? TEXT("shank") : (I == 2 ? TEXT("foot") : TEXT("toe")));
			else if (C.Kind == TEXT("finger")) Class = TEXT("finger");
			else Class = TEXT("tail");
			Out.ClassOf[C.Bones[I]] = Class;
			Out.SideOf[C.Bones[I]] = C.Side;
		}
	}
	// Forward, lateral and up: lateral across the mirror plane, forward the way the feet point.
	Out.Up = FVector3d::ZAxisVector;
	Out.Lateral = Out.Mirror.Axis != INDEX_NONE ? FVector3d(Out.Mirror.Axis == 0, Out.Mirror.Axis == 1, Out.Mirror.Axis == 2) : FVector3d::XAxisVector;
	FVector3d Toes = FVector3d::ZeroVector;
	for (const FChain& C : Out.Chains)
	{
		if (C.Kind == TEXT("leg") && C.Bones.Num() >= 3)
		{
			const FVector3d D = Skeleton.Bones[C.Bones.Last()].Component.GetLocation() - Skeleton.Bones[C.Bones[2]].Component.GetLocation();
			Toes += FVector3d(D.X, D.Y, 0.0);
		}
	}
	const FChain& Spine = Out.Chains[0];
	const FVector3d SpineDir = (Skeleton.Bones[Spine.Bones.Last()].Component.GetLocation() - Skeleton.Bones[Spine.Bones[0]].Component.GetLocation()).GetSafeNormal();
	bool bFrontLegs = false;
	for (const FChain& C : Out.Chains) bFrontLegs |= C.Kind == TEXT("leg") && Skeleton.Bones[C.Bones[0]].Parent == Spine.Bones.Last();
	Out.bQuadruped = SpineDir.Z <= 0.5 && bFrontLegs;
	// A four-legged body faces the way its spine runs from the hips to the chest; an upright one the way its toes point.
	if (Out.bQuadruped) Toes = FVector3d(SpineDir.X, SpineDir.Y, 0.0);
	Out.Forward = Toes.SizeSquared() > 1e-6 ? Toes.GetSafeNormal() : (Out.Up ^ Out.Lateral).GetSafeNormal();
	Out.Lateral = (Out.Lateral - (Out.Lateral | Out.Forward) * Out.Forward).GetSafeNormal();
	return true;
}

FRange RangeFor(const FString& Class, bool bQuadruped)
{
	// Anatomical ranges of motion (degrees; flexion positive), after the AAOS normal values, trimmed for a ragdoll.
	FRange R;
	auto Set = [&R](double F0, double F1, double A0, double A1, double T0, double T1, bool bHinge = false)
	{
		R.FlexMin = F0;
		R.FlexMax = F1;
		R.AbductMin = A0;
		R.AbductMax = A1;
		R.TwistMin = T0;
		R.TwistMax = T1;
		R.bHinge = bHinge;
	};
	if (bQuadruped)
	{
		// Canine goniometry (degrees from the standing pose; flexion closes the joint): shoulder 57-165 about a stance of
		// about 115, elbow 36-166 about 145, carpus 32-196 about 190 (trimmed to 90 of flexion), hip 50-162 about 100,
		// stifle 42-162 about 130, tarsus 39-164 about 135.
		if (Class == TEXT("abdomen") || Class == TEXT("thorax")) Set(-15, 25, -15, 15, -10, 10);
		else if (Class == TEXT("neck")) Set(-30, 40, -30, 30, -30, 30);
		else if (Class == TEXT("head")) Set(-20, 30, -20, 20, -20, 20);
		else if (Class == TEXT("clavicle")) Set(-15, 15, -10, 10, -5, 5);
		else if (Class == TEXT("upperarm")) Set(-50, 58, -10, 25, -10, 10);
		else if (Class == TEXT("forearm")) Set(-21, 109, 0, 0, -5, 5, true);
		else if (Class == TEXT("hand")) Set(-6, 90, -10, 10, -5, 5);
		else if (Class == TEXT("thigh")) Set(-62, 50, -10, 30, -15, 15);
		else if (Class == TEXT("shank")) Set(-32, 88, 0, 0, -5, 5, true);
		else if (Class == TEXT("foot")) Set(-29, 96, 0, 0, -5, 5, true);
		else if (Class == TEXT("toe")) Set(-30, 40, 0, 0, 0, 0, true);
		else Set(-25, 25, -25, 25, -15, 15);
		return R;
	}
	if (Class == TEXT("abdomen") || Class == TEXT("thorax")) Set(-15, 30, -15, 15, -15, 15);
	else if (Class == TEXT("neck")) Set(-30, 40, -25, 25, -40, 40);
	else if (Class == TEXT("head")) Set(-20, 30, -20, 20, -30, 30);
	else if (Class == TEXT("clavicle")) Set(-10, 20, -10, 25, -5, 5);
	else if (Class == TEXT("upperarm")) Set(-40, 120, -30, 90, -60, 60);
	else if (Class == TEXT("forearm")) Set(0, 140, 0, 0, -60, 60, true);
	else if (Class == TEXT("hand")) Set(-60, 60, -20, 30, -10, 10);
	else if (Class == TEXT("finger")) Set(0, 90, 0, 0, 0, 0, true);
	else if (Class == TEXT("thigh")) Set(-20, 110, -30, 40, -35, 35);
	else if (Class == TEXT("shank")) Set(0, 140, 0, 0, -5, 5, true);
	else if (Class == TEXT("foot")) Set(-20, 45, -20, 20, -5, 5);
	else if (Class == TEXT("toe")) Set(-30, 40, 0, 0, 0, 0, true);
	else Set(-25, 25, -25, 25, -15, 15);
	return R;
}

FQuat FlexFrame(const FAnatomy& Anatomy, const FString& Class, const FVector3d& BoneDir)
{
	const FVector3d X = BoneDir.GetSafeNormal();
	FVector3d Flex = Anatomy.Forward;
	if (Anatomy.bQuadruped)
	{
		if (Class == TEXT("shank") || Class == TEXT("upperarm") || Class == TEXT("hand")) Flex = -Anatomy.Forward;
		else if (Class == TEXT("thigh") || Class == TEXT("foot") || Class == TEXT("forearm") || Class == TEXT("clavicle")) Flex = Anatomy.Forward;
		else Flex = -Anatomy.Up; // the spine, neck, head, toes and tails curl down
	}
	else if (Class == TEXT("shank")) Flex = -Anatomy.Forward;
	else if (Class == TEXT("finger")) Flex = -Anatomy.Up;
	else if (Class == TEXT("foot") || Class == TEXT("toe")) Flex = Anatomy.Up;
	FVector3d Z = X ^ (Flex - (Flex | X) * X);
	if (Z.SizeSquared() < 1e-8) Z = X ^ Anatomy.Up;
	if (Z.SizeSquared() < 1e-8) Z = X ^ Anatomy.Lateral;
	Z = Z.GetSafeNormal();
	const FVector3d Y = (Z ^ X).GetSafeNormal();
	return FQuat(FMatrix(FVector(X), FVector(Y), FVector(Z), FVector::ZeroVector));
}
} // namespace McpAutoRig

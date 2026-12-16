// Copyright (c) 2025 EngineWire Contributors
//
// prove_ragdoll reads the physics asset as the proof sees it: each body's shapes as capsules at the reference pose, the
// joints with a hinge's anatomical flexion axis and rest bend carried in its bones' frames, and the body's trunk.

#include "Ragdoll/McpRagdollProof.h"
#include "McpCharJson.h"

#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_SKELETAL_BODY_SETUP_HEADER

namespace McpRagdoll
{
using namespace McpAutoRig;

double SegmentDistance(const FVector3d& P1, const FVector3d& Q1, const FVector3d& P2, const FVector3d& Q2)
{
	// Closest points of two segments (Ericson, Real-Time Collision Detection 5.1.9).
	const FVector3d D1 = Q1 - P1, D2 = Q2 - P2, R = P1 - P2;
	const double A = D1 | D1, E = D2 | D2, F = D2 | R;
	double S = 0.0, T = 0.0;
	if (A <= 1e-12 && E <= 1e-12) return FVector3d::Dist(P1, P2);
	if (A <= 1e-12)
	{
		T = FMath::Clamp(F / E, 0.0, 1.0);
	}
	else
	{
		const double C = D1 | R;
		if (E <= 1e-12)
		{
			S = FMath::Clamp(-C / A, 0.0, 1.0);
		}
		else
		{
			const double B = D1 | D2, Denom = A * E - B * B;
			S = Denom > 1e-12 ? FMath::Clamp((B * F - C * E) / Denom, 0.0, 1.0) : 0.0;
			T = (B * S + F) / E;
			if (T < 0.0)
			{
				T = 0.0;
				S = FMath::Clamp(-C / A, 0.0, 1.0);
			}
			else if (T > 1.0)
			{
				T = 1.0;
				S = FMath::Clamp((B - C) / A, 0.0, 1.0);
			}
		}
	}
	return FVector3d::Dist(P1 + D1 * S, P2 + D2 * T);
}

double CapsuleGap(const FBody& A, const FBody& B)
{
	const FVector3d HA = A.Axis * (0.5 * A.Length), HB = B.Axis * (0.5 * B.Length);
	return SegmentDistance(A.Center - HA, A.Center + HA, B.Center - HB, B.Center + HB) - A.Radius - B.Radius;
}

TArray<FAssetBody> ReadBodies(const UPhysicsAsset& Asset, const FSkeleton& Skeleton)
{
	TArray<FAssetBody> Out;
	for (const USkeletalBodySetup* Setup : Asset.SkeletalBodySetups)
	{
		FAssetBody Body;
		Body.Bone = Setup ? Setup->BoneName : NAME_None;
		Body.BoneIndex = Setup ? Skeleton.Find(Setup->BoneName) : INDEX_NONE;
		if (Setup && Body.BoneIndex != INDEX_NONE)
		{
			const FTransform Bone = Skeleton.Bones[Body.BoneIndex].Component;
			for (const FKSphylElem& E : Setup->AggGeom.SphylElems)
			{
				const FTransform T = E.GetTransform() * Bone;
				const FVector3d Half = T.GetRotation().GetAxisZ() * (0.5 * E.Length);
				Body.Shapes.Add({T.GetLocation() - Half, T.GetLocation() + Half, E.Radius});
			}
			for (const FKSphereElem& E : Setup->AggGeom.SphereElems)
			{
				const FVector3d C = Bone.TransformPosition(E.Center);
				Body.Shapes.Add({C, C, E.Radius});
			}
			for (const FKTaperedCapsuleElem& E : Setup->AggGeom.TaperedCapsuleElems)
			{
				const FTransform T = FTransform(E.Rotation, E.Center) * Bone;
				const FVector3d Half = T.GetRotation().GetAxisZ() * (0.5 * E.Length);
				Body.Shapes.Add({T.GetLocation() - Half, T.GetLocation() + Half, 0.5 * (E.Radius0 + E.Radius1)});
			}
			Body.Unchecked = Setup->AggGeom.BoxElems.Num() + Setup->AggGeom.ConvexElems.Num();
		}
		Out.Add(Body);
	}
	return Out;
}

double BodyGap(const FAssetBody& X, const FAssetBody& Y)
{
	double Best = 1e300;
	for (const FShape& A : X.Shapes)
	{
		for (const FShape& B : Y.Shapes) Best = FMath::Min(Best, SegmentDistance(A.A, A.B, B.A, B.B) - A.Radius - B.Radius);
	}
	return Best;
}

FVector3d SwingTwist(const FQuat& Relative)
{
	FQuat Swing, Twist;
	Relative.ToSwingTwist(FVector::XAxisVector, Swing, Twist);
	const double TwistDeg = FMath::RadiansToDegrees(Twist.GetTwistAngle(FVector::XAxisVector));
	const FQuat S = Swing.W < 0 ? FQuat(-Swing.X, -Swing.Y, -Swing.Z, -Swing.W) : Swing;
	const double S1 = FMath::RadiansToDegrees(2.0 * FMath::Atan2(S.Z, S.W));
	const double S2 = FMath::RadiansToDegrees(2.0 * FMath::Atan2(S.Y, S.W));
	return FVector3d(TwistDeg, S1, S2);
}

double PastLimits(const FConstraintInstance& C, const FQuat& Relative, const TCHAR** OutAxis)
{
	const FVector3d A = SwingTwist(Relative);
	auto Past = [](EAngularConstraintMotion Motion, double Limit, double Angle)
	{
		if (Motion == ACM_Free) return 0.0;
		return FMath::Max(0.0, FMath::Abs(Angle) - (Motion == ACM_Locked ? 0.0 : Limit));
	};
	const double T = Past(C.GetAngularTwistMotion(), C.GetAngularTwistLimit(), A.X);
	const double S1 = Past(C.GetAngularSwing1Motion(), C.GetAngularSwing1Limit(), A.Y);
	const double S2 = Past(C.GetAngularSwing2Motion(), C.GetAngularSwing2Limit(), A.Z);
	if (OutAxis) *OutAxis = T >= S1 && T >= S2 ? TEXT("twist") : (S1 >= S2 ? TEXT("swing1") : TEXT("swing2"));
	return FMath::Max3(T, S1, S2);
}

FProofInput ReadProof(const TSharedPtr<FJsonObject>& Payload)
{
	FProofInput In;
	In.Speed = McpCharJson::Number(Payload, TEXT("hitSpeed"), In.Speed, 0.0, 5000.0);
	In.Seconds = McpCharJson::Number(Payload, TEXT("seconds"), In.Seconds, 0.1, 30.0);
	In.MaxPenetration = McpCharJson::Number(Payload, TEXT("maxPenetration"), In.MaxPenetration, 0.0, 100.0);
	In.MaxEnergyRatio = McpCharJson::Number(Payload, TEXT("maxEnergyRatio"), In.MaxEnergyRatio, 1.0, 1000.0);
	In.MaxDetachment = McpCharJson::Number(Payload, TEXT("maxDetachment"), In.MaxDetachment, 0.0, 100.0);
	In.HingeTolerance = McpCharJson::Number(Payload, TEXT("hingeTolerance"), In.HingeTolerance, 0.0, 90.0);
	In.PositionIterations = static_cast<int32>(McpCharJson::Number(Payload, TEXT("positionIterations"), 0.0, 0.0, 255.0));
	return In;
}

TArray<FJointRead> ReadJoints(const FProofInput& In, const TArray<FAssetBody>& Bodies, TSet<TPair<int32, int32>>& Joined)
{
	const UPhysicsAsset& Asset = *In.Asset;
	TArray<FJointRead> Joints;
	for (const UPhysicsConstraintTemplate* Template : Asset.ConstraintSetup)
	{
		if (!Template) continue;
		const FConstraintInstance& C = Template->DefaultInstance;
		FJointRead J;
		J.Child = Asset.FindBodyIndex(C.ConstraintBone1);
		J.Parent = Asset.FindBodyIndex(C.ConstraintBone2);
		if (J.Child == INDEX_NONE || J.Parent == INDEX_NONE) continue;
		J.Frame1 = C.GetRefFrame(EConstraintFrame::Frame1);
		J.Frame2 = C.GetRefFrame(EConstraintFrame::Frame2);
		J.Instance = &C;
		if (C.IsCollisionDisabled()) Joined.Add({FMath::Min(J.Child, J.Parent), FMath::Max(J.Child, J.Parent)});
		const int32 Bone = Bodies[J.Child].BoneIndex, ParentBone = Bodies[J.Parent].BoneIndex;
		for (int32 K = 0; K < In.Anatomy.Chains.Num() && J.Chain == INDEX_NONE; ++K)
		{
			const int32 At = In.Anatomy.Chains[K].Bones.IndexOfByKey(Bone);
			if (At != INDEX_NONE)
			{
				J.Chain = K;
				J.Along = At;
			}
		}
		const FString Class = Bone != INDEX_NONE && In.Anatomy.ClassOf.IsValidIndex(Bone) ? In.Anatomy.ClassOf[Bone] : FString();
		const FRange Range = RangeFor(Class, In.Anatomy.bQuadruped);
		if (Range.bHinge && Bone != INDEX_NONE && ParentBone != INDEX_NONE && J.Chain != INDEX_NONE)
		{
			// The anatomical flexion axis at rest (FlexFrame's Z for the bone's class along its own direction), held in
			// the parent bone's frame so it turns with the parent.
			const TArray<int32>& Chain = In.Anatomy.Chains[J.Chain].Bones;
			const FVector3d Joint = In.Skeleton.Bones[Bone].Component.GetLocation();
			const FVector3d Dir = J.Along + 1 < Chain.Num() ? In.Skeleton.Bones[Chain[J.Along + 1]].Component.GetLocation() - Joint
				: Joint - In.Skeleton.Bones[ParentBone].Component.GetLocation();
			const FQuat Frame = FlexFrame(In.Anatomy, Class, Dir.GetSafeNormal());
			J.bHinge = true;
			J.ExtensionLimit = Range.FlexMin;
			const FQuat ParentRot = In.Skeleton.Bones[ParentBone].Component.GetRotation();
			const FVector3d ParentDir = (Joint - In.Skeleton.Bones[ParentBone].Component.GetLocation()).GetSafeNormal();
			J.FlexAxisInParent = ParentRot.UnrotateVector(Frame.GetAxisZ());
			J.ChildDirInChild = In.Skeleton.Bones[Bone].Component.GetRotation().UnrotateVector(Dir.GetSafeNormal());
			J.ParentDirInParent = ParentRot.UnrotateVector(ParentDir);
			J.RestBend = FMath::RadiansToDegrees(FMath::Atan2((ParentDir ^ Dir.GetSafeNormal()) | Frame.GetAxisZ(), ParentDir | Dir.GetSafeNormal()));
		}
		Joints.Add(J);
	}
	return Joints;
}

FTrunk ReadTrunk(const FProofInput& In, const TArray<FAssetBody>& Bodies)
{
	FTrunk Out;
	const int32 NB = Bodies.Num();
	Out.Belly = In.Anatomy.bQuadruped ? -In.Anatomy.Up : In.Anatomy.Forward;
	int32 Pelvis = INDEX_NONE;
	for (int32 K = 0; K < NB; ++K)
	{
		const int32 Bone = Bodies[K].BoneIndex;
		const FString Class = Bone != INDEX_NONE && In.Anatomy.ClassOf.IsValidIndex(Bone) ? In.Anatomy.ClassOf[Bone] : FString();
		if (Class == TEXT("pelvis") && Pelvis == INDEX_NONE) Pelvis = K;
		if (Class == TEXT("pelvis") || Class == TEXT("abdomen") || Class == TEXT("thorax")) Out.Trunk.Add(K);
		if (Class == TEXT("hand") || Class == TEXT("forearm") || Class == TEXT("foot") || Class == TEXT("shank") || Class == TEXT("upperarm")) Out.Limbs.Add(K);
	}
	if (Pelvis == INDEX_NONE && Out.Trunk.Num()) Pelvis = Out.Trunk[0];
	Out.Pelvis = Pelvis == INDEX_NONE ? 0 : Pelvis;
	const FQuat PelvisRot = In.Skeleton.Bones[Bodies[Out.Pelvis].BoneIndex == INDEX_NONE ? 0 : Bodies[Out.Pelvis].BoneIndex].Component.GetRotation();
	Out.BellyInPelvis = PelvisRot.UnrotateVector(Out.Belly);
	Out.LateralInPelvis = PelvisRot.UnrotateVector(In.Anatomy.Lateral);
	return Out;
}
} // namespace McpRagdoll

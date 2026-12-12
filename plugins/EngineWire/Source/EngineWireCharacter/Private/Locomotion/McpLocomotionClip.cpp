// Copyright (c) 2025 EngineWire Contributors
//
// The engine side of audit_locomotion: the limbs a mesh stands on, and a clip read at a fixed rate (120 Hz by default) in
// component space with its root motion left on the root bone. The limbs are the anatomy's leg chains (and a four-legged
// body's front legs), each foot two contact points, the ankle and the ball (its toe bone); or the bones the payload names
// in feet; or every bone named foot. A clip whose root travels (10 cm/s or more) or turns (5 degrees/s or more) carries
// its feet through the world itself.

#include "Locomotion/McpLocomotionClip.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Rig/McpAutoRig.h"
#include "Rig/McpAutoRigActions.h"

#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/Skeleton.h"
#include "AnimPose.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "ReferenceSkeleton.h"

namespace McpLocomotion
{
namespace
{
constexpr double RootTravel = 10.0;     // cm/s: a root slower than this stays put
constexpr double RootTurnDegS = 5.0;    // deg/s: nor does a root turning slower

double YawOf(const FQuat& Q, const FVector2D& Forward)
{
	const FVector3d F = Q.RotateVector(FVector3d(Forward.X, Forward.Y, 0.0));
	return FMath::Atan2(F.Y, F.X);
}
} // namespace

double DirectionOf(const FVector2D& V, const FVector2D& Forward)
{
	// Signed from forward, positive to the right: the right is forward turned +90 degrees in yaw. Under 1 cm/s a
	// motion has no direction worth naming.
	if (V.Size() < 1.0) return 0.0;
	const FVector2D Right(-Forward.Y, Forward.X);
	return FMath::RadiansToDegrees(FMath::Atan2(FVector2D::DotProduct(V, Right), FVector2D::DotProduct(V, Forward)));
}

bool FindLimbs(const TSharedPtr<FJsonObject>& Payload, USkeletalMesh* Mesh, FBodyFrame& Out, FString& Why)
{
	Out = FBodyFrame();
	const FReferenceSkeleton* Ref = Mesh ? &Mesh->GetRefSkeleton() : nullptr;
	auto FirstChild = [&](int32 Bone) -> FName
	{
		for (int32 I = Bone + 1; Ref && I < Ref->GetNum(); ++I)
		{
			if (Ref->GetParentIndex(I) == Bone) return Ref->GetBoneName(I);
		}
		return NAME_None;
	};
	// The body's frame and its legs from the anatomy, when the mesh has a skin to read it from.
	if (Mesh)
	{
		TSharedPtr<FJsonObject> P = MakeShared<FJsonObject>();
		P->SetStringField(TEXT("skeletalMeshPath"), Mesh->GetPathName());
		McpAutoRig::FTarget T;
		FString TWhy, TCode;
		McpAutoRig::FAnatomy Anatomy;
		if (McpAutoRig::LoadTarget(P, false, T, TWhy, TCode) && McpAutoRig::ClassifyAnatomy(T.Surface, T.Skeleton, Anatomy, TWhy))
		{
			Out.Forward = FVector2D(Anatomy.Forward.X, Anatomy.Forward.Y).GetSafeNormal();
			if (Out.Forward.IsNearlyZero()) Out.Forward = FVector2D(0.0, 1.0);
			for (const McpAutoRig::FChain& C : Anatomy.Chains)
			{
				if (C.Kind != TEXT("leg") && !(Anatomy.bQuadruped && C.Kind == TEXT("arm"))) continue;
				FLimb L;
				L.Side = C.Side;
				for (int32 K = 0; K < C.Bones.Num(); ++K)
				{
					const FString& Class = Anatomy.ClassOf[C.Bones[K]];
					if (L.Ankle.IsNone() && (Class == TEXT("foot") || (Anatomy.bQuadruped && Class == TEXT("hand")))) L.Ankle = T.Skeleton.Bones[C.Bones[K]].Name;
					else if (!L.Ankle.IsNone() && L.Toe.IsNone() && Class == TEXT("toe")) L.Toe = T.Skeleton.Bones[C.Bones[K]].Name;
				}
				if (L.Ankle.IsNone()) continue;
				L.Name = L.Ankle.ToString();
				Out.Limbs.Add(L);
			}
			Out.From = TEXT("anatomy");
		}
	}
	// Named feet win over the anatomy's.
	const TArray<TSharedPtr<FJsonValue>>* Feet = nullptr;
	if (Payload.IsValid() && Payload->TryGetArrayField(TEXT("feet"), Feet) && Feet && Feet->Num() > 0)
	{
		Out.Limbs.Reset();
		for (const TSharedPtr<FJsonValue>& V : *Feet)
		{
			FLimb L;
			L.Ankle = FName(*V->AsString());
			const int32 Bone = Ref ? Ref->FindBoneIndex(L.Ankle) : INDEX_NONE;
			if (Ref && Bone == INDEX_NONE)
			{
				Why = FString::Printf(TEXT("bone '%s' is not in %s"), *V->AsString(), *Mesh->GetName());
				return false;
			}
			L.Toe = FirstChild(Bone);
			L.Name = L.Ankle.ToString();
			Out.Limbs.Add(L);
		}
		Out.From = TEXT("given");
	}
	if (Out.Limbs.IsEmpty() && Ref)
	{
		for (int32 I = 0; I < Ref->GetNum(); ++I)
		{
			const FString N = Ref->GetBoneName(I).ToString().ToLower();
			if (N.Contains(TEXT("foot")) && !N.Contains(TEXT("ik")))
			{
				FLimb L;
				L.Ankle = Ref->GetBoneName(I);
				L.Toe = FirstChild(I);
				L.Name = L.Ankle.ToString();
				Out.Limbs.Add(L);
			}
		}
		Out.From = TEXT("names");
	}
	if (Payload.IsValid())
	{
		const TArray<TSharedPtr<FJsonValue>>* F = nullptr;
		if (Payload->TryGetArrayField(TEXT("forwardAxis"), F) && F && F->Num() >= 2)
		{
			Out.Forward = FVector2D((*F)[0]->AsNumber(), (*F)[1]->AsNumber()).GetSafeNormal();
		}
	}
	if (Out.Limbs.IsEmpty())
	{
		Why = TEXT("No foot was found: the mesh's anatomy shows no leg and no bone is named foot. Name the ankle bones in feet.");
		return false;
	}
	return true;
}

bool ReadClip(UAnimSequence* Sequence, const FBodyFrame& Body, double Rate, FClip& Out, FString& Why)
{
	Out = FClip();
	Out.Sequence = Sequence;
	Out.Length = Sequence ? Sequence->GetPlayLength() : 0.0;
	if (!Sequence || !Sequence->GetSkeleton() || Out.Length <= 0.0)
	{
		Why = FString::Printf(TEXT("%s has no skeleton or no length to read its motion from"), Sequence ? *Sequence->GetName() : TEXT("The clip"));
		return false;
	}
	Out.bLoop = MCP_SEQUENCE_LOOPS(*Sequence);
	const int32 N = FMath::Max(2, FMath::RoundToInt(Out.Length * Rate) + 1);
	Out.Dt = Out.Length / (N - 1);
	for (int32 L = 0; L < Body.Limbs.Num(); ++L)
	{
		Out.Points.Add(Body.Limbs[L].Ankle);
		Out.PointLimb.Add(L);
		if (!Body.Limbs[L].Toe.IsNone())
		{
			Out.Points.Add(Body.Limbs[L].Toe);
			Out.PointLimb.Add(L);
		}
	}
	const FReferenceSkeleton& Ref = Sequence->GetSkeleton()->GetReferenceSkeleton();
	for (const FName& P : Out.Points)
	{
		if (Ref.FindBoneIndex(P) == INDEX_NONE)
		{
			Why = FString::Printf(TEXT("bone '%s' is not in %s's skeleton"), *P.ToString(), *Sequence->GetName());
			return false;
		}
	}
	const FName Root = Ref.GetBoneName(0);
	Out.Paths.SetNum(Out.Points.Num());
	FAnimPoseEvaluationOptions Options;
	Options.bExtractRootMotion = false; // the root bone keeps its travel
	FAnimPose Pose;
	double LastYaw = 0.0;
	for (int32 I = 0; I < N; ++I)
	{
		UAnimPoseExtensions::GetAnimPoseAtTime(Sequence, FMath::Min(I * Out.Dt, Out.Length), Options, Pose);
		const FTransform RootPose = UAnimPoseExtensions::GetBonePose(Pose, Root, EAnimPoseSpaces::World);
		Out.Root.Add(RootPose.GetLocation());
		const double Yaw = YawOf(RootPose.GetRotation(), Body.Forward);
		if (I > 0) Out.RootTurn += FMath::UnwindRadians(Yaw - LastYaw);
		LastYaw = Yaw;
		for (int32 P = 0; P < Out.Points.Num(); ++P)
		{
			Out.Paths[P].Add(UAnimPoseExtensions::GetBonePose(Pose, Out.Points[P], EAnimPoseSpaces::World).GetLocation());
		}
	}
	const FVector3d Travel = Out.Root.Last() - Out.Root[0];
	Out.bRootMotion = FVector2D(Travel.X, Travel.Y).Size() / Out.Length >= RootTravel || FMath::RadiansToDegrees(FMath::Abs(Out.RootTurn)) / Out.Length >= RootTurnDegS;
	return true;
}
} // namespace McpLocomotion

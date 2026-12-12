// Copyright (c) 2025 EngineWire Contributors
//
// compile_physics_animation's drives: each simulated body's profile read as the spring the solver steps (the
// component's drive scales counted) and as the mode it gives the subtree the body swings (divided by the body's load,
// McpRagdollLoad), that mode held to the Jury bound of the step, and the settling time it promises. The faster mode of
// a light body alone between heavy ones (localHz) is left to Chaos, which solves a drive implicitly as a soft
// constraint and stays stable past the explicit bound.

#include "PhysAnim/McpPhysAnim.h"
#include "Locomotion/McpLocomotion.h"
#include "McpCharJson.h"
#include "Ragdoll/McpRagdoll.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_SKELETAL_BODY_SETUP_HEADER

namespace McpPhysAnim
{
namespace
{
// A spring of stiffness K and damping C (per unit inertia, as an acceleration drive is) as wn and z.
void AsSpring(double K, double C, double& OmegaN, double& Zeta)
{
	OmegaN = FMath::Sqrt(FMath::Max(K, 0.0));
	Zeta = OmegaN > 0.0 ? C / (2.0 * OmegaN) : 0.0;
}

double BoundOmega(double Zeta, double Dt)
{
	return 2.0 * PI * McpLocomotion::JuryBoundHz(Zeta, Dt);
}
} // namespace

TArray<FDrive> ReadDrives(const UPhysicsAsset& Asset, const USkeletalMesh& Mesh, FName Profile, FName Keep, double Dt, double Strength, bool bClamp,
	const TArray<double>& Loads, TArray<FName>& Undriven)
{
	const FReferenceSkeleton& Ref = Mesh.GetRefSkeleton();
	const int32 KeepBone = Ref.FindBoneIndex(Keep);
	const McpRagdoll::FDriveScale Scale = McpRagdoll::EngineDriveScale();
	TArray<FDrive> Out;
	for (int32 K = 0; K < Asset.SkeletalBodySetups.Num(); ++K)
	{
		const USkeletalBodySetup* Setup = Asset.SkeletalBodySetups[K];
		if (!Setup) continue;
		const int32 Bone = Ref.FindBoneIndex(Setup->BoneName);
		if (Bone == INDEX_NONE || Bone == KeepBone || !Ref.BoneIsChildOf(Bone, KeepBone)) continue;
		const FPhysicalAnimationProfile* Found = Setup->FindPhysicalAnimationProfile(Profile);
		if (!Found)
		{
			Undriven.Add(Setup->BoneName);
			continue;
		}
		FDrive D;
		D.Body = K;
		D.Bone = Setup->BoneName;
		D.Data = Found->PhysicalAnimationData;
		D.Data.BodyName = Setup->BoneName;
		// The spring on the body alone, then the mode it gives the subtree it swings: w / sqrt(load), z / sqrt(load).
		D.Load = Loads.IsValidIndex(K) ? FMath::Max(Loads[K], 1.0) : 1.0;
		double LocalZeta = 0.0;
		AsSpring(Strength * D.Data.OrientationStrength * Scale.AngularStiffness, Strength * D.Data.AngularVelocityStrength * Scale.AngularDamping, D.LocalOmega, LocalZeta);
		D.OmegaN = D.LocalOmega / FMath::Sqrt(D.Load);
		D.Zeta = LocalZeta / FMath::Sqrt(D.Load);
		D.Margin = D.OmegaN / BoundOmega(D.Zeta, Dt);
		// A world-space drive also springs the body's position, stepped the same way.
		double LinearW = 0.0, LinearZ = 0.0;
		if (!D.Data.bIsLocalSimulation)
		{
			AsSpring(Strength * D.Data.PositionStrength * Scale.LinearStiffness, Strength * D.Data.VelocityStrength * Scale.LinearDamping, LinearW, LinearZ);
			D.Margin = FMath::Max(D.Margin, LinearW / BoundOmega(LinearZ, Dt));
		}
		D.UsedOmegaN = D.OmegaN;
		if (bClamp && D.Margin > 1.0)
		{
			// Nine tenths of the bound at the drive's own damping ratio, which is kept.
			D.bClamped = true;
			D.UsedOmegaN = FMath::Min(D.OmegaN, 0.9 * BoundOmega(D.Zeta, Dt));
			D.Data.OrientationStrength = D.Load * D.UsedOmegaN * D.UsedOmegaN / (Scale.AngularStiffness * Strength);
			D.Data.AngularVelocityStrength = D.Load * 2.0 * D.Zeta * D.UsedOmegaN / (Scale.AngularDamping * Strength);
			if (!D.Data.bIsLocalSimulation)
			{
				const double W = FMath::Min(LinearW, 0.9 * BoundOmega(LinearZ, Dt));
				D.Data.PositionStrength = W * W / (Scale.LinearStiffness * Strength);
				D.Data.VelocityStrength = 2.0 * LinearZ * W / (Scale.LinearDamping * Strength);
			}
		}
		Out.Add(D);
	}
	return Out;
}

double SettlingTime(double OmegaN, double Zeta, double Dt)
{
	if (OmegaN <= 0.0 || Dt <= 0.0) return TNumericLimits<double>::Max();
	double X = 0.0, V = 1.0, Peak = 0.0, Last = 0.0;
	const int32 Steps = FMath::Clamp(FMath::CeilToInt(40.0 / (FMath::Max(Zeta, 0.05) * OmegaN * Dt)), 16, 200000);
	TArray<double> Track;
	Track.Reserve(Steps);
	for (int32 S = 0; S < Steps; ++S)
	{
		V += Dt * (-OmegaN * OmegaN * X - 2.0 * Zeta * OmegaN * V);
		X += Dt * V;
		if (!FMath::IsFinite(X) || FMath::Abs(X) > 1e12) return TNumericLimits<double>::Max();
		Peak = FMath::Max(Peak, FMath::Abs(X));
		Track.Add(FMath::Abs(X));
	}
	for (int32 S = Track.Num() - 1; S >= 0; --S)
	{
		if (Track[S] > 0.02 * Peak)
		{
			Last = (S + 1) * Dt;
			break;
		}
	}
	return Last;
}

TArray<double> BodyLoads(const USkeletalMeshComponent& Comp, const UPhysicsAsset& Asset)
{
	const FReferenceSkeleton& Ref = MCP_SKELETAL_MESH_ASSET(&Comp)->GetRefSkeleton();
	TArray<McpRagdoll::FMassPoint> Points;
	for (int32 K = 0; K < Comp.Bodies.Num(); ++K)
	{
		McpRagdoll::FMassPoint M;
		const FBodyInstance* B = Comp.Bodies[K];
		const int32 Bone = B && Asset.SkeletalBodySetups.IsValidIndex(K) ? Ref.FindBoneIndex(Asset.SkeletalBodySetups[K]->BoneName) : INDEX_NONE;
		if (Bone != INDEX_NONE)
		{
			for (int32 Up = Ref.GetParentIndex(Bone); Up != INDEX_NONE && M.Parent == INDEX_NONE; Up = Ref.GetParentIndex(Up)) M.Parent = Asset.FindBodyIndex(Ref.GetBoneName(Up));
			const FVector3d I = B->GetBodyInertiaTensor();
			M.Mass = B->GetBodyMass();
			M.Com = B->GetCOMPosition();
			M.MeanInertia = (I.X + I.Y + I.Z) / 3.0;
			M.Joint = B->GetUnrealWorldTransform().GetLocation();
		}
		Points.Add(M);
	}
	return McpRagdoll::SubtreeLoad(Points);
}

// The driven body bone nearest along the trunk to the fraction At of its length from Keep to the highest driven bone.
FName TrunkBone(const FReferenceSkeleton& Ref, const TArray<FTransform>& Pose, FName Keep, const TArray<FDrive>& Drives, double At)
{
	int32 Top = INDEX_NONE;
	for (const FDrive& D : Drives)
	{
		const int32 B = Ref.FindBoneIndex(D.Bone);
		if (B != INDEX_NONE && (Top == INDEX_NONE || Pose[B].GetLocation().Z > Pose[Top].GetLocation().Z)) Top = B;
	}
	if (Top == INDEX_NONE) return NAME_None;
	const int32 KeepBone = Ref.FindBoneIndex(Keep);
	TArray<int32> Path;
	for (int32 B = Top; B != INDEX_NONE && B != KeepBone; B = Ref.GetParentIndex(B)) Path.Insert(B, 0);
	double Length = 0.0;
	TArray<double> Along;
	for (int32 I = 0; I < Path.Num(); ++I)
	{
		const int32 From = I == 0 ? KeepBone : Path[I - 1];
		Length += From != INDEX_NONE ? FVector3d::Dist(Pose[From].GetLocation(), Pose[Path[I]].GetLocation()) : 0.0;
		Along.Add(Length);
	}
	FName Best;
	double Gap = TNumericLimits<double>::Max();
	for (int32 I = 0; I < Path.Num(); ++I)
	{
		const FName Name = Ref.GetBoneName(Path[I]);
		if (!Drives.ContainsByPredicate([Name](const FDrive& D) { return D.Bone == Name; })) continue;
		if (FMath::Abs(Along[I] - At * Length) < Gap)
		{
			Gap = FMath::Abs(Along[I] - At * Length);
			Best = Name;
		}
	}
	return Best;
}

double ModeSettling(double OmegaN, double Zeta, double Dt)
{
	// Past the explicit bound the stepped spring diverges, while Chaos's implicit solve follows the continuous mode:
	// that mode, stepped finely.
	const double T = SettlingTime(OmegaN, Zeta, Dt);
	return T < 1e9 ? T : SettlingTime(OmegaN, Zeta, Dt / 16.0);
}

TArray<TSharedPtr<FJsonValue>> DriveRows(const TArray<FDrive>& Drives, double Dt, const TArray<double>& Deviation, const TArray<double>& ClipPast)
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (int32 I = 0; I < Drives.Num(); ++I)
	{
		const FDrive& D = Drives[I];
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("bone"), D.Bone.ToString());
		Row->SetBoolField(TEXT("local"), D.Data.bIsLocalSimulation != 0);
		Row->SetNumberField(TEXT("hz"), McpCharJson::RoundTo(D.OmegaN / (2.0 * PI), 0.001));
		Row->SetNumberField(TEXT("load"), McpCharJson::RoundTo(D.Load));
		Row->SetNumberField(TEXT("localHz"), McpCharJson::RoundTo(D.LocalOmega / (2.0 * PI), 0.001));
		Row->SetNumberField(TEXT("zeta"), McpCharJson::RoundTo(D.Zeta, 0.001));
		Row->SetNumberField(TEXT("boundHz"), McpCharJson::RoundTo(McpLocomotion::JuryBoundHz(D.Zeta, Dt), 0.001));
		Row->SetNumberField(TEXT("margin"), McpCharJson::RoundTo(D.Margin, 0.001));
		Row->SetBoolField(TEXT("clamped"), D.bClamped);
		Row->SetNumberField(TEXT("usedHz"), McpCharJson::RoundTo(D.UsedOmegaN / (2.0 * PI), 0.001));
		Row->SetNumberField(TEXT("settlingSeconds"), McpCharJson::RoundTo(FMath::Min(ModeSettling(D.UsedOmegaN, D.Zeta, Dt), 1e6), 0.001));
		if (Deviation.IsValidIndex(I)) Row->SetNumberField(TEXT("meanDeviationDeg"), McpCharJson::RoundTo(Deviation[I]));
		if (ClipPast.IsValidIndex(I)) Row->SetNumberField(TEXT("clipPastLimitsDeg"), McpCharJson::RoundTo(ClipPast[I]));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Rows;
}
} // namespace McpPhysAnim

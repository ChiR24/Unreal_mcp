// Copyright (c) 2025 EngineWire Contributors
//
// compile_ragdoll's asset: one sphyl per body (Chaos simulates a tapered capsule as a straight one of mean radius,
// ChaosInterfaceUtils, so the fitted taper is reported, not written), its mass, motion-aware collision detection and
// inertia conditioning on, one joint per body to its parent with its centred cone and twist and mass conditioning on,
// the pairs that touch at rest kept from colliding, and the three physical animation profiles on every body. And the
// get-up table a game picks from a pose snapshot of the settled ragdoll.

#include "Ragdoll/McpRagdollProof.h"
#include "McpCharJson.h"
#include "Rig/McpAutoRigActions.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsEngine/PhysicalAnimationComponent.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_SKELETAL_BODY_SETUP_HEADER
#include "UObject/Package.h"

namespace McpRagdoll
{
using namespace McpAutoRig;

FVector3d WrittenHalves(const FJoint& J)
{
	if (FMath::Max3(J.Swing1, J.Swing2, J.Twist) < 0.5) return FVector3d::ZeroVector;
	return FVector3d(FMath::Max(J.Twist, LockedRangeDeg), FMath::Max(J.Swing1, LockedRangeDeg), FMath::Max(J.Swing2, LockedRangeDeg));
}

UPhysicsAsset* WriteRagdoll(const FTarget& T, const FCompiled& Compiled, const TArray<FJoint>& Joints, const TArray<FProfile>& Profiles, UPackage* Package,
	TArray<TSharedPtr<FJsonValue>>& BodyRows, TArray<TSharedPtr<FJsonValue>>& JointRows)
{
	UPhysicsAsset* Asset = NewObject<UPhysicsAsset>(Package, FName(*FPaths::GetBaseFilename(Package->GetName())), RF_Public | RF_Standalone | RF_Transactional);
	for (int32 K = 0; K < Compiled.Bodies.Num(); ++K)
	{
		const FBody& B = Compiled.Bodies[K];
		const FBone& Bone = T.Skeleton.Bones[B.Bone];
		USkeletalBodySetup* Setup = NewObject<USkeletalBodySetup>(Asset, NAME_None, RF_Transactional);
		Setup->BoneName = Bone.Name;
		Setup->PhysicsType = PhysType_Default;
		FKSphylElem Elem(B.Radius, B.Length);
		Elem.Center = Bone.Component.InverseTransformPosition(B.Center);
		Elem.Rotation = FQuat::FindBetweenNormals(FVector3d::ZAxisVector, Bone.Component.GetRotation().UnrotateVector(B.Axis)).Rotator();
		Setup->AggGeom.SphylElems.Add(Elem);
		Setup->DefaultInstance.SetMassOverride(B.Mass, true);
#if MCP_HAS_BODY_INERTIA_CONDITIONING
		Setup->DefaultInstance.SetInertiaConditioningEnabled(true);
#endif
#if MCP_HAS_BODY_INSTANCE_MACD
		Setup->DefaultInstance.SetUseMACD(true);
#endif
#if MCP_HAS_BODY_ITERATION_OVERRIDE
		// A skeletal mesh component hands every body its own iteration counts, and a body uses them only with this on:
		// the game sets the counts (positionIterations below) on the component that simulates the ragdoll.
		Setup->DefaultInstance.SetOverrideIterationCounts(true);
#endif
		for (const FProfile& P : Profiles)
		{
			Setup->AddPhysicalAnimationProfile(P.Name);
			if (FPhysicalAnimationProfile* Slot = Setup->FindPhysicalAnimationProfile(P.Name))
			{
				FPhysicalAnimationData& D = Slot->PhysicalAnimationData;
				D.BodyName = Bone.Name;
				D.bIsLocalSimulation = P.bLocal;
				// Angular strengths carry the body's subtree (McpRagdollLoad); a world drive's linear ones move the body alone.
				const double Load = Compiled.DriveLoad.IsValidIndex(K) ? Compiled.DriveLoad[K] : 1.0;
				D.OrientationStrength = P.OrientationStrength * Load;
				D.AngularVelocityStrength = P.AngularVelocityStrength * Load;
				D.PositionStrength = P.PositionStrength;
				D.VelocityStrength = P.VelocityStrength;
			}
		}
		Setup->InvalidatePhysicsData();
		Setup->CreatePhysicsMeshes();
		Asset->SkeletalBodySetups.Add(Setup);
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("bone"), Bone.Name.ToString());
		Row->SetStringField(TEXT("class"), B.Class);
		Row->SetStringField(TEXT("parent"), B.ParentBody != INDEX_NONE ? T.Skeleton.Bones[Compiled.Bodies[B.ParentBody].Bone].Name.ToString() : FString());
		Row->SetNumberField(TEXT("mass"), B.Mass);
		Row->SetNumberField(TEXT("driveLoad"), McpCharJson::RoundTo(Compiled.DriveLoad.IsValidIndex(K) ? Compiled.DriveLoad[K] : 1.0));
		Row->SetNumberField(TEXT("radius"), B.Radius);
		Row->SetNumberField(TEXT("fittedRadius"), B.FittedRadius);
		Row->SetNumberField(TEXT("length"), B.Length);
		Row->SetNumberField(TEXT("radius0"), B.Radius0);
		Row->SetNumberField(TEXT("radius1"), B.Radius1);
		Row->SetNumberField(TEXT("samples"), B.Samples);
		BodyRows.Add(MakeShared<FJsonValueObject>(Row));
	}
#if WITH_EDITORONLY_DATA
	for (const FProfile& P : Profiles) Asset->PhysicalAnimationProfiles.AddUnique(P.Name);
#endif
	for (const FJoint& J : Joints)
	{
		const FName Child = T.Skeleton.Bones[Compiled.Bodies[J.Body].Bone].Name;
		const FName Parent = T.Skeleton.Bones[Compiled.Bodies[J.Parent].Bone].Name;
		UPhysicsConstraintTemplate* Template = NewObject<UPhysicsConstraintTemplate>(Asset, NAME_None, RF_Transactional);
		FConstraintInstance& C = Template->DefaultInstance;
		C.JointName = Child;
		C.ConstraintBone1 = Child;
		C.ConstraintBone2 = Parent;
		C.SetRefFrame(EConstraintFrame::Frame1, J.ChildFrame);
		C.SetRefFrame(EConstraintFrame::Frame2, J.ParentFrame);
		C.SetLinearXMotion(LCM_Locked);
		C.SetLinearYMotion(LCM_Locked);
		C.SetLinearZMotion(LCM_Locked);
		// An axis with no range is locked only when all three are. Chaos locks an axis through the matching component
		// of the relative quaternion (PBDJointCachedSolverGaussSeidel InitLockedRotationConstraints), which mixes in
		// the other axes once the frames sit far from zero, as a hinge's do (its rest is the edge of a range centred
		// on the frame): an elbow twisting at rest then swings sideways by tens of degrees under a "locked" swing2.
		// A limit of a degree goes through the swing-twist decomposition the limited axes use, and holds.
		// The halves come from WrittenHalves, which stage 4b judges the clips' keys against.
		const FVector3d Half = WrittenHalves(J);
		const EAngularConstraintMotion Motion = Half.IsZero() ? ACM_Locked : ACM_Limited;
		C.SetAngularSwing1Limit(Motion, static_cast<float>(Half.Y));
		C.SetAngularSwing2Limit(Motion, static_cast<float>(Half.Z));
		C.SetAngularTwistLimit(Motion, static_cast<float>(Half.X));
		// Hard limits: a soft (spring) limit, the engine's default, gives way under a falling body's weight, and a knee or
		// elbow goes on past its extension. Projection (its semi-physical pass) pulls the chain back together after the
		// solve.
		C.ProfileInstance.ConeLimit.bSoftConstraint = false;
		C.ProfileInstance.TwistLimit.bSoftConstraint = false;
		C.ProfileInstance.bEnableProjection = true;
		C.SetDisableCollision(true);
#if MCP_HAS_CONSTRAINT_MASS_CONDITIONING
		C.EnableMassConditioning();
#endif
		// The template saves its default profile over the instance's (PhysicsConstraintTemplate.cpp Serialize), so the
		// profile set here is made its default.
#if WITH_EDITOR
		Template->SetDefaultProfile(C);
#endif
		Asset->ConstraintSetup.Add(Template);
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("child"), Child.ToString());
		Row->SetStringField(TEXT("parent"), Parent.ToString());
		Row->SetNumberField(TEXT("swing1"), C.GetAngularSwing1Motion() == ACM_Locked ? 0.0 : C.GetAngularSwing1Limit());
		Row->SetNumberField(TEXT("swing2"), C.GetAngularSwing2Motion() == ACM_Locked ? 0.0 : C.GetAngularSwing2Limit());
		Row->SetNumberField(TEXT("twist"), C.GetAngularTwistMotion() == ACM_Locked ? 0.0 : C.GetAngularTwistLimit());
		Row->SetBoolField(TEXT("hinge"), J.Range.bHinge);
		Row->SetNumberField(TEXT("flexMin"), J.Range.FlexMin);
		Row->SetNumberField(TEXT("flexMax"), J.Range.FlexMax);
		JointRows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Asset->UpdateBodySetupIndexMap();
	Asset->UpdateBoundsBodiesArray();
	for (const TPair<int32, int32>& Pair : Compiled.NoCollide) Asset->DisableCollision(Pair.Key, Pair.Value);
#if WITH_EDITOR
	Asset->SetPreviewMesh(T.Mesh);
#endif
	FAssetRegistryModule::AssetCreated(Asset);
	return Asset;
}

TSharedPtr<FJsonObject> GetUpTable(const FTarget& T, const FCompiled& Compiled)
{
	int32 Pelvis = 0;
	for (int32 K = 0; K < Compiled.Bodies.Num(); ++K)
	{
		if (Compiled.Bodies[K].Class == TEXT("pelvis"))
		{
			Pelvis = K;
			break;
		}
	}
	const FQuat PelvisRot = T.Skeleton.Bones[Compiled.Bodies[Pelvis].Bone].Component.GetRotation();
	const FVector3d Belly = PelvisRot.UnrotateVector(Compiled.bQuadruped ? -Compiled.Up : Compiled.Forward);
	TSharedPtr<FJsonObject> GetUp = MakeShared<FJsonObject>();
	GetUp->SetStringField(TEXT("bone"), T.Skeleton.Bones[Compiled.Bodies[Pelvis].Bone].Name.ToString());
	GetUp->SetObjectField(TEXT("bellyAxis"), McpCharJson::Vec(Belly));
	TArray<TSharedPtr<FJsonValue>> Rows;
	const TCHAR* Table[4][3] = {
		{TEXT("belly . down > 0.5"), Compiled.bQuadruped ? TEXT("sternal") : TEXT("face_down"), Compiled.bQuadruped ? TEXT("stand from sternal") : TEXT("get up from the front")},
		{TEXT("belly . down < -0.5"), Compiled.bQuadruped ? TEXT("dorsal") : TEXT("face_up"), Compiled.bQuadruped ? TEXT("roll to a side first") : TEXT("get up from the back")},
		{TEXT("otherwise, lateral . down > 0"), Compiled.bQuadruped ? TEXT("lateral_left") : TEXT("left_side"), Compiled.bQuadruped ? TEXT("stand from lateral") : TEXT("roll to the front first")},
		{TEXT("otherwise"), Compiled.bQuadruped ? TEXT("lateral_right") : TEXT("right_side"), Compiled.bQuadruped ? TEXT("stand from lateral") : TEXT("roll to the front first")}};
	for (const auto& Each : Table)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("test"), Each[0]);
		Row->SetStringField(TEXT("lies"), Each[1]);
		Row->SetStringField(TEXT("getUp"), Each[2]);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	GetUp->SetArrayField(TEXT("rows"), Rows);
	return GetUp;
}
} // namespace McpRagdoll

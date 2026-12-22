// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_ragdoll and prove_ragdoll. compile_ragdoll runs the six stages of
// McpRagdoll.h on a skeletal mesh's own skin and skeleton and writes them as a physics asset: one sphyl per body (Chaos
// simulates a tapered capsule as a straight one of mean radius, ChaosInterfaceUtils, so the fitted taper is reported,
// not written), its mass, motion-aware collision detection and inertia conditioning on, one joint per body to its
// parent with its centred cone and twist and mass conditioning on, the pairs that touch at rest kept from colliding,
// and the three physical animation profiles on every body. prove_ragdoll (and compile_ragdoll after writing) puts the
// mesh with its physics asset in a headless preview world (FPreviewScene with its own Chaos scene) on a floor and steps
// it at a fixed 60 Hz through five scenarios: a stand and collapse, a hit from the front, a hit from the side, a fall
// from three metres and a drop onto its front. The rules: bodies that interpenetrate at rest deeper than 0.25 cm while
// they collide, a NaN or a kinetic energy above 3.5 times the energy put in (the fall's potential energy plus the
// hit's), a joint whose two frames come apart more than 2.5 cm, a hinge (knee, elbow, finger) bent more than 5 degrees
// past its anatomical extension, an accordion (two joints in a row of one chain folded more than 10 degrees past their
// limits at the end) and a get-up trap (at the end a limb pinned under the trunk, or a lie the get-up table meets with
// a roll first, a biped on its side or a four-legged body on its back, that a roll of the whole body cannot leave).

#include "Ragdoll/McpRagdollActions.h"
#include "Locomotion/McpLocomotion.h"
#include "Locomotion/McpLocomotionClip.h"
#include "Ragdoll/McpRagdoll.h"
#include "Ragdoll/McpRagdollProof.h"
#include "McpCharJson.h"
#include "Rig/McpAutoRig.h"
#include "Rig/McpAutoRigActions.h"

#include "Animation/AnimSequence.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EditorAssetLibrary.h"
#include "Engine/SkeletalMesh.h"
#include "EngineWireSubsystem.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "UObject/Package.h"

namespace McpRagdoll
{
using namespace McpAutoRig;

bool HandleCompileRagdoll(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FTarget T;
	FString Why, Code;
	if (!LoadTarget(Payload, false, T, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	FString OutputPath;
	Payload->TryGetStringField(TEXT("outputPath"), OutputPath);
	if (OutputPath.IsEmpty())
	{
		const FString MeshPackage = T.Mesh->GetOutermost()->GetName();
		OutputPath = (MeshPackage.StartsWith(TEXT("/Game/")) ? FPaths::GetPath(MeshPackage) : FString(TEXT("/Game/Ragdolls"))) / (T.Mesh->GetName() + TEXT("_Ragdoll"));
	}
	const FString Sanitized = SanitizeProjectRelativePath(OutputPath);
	if (Sanitized.IsEmpty() || !Sanitized.StartsWith(TEXT("/Game/")))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("outputPath %s is not a /Game path"), *OutputPath), TEXT("INVALID_PATH"));
		return true;
	}
	// Stages 1 and 2: the bodies.
	FFitOptions Fit;
	Fit.bFingers = McpCharJson::Flag(Payload, TEXT("fingers"), Fit.bFingers);
	if (bool bToes = false; Payload->TryGetBoolField(TEXT("toes"), bToes)) Fit.Toes = bToes ? 1 : 0;
	Fit.Clearance = McpCharJson::Number(Payload, TEXT("clearance"), Fit.Clearance, 0.0, 10.0);
	Fit.MinWeight = McpCharJson::Number(Payload, TEXT("minWeight"), Fit.MinWeight, 0.0, 1.0);
	FCompiled Compiled;
	if (!FitBodies(T.Surface, T.Skeleton, WeightsOf(T), Fit, Compiled, Why))
	{
		// Bodies found but no skin to fit them to, or no body read from the skeleton at all.
		Self.SendAutomationError(Socket, RequestId, Why, Compiled.Bodies.IsEmpty() ? TEXT("NO_BODY") : TEXT("NO_SKIN"));
		return true;
	}
	if (Compiled.Bodies.IsEmpty())
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No bone of %s was read as a body part"), *T.Mesh->GetName()), TEXT("NO_BODY"));
		return true;
	}
	// Stage 3: masses, over the total asked or the solid's volume at water's density.
	double Volume = 0.0;
	for (const FBody& B : Compiled.Bodies) Volume += B.Volume();
	const double TotalMass = McpCharJson::Number(Payload, TEXT("totalMass"), Volume / 1000.0, 0.1, 1e5);
	const double MaxRatio = McpCharJson::Number(Payload, TEXT("maxMassRatio"), 5.0, 1.0, 100.0);
	AllocateMass(Compiled, TotalMass, MaxRatio);
	// Stages 4 and 5: joints and profiles.
	const double Dt = 1.0 / 60.0;
	TArray<FJoint> Joints = PlanJoints(T.Skeleton, Compiled);
	// Stage 4b: limits widened to admit the clips the ragdoll must play, read at 30 Hz.
	TArray<TSharedPtr<FJsonValue>> ClipLimitRows;
	int32 ClipCount = 0, ClipContacts = 0;
	if (const TArray<TSharedPtr<FJsonValue>>* Paths = nullptr; Payload->TryGetArrayField(TEXT("animationPaths"), Paths))
	{
		TArray<TArray<TArray<FTransform>>> Clips;
		for (const TSharedPtr<FJsonValue>& V : *Paths)
		{
			const FString Path = V.IsValid() ? V->AsString() : FString();
			UAnimSequence* Clip = Cast<UAnimSequence>(McpLoadAsset(SanitizeProjectRelativePath(Path)));
			if (!Clip)
			{
				Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No animation sequence at %s"), *Path), TEXT("ASSET_NOT_FOUND"));
				return true;
			}
			const int32 NK = FMath::Max(2, FMath::RoundToInt(Clip->GetPlayLength() * 30.0) + 1);
			Clips.Add(McpLocomotion::ReadKeys(Clip, T.Mesh->GetRefSkeleton(), NK, Clip->GetPlayLength() / (NK - 1)));
		}
		ClipCount = Clips.Num();
		FitLimitsToClips(T.Skeleton, Compiled, Clips, McpCharJson::Number(Payload, TEXT("clipMargin"), 5.0, 0.0, 45.0), Joints, ClipLimitRows);
		ClipContacts = KeepClipContactsApart(T.Skeleton, Clips, Fit.Clearance, Compiled);
	}
	const TArray<FProfile> Profiles = PlanProfiles(Dt);
	PlanDriveLoads(T.Skeleton, Compiled);
	// The asset.
	FString PackageError, PackageCode;
	UPackage* Package = McpCreatePackageForNewAsset(Sanitized, PackageError, PackageCode);
	if (!Package)
	{
		Self.SendAutomationError(Socket, RequestId, PackageError, PackageCode);
		return true;
	}
	TArray<TSharedPtr<FJsonValue>> BodyRows, JointRows;
	UPhysicsAsset* Asset = WriteRagdoll(T, Compiled, Joints, Profiles, Package, BodyRows, JointRows);
	Package->MarkPackageDirty();
	const bool bSaved = McpCharJson::Flag(Payload, TEXT("save"), true) && McpSafeOperations::McpSafeAssetSave(Asset);
	bool bAssigned = false;
	if (McpCharJson::Flag(Payload, TEXT("assignToMesh"), false) && T.Mesh->GetOutermost()->GetName().StartsWith(TEXT("/Game/")))
	{
		T.Mesh->Modify();
		T.Mesh->SetPhysicsAsset(Asset);
		bAssigned = true;
		if (McpCharJson::Flag(Payload, TEXT("save"), true)) McpSafeOperations::McpSafeAssetSave(T.Mesh);
	}
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("physicsAssetPath"), Asset->GetPathName());
	Result->SetStringField(TEXT("skeletalMeshPath"), T.Mesh->GetPathName());
	Result->SetBoolField(TEXT("quadruped"), Compiled.bQuadruped);
	Result->SetNumberField(TEXT("totalMass"), TotalMass);
	Result->SetArrayField(TEXT("bodies"), BodyRows);
	Result->SetArrayField(TEXT("joints"), JointRows);
	Result->SetNumberField(TEXT("noCollidePairs"), Compiled.NoCollide.Num());
	TArray<TSharedPtr<FJsonValue>> ProfileRows;
	for (const FProfile& P : Profiles)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("name"), P.Name.ToString());
		Row->SetNumberField(TEXT("askedHz"), P.Frequency);
		Row->SetNumberField(TEXT("usedHz"), P.Used);
		Row->SetNumberField(TEXT("damping"), P.Damping);
		Row->SetNumberField(TEXT("orientationStrength"), P.OrientationStrength);
		Row->SetNumberField(TEXT("angularVelocityStrength"), P.AngularVelocityStrength);
		Row->SetNumberField(TEXT("positionStrength"), P.PositionStrength);
		Row->SetNumberField(TEXT("velocityStrength"), P.VelocityStrength);
		ProfileRows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Result->SetArrayField(TEXT("profiles"), ProfileRows);
	Result->SetNumberField(TEXT("clips"), ClipCount);
	Result->SetNumberField(TEXT("clipContactPairs"), ClipContacts);
	Result->SetArrayField(TEXT("clipLimits"), ClipLimitRows);
	{
		const FDriveScale Scale = EngineDriveScale();
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("angularStiffness"), Scale.AngularStiffness);
		Row->SetNumberField(TEXT("angularDamping"), Scale.AngularDamping);
		Row->SetNumberField(TEXT("linearStiffness"), Scale.LinearStiffness);
		Row->SetNumberField(TEXT("linearDamping"), Scale.LinearDamping);
		Result->SetObjectField(TEXT("driveScale"), Row);
	}
	Result->SetNumberField(TEXT("stableBoundHz"), McpLocomotion::JuryBoundHz(1.0, Dt));
	{
		TArray<TPair<int32, int32>> Edges;
		for (int32 K = 0; K < Compiled.Bodies.Num(); ++K)
		{
			if (Compiled.Bodies[K].ParentBody != INDEX_NONE) Edges.Add({K, Compiled.Bodies[K].ParentBody});
		}
		Result->SetNumberField(TEXT("positionIterations"), PositionIterationsFor(TreeDiameter(Compiled.Bodies.Num(), Edges)));
	}
	const double HitSpeed = McpCharJson::Number(Payload, TEXT("hitSpeed"), 300.0, 0.0, 5000.0);
	TArray<TSharedPtr<FJsonValue>> Hits = HitTable(Compiled, HitSpeed);
	for (const TSharedPtr<FJsonValue>& H : Hits)
	{
		const TSharedPtr<FJsonObject>& Row = H->AsObject();
		const int32 K = static_cast<int32>(Row->GetNumberField(TEXT("bodyIndex")));
		Row->SetStringField(TEXT("bone"), T.Skeleton.Bones[Compiled.Bodies[K].Bone].Name.ToString());
	}
	Result->SetArrayField(TEXT("hitTable"), Hits);
	// The get-up table, which a game picks from a pose snapshot of the settled ragdoll.
	Result->SetObjectField(TEXT("getUp"), GetUpTable(T, Compiled));
	TArray<TSharedPtr<FJsonValue>> Notes;
	for (const FString& N : Compiled.Notes) Notes.Add(MakeShared<FJsonValueString>(N));
	Result->SetArrayField(TEXT("notes"), Notes);
	Result->SetBoolField(TEXT("saved"), bSaved);
	Result->SetBoolField(TEXT("assigned"), bAssigned);
	FString Verdict = TEXT("not proved");
	if (McpCharJson::Flag(Payload, TEXT("prove"), true))
	{
		FProofInput In = ReadProof(Payload);
		In.Mesh = T.Mesh;
		In.Asset = Asset;
		In.Skeleton = T.Skeleton;
		if (!ClassifyAnatomy(T.Surface, T.Skeleton, In.Anatomy, Why))
		{
			Self.SendAutomationError(Socket, RequestId, Why, TEXT("NO_BODY"));
			return true;
		}
		TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
		if (!Prove(In, Proof, Why))
		{
			Self.SendAutomationError(Socket, RequestId, Why, TEXT("SIMULATION_FAILED"));
			return true;
		}
		Verdict = Proof->GetStringField(TEXT("verdict"));
		Result->SetObjectField(TEXT("proof"), Proof);
		Result->SetStringField(TEXT("verdict"), Verdict);
	}
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Ragdoll %s: %d bodies, %d joints, %.1f kg; %s"), *Asset->GetName(), Compiled.Bodies.Num(), Joints.Num(), TotalMass, *Verdict), Result);
	return true;
}

bool HandleProveRagdoll(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FTarget T;
	FString Why, Code;
	if (!LoadTarget(Payload, false, T, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	FString AssetPath;
	Payload->TryGetStringField(TEXT("physicsAssetPath"), AssetPath);
	UPhysicsAsset* Asset = AssetPath.IsEmpty() ? T.Mesh->GetPhysicsAsset() : Cast<UPhysicsAsset>(McpLoadAsset(SanitizeProjectRelativePath(AssetPath)));
	if (!Asset)
	{
		Self.SendAutomationError(Socket, RequestId,
			AssetPath.IsEmpty() ? FString::Printf(TEXT("%s has no physics asset: name one with physicsAssetPath"), *T.Mesh->GetName()) : FString::Printf(TEXT("No physics asset at %s"), *AssetPath),
			TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	FProofInput In = ReadProof(Payload);
	In.Mesh = T.Mesh;
	In.Asset = Asset;
	In.Skeleton = T.Skeleton;
	if (!ClassifyAnatomy(T.Surface, T.Skeleton, In.Anatomy, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("NO_BODY"));
		return true;
	}
	TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
	if (!Prove(In, Proof, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("SIMULATION_FAILED"));
		return true;
	}
	Proof->SetStringField(TEXT("physicsAssetPath"), Asset->GetPathName());
	Proof->SetStringField(TEXT("skeletalMeshPath"), T.Mesh->GetPathName());
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Ragdoll proof of %s on %s: %s"), *Asset->GetName(), *T.Mesh->GetName(), *Proof->GetStringField(TEXT("verdict"))), Proof);
	return true;
}
} // namespace McpRagdoll

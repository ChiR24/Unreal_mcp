// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_physics_animation (anim_physics). A clip is played through the engine's
// physical animation component over a physics asset in a headless Chaos scene (McpPhysAnimSim): the kept body (the
// root body by default) and those above it follow the clip, every body below it simulates under its profile's drive,
// each drive held to the Jury bound of the solver's step (McpPhysAnimDrives), and the hits asked for land as impulses.
// The simulated pose is baked key by key into a new sequence, read back, and judged (McpPhysAnimRules).

#include "PhysAnim/McpPhysAnim.h"
#include "Locomotion/McpLocomotionClip.h"
#include "McpCharJson.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetToolsModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_SKELETAL_BODY_SETUP_HEADER
#include "UObject/Package.h"

namespace McpPhysAnim
{
namespace
{
// The step the solver takes when the world is stepped at Dt: the async fixed step, a substep, or Dt itself.
double SolverStep(double Dt)
{
	const UPhysicsSettings* S = UPhysicsSettings::Get();
	if (S->bTickPhysicsAsync && S->AsyncFixedTimeStepSize > 0.f) return S->AsyncFixedTimeStepSize;
	if (S->bSubstepping && S->MaxSubstepDeltaTime > 0.f) return Dt / FMath::Max(1, FMath::CeilToInt(Dt / S->MaxSubstepDeltaTime - 1e-9));
	return Dt;
}
} // namespace

bool HandleCompilePhysicsAnimation(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FBakeInput In;
	FString SourcePath;
	Payload->TryGetStringField(TEXT("animationPath"), SourcePath);
	In.Sequence = Cast<UAnimSequence>(McpLoadAsset(SanitizeProjectRelativePath(SourcePath)));
	if (!In.Sequence || !In.Sequence->GetSkeleton())
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No animation sequence at %s"), *SourcePath), SourcePath.IsEmpty() ? TEXT("MISSING_PARAMETER") : TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	if (FString M; Payload->TryGetStringField(TEXT("skeletalMeshPath"), M) && !M.IsEmpty()) In.Mesh = Cast<USkeletalMesh>(McpLoadAsset(SanitizeProjectRelativePath(M)));
	else In.Mesh = In.Sequence->GetSkeleton()->GetPreviewMesh(true);
	if (!In.Mesh)
	{
		Self.SendAutomationError(Socket, RequestId, TEXT("No skeletal mesh to simulate on: give skeletalMeshPath"), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	if (FString P; Payload->TryGetStringField(TEXT("physicsAssetPath"), P) && !P.IsEmpty()) In.Asset = Cast<UPhysicsAsset>(McpLoadAsset(SanitizeProjectRelativePath(P)));
	else In.Asset = In.Mesh->GetPhysicsAsset();
	if (!In.Asset || In.Asset->SkeletalBodySetups.IsEmpty())
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No physics asset with bodies for %s: give physicsAssetPath (compile_ragdoll writes one)"), *In.Mesh->GetName()), TEXT("NO_PHYSICS_ASSET"));
		return true;
	}
	const FReferenceSkeleton& Ref = In.Mesh->GetRefSkeleton();
	// The kept bone: given, or the root body (the body no other body is above).
	FString KeepName;
	Payload->TryGetStringField(TEXT("keepBone"), KeepName);
	if (KeepName.IsEmpty())
	{
		int32 Best = INDEX_NONE;
		for (const USkeletalBodySetup* S : In.Asset->SkeletalBodySetups)
		{
			const int32 B = S ? Ref.FindBoneIndex(S->BoneName) : INDEX_NONE;
			if (B != INDEX_NONE && (Best == INDEX_NONE || Ref.GetDepthBetweenBones(B, 0) < Ref.GetDepthBetweenBones(Best, 0))) Best = B;
		}
		if (Best != INDEX_NONE) KeepName = Ref.GetBoneName(Best).ToString();
	}
	In.Keep = FName(*KeepName);
	if (Ref.FindBoneIndex(In.Keep) == INDEX_NONE)
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has no bone %s"), *In.Mesh->GetName(), *KeepName), TEXT("BONE_NOT_FOUND"));
		return true;
	}
	const UPhysicsSettings* Settings = UPhysicsSettings::Get();
	const int32 Rate = static_cast<int32>(McpCharJson::Number(Payload, TEXT("rate"), 60.0, 30.0, 240.0));
	In.Dt = 1.0 / Rate;
	if (!Settings->bSubstepping && !Settings->bTickPhysicsAsync && In.Dt > Settings->MaxPhysicsDeltaTime + 1e-6)
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("rate %d steps %.4f s, longer than the project's MaxPhysicsDeltaTime %.4f s: the solver would drop time"), Rate, In.Dt, Settings->MaxPhysicsDeltaTime), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const double SolverDt = SolverStep(In.Dt);
	const FName Profile(*McpCharJson::String(Payload, TEXT("profile"), TEXT("HitReactMedium")));
	TArray<FName> Undriven;
	In.Strength = McpCharJson::Number(Payload, TEXT("strength"), 1.0, 0.0, 1000.0);
	In.Profile = Profile;
	In.SolverDt = SolverDt;
	In.bClamp = McpCharJson::Flag(Payload, TEXT("clamp"), true);
	// The bodies the profile drives, read before the scene (their loads come from the bodies it makes).
	const TArray<FDrive> Driven = ReadDrives(*In.Asset, *In.Mesh, Profile, In.Keep, SolverDt, In.Strength, In.bClamp, {}, Undriven);
	if (Driven.IsEmpty())
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No body of %s below %s has the physical animation profile %s"), *In.Asset->GetName(), *KeepName, *Profile.ToString()), TEXT("PROFILE_NOT_FOUND"));
		return true;
	}
	const double Length = In.Sequence->GetPlayLength();
	In.bWrap = MCP_SEQUENCE_LOOPS(*In.Sequence);
	const double Seconds = McpCharJson::Number(Payload, TEXT("seconds"), Length, In.Dt, In.bWrap ? 60.0 : FMath::Max(Length, In.Dt));
	const int32 NK = FMath::Max(2, FMath::RoundToInt(Seconds * Rate) + 1);
	In.Animated = McpLocomotion::ReadKeys(In.Sequence, Ref, NK, In.Dt, In.bWrap);
	In.bFloor = McpCharJson::Flag(Payload, TEXT("floor"), true);
	In.PositionIterations = static_cast<int32>(McpCharJson::Number(Payload, TEXT("positionIterations"), 0.0, 0.0, 255.0));
	// Hits: given, or one from the front at three tenths of the bake on the trunk at three fifths of its length.
	const TArray<TSharedPtr<FJsonValue>>* HitList = nullptr;
	if (Payload->TryGetArrayField(TEXT("hits"), HitList))
	{
		for (const TSharedPtr<FJsonValue>& V : *HitList)
		{
			const TSharedPtr<FJsonObject>* O = nullptr;
			if (!V.IsValid() || !V->TryGetObject(O)) continue;
			FHit H;
			H.Bone = FName(*McpCharJson::String(*O, TEXT("bone"), TEXT("")));
			H.Speed = McpCharJson::Number(*O, TEXT("speed"), 300.0, 0.0, 5000.0);
			H.Time = McpCharJson::Number(*O, TEXT("time"), 0.3 * Seconds, In.Dt, Seconds);
			const TArray<TSharedPtr<FJsonValue>>* From = nullptr;
			if ((*O)->TryGetArrayField(TEXT("from"), From) && From->Num() == 3) H.From = FVector3d((*From)[0]->AsNumber(), (*From)[1]->AsNumber(), (*From)[2]->AsNumber());
			In.Hits.Add(H);
		}
	}
	else
	{
		FHit H;
		H.Bone = TrunkBone(Ref, In.Animated[0], In.Keep, Driven, 0.6);
		H.Time = 0.3 * Seconds;
		In.Hits.Add(H);
	}
	for (FHit& H : In.Hits)
	{
		H.From = H.From.GetSafeNormal();
		H.Body = In.Asset->FindBodyIndex(H.Bone);
		if (H.Body == INDEX_NONE || H.From.IsNearlyZero())
		{
			Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("A hit needs a bone with a body in %s and a direction it comes from (bone %s)"), *In.Asset->GetName(), *H.Bone.ToString()), TEXT("BONE_NOT_FOUND"));
			return true;
		}
	}
	FString OutputPath = McpCharJson::String(Payload, TEXT("outputPath"), TEXT(""));
	if (OutputPath.IsEmpty())
	{
		const FString Pkg = In.Sequence->GetOutermost()->GetName();
		OutputPath = (Pkg.StartsWith(TEXT("/Game/")) ? FPaths::GetPath(Pkg) : FString(TEXT("/Game/Animation"))) / (In.Sequence->GetName() + TEXT("_Physics"));
	}
	OutputPath = SanitizeProjectRelativePath(OutputPath);
	if (OutputPath.IsEmpty() || !OutputPath.StartsWith(TEXT("/Game/")))
	{
		Self.SendAutomationError(Socket, RequestId, TEXT("outputPath is not a /Game path"), TEXT("INVALID_PATH"));
		return true;
	}
	// A sequence there is replaced; anything else there, or the clip itself, is refused before the simulation runs.
	{
		UObject* Existing = nullptr;
		FString PathError, PathCode;
		if (!McpCheckOwnOutputPath(OutputPath, UAnimSequence::StaticClass(), In.Sequence, Existing, PathError, PathCode))
		{
			Self.SendAutomationError(Socket, RequestId, PathError, PathCode);
			return true;
		}
	}

	FBakeOutput Out, Calm;
	if (!Simulate(In, Out))
	{
		Self.SendAutomationError(Socket, RequestId, Out.Error, Out.Code.IsEmpty() ? TEXT("SIMULATION_FAILED") : *Out.Code);
		return true;
	}
	// The same bake without hits: what the hits did is measured against it.
	if (!In.Hits.IsEmpty())
	{
		FBakeInput Still = In;
		Still.Hits.Reset();
		if (!Simulate(Still, Calm))
		{
			Self.SendAutomationError(Socket, RequestId, Calm.Error, Calm.Code.IsEmpty() ? TEXT("SIMULATION_FAILED") : *Calm.Code);
			return true;
		}
	}
	// The mesh must stand where the clip's first key puts it, or the drives pull toward another pose.
	if (Out.StartMeshDeg > 0.5)
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The preview mesh did not take %s's first key (a bone %.1f degrees off it)"), *In.Sequence->GetName(), Out.StartMeshDeg), TEXT("SIMULATION_FAILED"));
		return true;
	}
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("profile"), Profile.ToString());
	Result->SetStringField(TEXT("keepBone"), KeepName);
	Result->SetNumberField(TEXT("keys"), NK);
	Result->SetNumberField(TEXT("rate"), Rate);
	Result->SetNumberField(TEXT("solverDt"), McpCharJson::RoundTo(SolverDt, 1e-5));
	Result->SetArrayField(TEXT("drives"), DriveRows(Out.Drives, SolverDt, Out.DriveDeviation, Out.ClipPastLimits));
	Result->SetNumberField(TEXT("driven"), Out.Drives.Num());
	TArray<TSharedPtr<FJsonValue>> UndrivenRows;
	for (const FName& N : Out.Undriven) UndrivenRows.Add(MakeShared<FJsonValueString>(N.ToString()));
	Result->SetArrayField(TEXT("undriven"), UndrivenRows);
	double WriteError = 0.0;
	bool bSaved = false;
	if (Out.bNaN)
	{
		Result->SetNumberField(TEXT("nanTime"), McpCharJson::RoundTo(Out.NaNKey * In.Dt, 0.001));
		WriteError = TNumericLimits<double>::Max();
	}
	else
	{
		FString CopyError, CopyCode;
		bool bReplaced = false;
		if (!McpFreeOwnOutputPath(OutputPath, UAnimSequence::StaticClass(), In.Sequence, bReplaced, CopyError, CopyCode))
		{
			Self.SendAutomationError(Socket, RequestId, CopyError, CopyCode);
			return true;
		}
		UAnimSequence* Baked = Cast<UAnimSequence>(McpDuplicateAssetChecked(FPaths::GetBaseFilename(OutputPath), FPaths::GetPath(OutputPath), In.Sequence, CopyError, CopyCode));
		if (!Baked)
		{
			Self.SendAutomationError(Socket, RequestId, CopyError.IsEmpty() ? FString::Printf(TEXT("The sequence %s could not be made"), *OutputPath) : CopyError, CopyCode.IsEmpty() ? FString(TEXT("BUILD_FAILED")) : CopyCode);
			return true;
		}
		McpLocomotion::WriteTracks(Baked, Ref, Rate, Out.Pose, TEXT("Physics animation"));
		// Read back at the keys: the written clip is the simulated pose.
		const TArray<TArray<FTransform>> Back = McpLocomotion::ReadKeys(Baked, Ref, NK, In.Dt);
		for (int32 K = 0; K < NK; ++K)
		{
			for (int32 B = 0; B < Ref.GetNum(); ++B) WriteError = FMath::Max(WriteError, FVector3d::Dist(Back[K][B].GetLocation(), Out.Pose[K][B].GetLocation()));
		}
		if (McpCharJson::Flag(Payload, TEXT("save"), true)) bSaved = McpSafeAssetSave(Baked);
		Result->SetStringField(TEXT("animationPath"), Baked->GetPathName());
		Result->SetNumberField(TEXT("seconds"), McpCharJson::RoundTo(Baked->GetPlayLength(), 0.001));
	}
	Result->SetBoolField(TEXT("saved"), bSaved);
	if (McpCharJson::Flag(Payload, TEXT("trace"), false))
	{
		// Per key: time, the driven bodies' RMS rotation from the clip, the kinetic energy and the clip's.
		TArray<TSharedPtr<FJsonValue>> Trace;
		for (int32 K = 0; K < Out.Deviation.Num(); ++K)
		{
			TArray<TSharedPtr<FJsonValue>> Row = {MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(K * In.Dt, 0.001)), MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(Out.Deviation[K])),
				MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(Out.Energy[K])), MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(Out.AnimatedEnergy[K]))};
			Trace.Add(MakeShared<FJsonValueArray>(Row));
		}
		Result->SetArrayField(TEXT("trace"), Trace);
	}
	Result->SetNumberField(TEXT("startBodyDeg"), McpCharJson::RoundTo(Out.StartBodyDeg, 0.001));
	Result->SetNumberField(TEXT("startBodyCm"), McpCharJson::RoundTo(Out.StartBodyCm, 0.001));
	Result->SetNumberField(TEXT("writeError"), McpCharJson::RoundTo(WriteError, 1e-4));
	FRuleLimits L;
	L.MaxEnergyRatio = McpCharJson::Number(Payload, TEXT("maxEnergyRatio"), L.MaxEnergyRatio, 1.0, 100.0);
	L.HingeTolerance = McpCharJson::Number(Payload, TEXT("limitTolerance"), L.HingeTolerance, 0.0, 90.0);
	L.RecoveryTolerance = McpCharJson::Number(Payload, TEXT("recoveryTolerance"), L.RecoveryTolerance, 0.1, 90.0);
	L.RecoveryFactor = McpCharJson::Number(Payload, TEXT("recoveryFactor"), L.RecoveryFactor, 1.0, 20.0);
	L.MaxTracking = McpCharJson::Number(Payload, TEXT("maxTracking"), 0.0, 0.0, 180.0);
	const bool bPass = Judge(In, Out, Calm, L, WriteError, Result);
	int32 Clamped = 0;
	for (const FDrive& D : Out.Drives) Clamped += D.bClamped ? 1 : 0;
	Result->SetNumberField(TEXT("clamped"), Clamped);
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Physics animation of %s: %d keys, %d drives (%d pulled inside the bound), %d hits; %s"), *In.Sequence->GetName(), NK, Out.Drives.Num(), Clamped, In.Hits.Num(), bPass ? TEXT("pass") : TEXT("fail")),
		Result);
	return true;
}
} // namespace McpPhysAnim

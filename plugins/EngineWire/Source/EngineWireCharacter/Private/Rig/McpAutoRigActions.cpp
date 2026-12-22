// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics solve_skin_weights and audit_skin_weights (fit_skeleton is McpAutoRigFitActions): the
// auto-rigging solvers on a skeletal mesh's source data (McpSkinSource), written back through a rebuild and proved on
// what the mesh then holds.

#include "Rig/McpAutoRigActions.h"
#include "Rig/McpAutoRig.h"
#include "McpCharJson.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/Skeleton/SkinWeights/McpSkeletonSkinWeightSource.h"
#include "EditorAssetLibrary.h"
#include "EngineWireSubsystem.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/PlatformTime.h"

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_SKIN_WEIGHT_PROFILE_HEADER
#include "ReferenceSkeleton.h"

namespace McpAutoRig
{
TArray<FName> NamesOf(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
{
	TArray<FName> Out;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Payload->TryGetArrayField(Field, Values))
	{
		for (const TSharedPtr<FJsonValue>& V : *Values) Out.Add(FName(*V->AsString()));
	}
	return Out;
}

FSweepOptions ReadSweep(const TSharedPtr<FJsonObject>& Payload)
{
	FSweepOptions O;
	O.BendDeg = McpCharJson::Number(Payload, TEXT("bendDeg"), O.BendDeg, 1.0, 170.0);
	O.TwistDeg = McpCharJson::Number(Payload, TEXT("twistDeg"), O.TwistDeg, 0.0, 170.0);
	O.MaxVolumeChange = McpCharJson::Number(Payload, TEXT("maxVolumeChange"), O.MaxVolumeChange, 0.0, 10.0);
	O.MaxFoldShare = McpCharJson::Number(Payload, TEXT("maxFoldShare"), O.MaxFoldShare, 0.0, 1.0);
	O.MaxStretch = McpCharJson::Number(Payload, TEXT("maxStretch"), O.MaxStretch, 1.0, 100.0);
	O.MaxTornShare = McpCharJson::Number(Payload, TEXT("maxTornShare"), O.MaxTornShare, 0.0, 1.0);
	O.MaxNewIntersections = static_cast<int32>(McpCharJson::Number(Payload, TEXT("maxNewIntersections"), O.MaxNewIntersections, 0.0, 1e9));
	O.bSelfIntersections = McpCharJson::Flag(Payload, TEXT("selfIntersections"), O.bSelfIntersections);
	O.Bones = NamesOf(Payload, TEXT("sweepBones"));
	FString Range;
	if (Payload.IsValid() && Payload->TryGetStringField(TEXT("range"), Range)) O.bAnatomical = !Range.Equals(TEXT("uniform"), ESearchCase::IgnoreCase);
	return O;
}

FAuditOptions ReadAudit(const TSharedPtr<FJsonObject>& Payload)
{
	FAuditOptions O;
	O.MaxInfluences = static_cast<int32>(McpCharJson::Number(Payload, TEXT("maxInfluences"), O.MaxInfluences, 1.0, 12.0));
	O.LeakShare = McpCharJson::Number(Payload, TEXT("maxLeakShare"), O.LeakShare, 0.0, 1.0);
	O.SymmetryTolerance = McpCharJson::Number(Payload, TEXT("symmetryTolerance"), O.SymmetryTolerance, 0.0, 1.0);
	O.bSweep = McpCharJson::Flag(Payload, TEXT("sweep"), true);
	O.Sweep = ReadSweep(Payload);
	return O;
}

bool SaveMesh(USkeletalMesh* Mesh, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result)
{
	const bool bSave = McpCharJson::Flag(Payload, TEXT("save"), true);
	const bool bSaved = bSave && McpSafeOperations::McpSafeAssetSave(Mesh);
	Result->SetBoolField(TEXT("saved"), bSaved);
	return bSaved;
}

bool LoadTarget(const TSharedPtr<FJsonObject>& Payload, bool bForWrite, FTarget& Out, FString& Why, FString& Code)
{
	FString Path;
	Payload->TryGetStringField(TEXT("skeletalMeshPath"), Path);
	if (Path.IsEmpty())
	{
		Why = TEXT("skeletalMeshPath is required");
		Code = TEXT("MISSING_PARAMETER");
		return false;
	}
	Out.Mesh = Cast<USkeletalMesh>(McpLoadAsset(SanitizeProjectRelativePath(Path)));
	if (!Out.Mesh)
	{
		Why = FString::Printf(TEXT("No skeletal mesh at %s"), *Path);
		Code = TEXT("ASSET_NOT_FOUND");
		return false;
	}
	if (bForWrite && !Out.Mesh->GetOutermost()->GetName().StartsWith(TEXT("/Game/")))
	{
		Why = FString::Printf(TEXT("%s is not project content: duplicate it into /Game and rig the copy. Nothing was changed."), *Out.Mesh->GetPathName());
		Code = TEXT("ENGINE_CONTENT");
		return false;
	}
	FString Profile;
	Payload->TryGetStringField(TEXT("profile"), Profile);
	if (!McpSkinSource::Read(Out.Mesh, 0, false, Out.Source, Code, Why, Profile.IsEmpty() ? NAME_None : FName(*Profile))) return false;
	Out.Surface.Positions.Reserve(Out.Source.Positions.Num());
	for (const FVector3f& P : Out.Source.Positions) Out.Surface.Positions.Add(FVector3d(P));
	Out.Surface.Triangles = Out.Source.Triangles;
	const FReferenceSkeleton& Ref = Out.Mesh->GetRefSkeleton();
	for (int32 I = 0; I < Ref.GetRawBoneNum(); ++I)
	{
		FBone B;
		B.Name = Ref.GetRawRefBoneInfo()[I].Name;
		B.Parent = Ref.GetRawParentIndex(I);
		B.Local = Ref.GetRawRefBonePose()[I];
		Out.Skeleton.Bones.Add(B);
	}
	Out.Skeleton.Resolve();
	return true;
}

TArray<TArray<FInfluence>> WeightsOf(const FTarget& T)
{
	TArray<TArray<FInfluence>> Out;
	Out.SetNum(T.Source.Weights.Num());
	for (int32 V = 0; V < T.Source.Weights.Num(); ++V)
	{
		for (const McpSkinSource::FInfluence& I : T.Source.Weights[V])
		{
			const int32 B = T.Skeleton.Find(I.Bone);
			if (B != INDEX_NONE && I.Weight > 0.0f) Out[V].Add({B, I.Weight});
		}
	}
	return Out;
}

bool HandleSolveSkinWeights(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FTarget T;
	FString Why, Code;
	if (!LoadTarget(Payload, true, T, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	FWeightOptions O;
	O.Resolution = static_cast<int32>(McpCharJson::Number(Payload, TEXT("resolution"), O.Resolution, 16.0, 160.0));
	O.MaxInfluences = static_cast<int32>(McpCharJson::Number(Payload, TEXT("maxInfluences"), O.MaxInfluences, 1.0, 8.0));
	O.MinWeight = McpCharJson::Number(Payload, TEXT("minWeight"), O.MinWeight, 0.0, 0.5);
	O.MaxIterations = static_cast<int32>(McpCharJson::Number(Payload, TEXT("maxIterations"), O.MaxIterations, 1.0, 5000.0));
	O.bSymmetric = McpCharJson::Flag(Payload, TEXT("symmetric"), true);
	O.Bones = NamesOf(Payload, TEXT("bones"));
	O.Exclude = NamesOf(Payload, TEXT("excludeBones"));
	for (const FName& B : O.Bones)
	{
		if (T.Skeleton.Find(B) == INDEX_NONE)
		{
			Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("bones: %s has no bone %s"), *T.Mesh->GetPathName(), *B.ToString()), TEXT("BONE_NOT_FOUND"));
			return true;
		}
	}
	const bool bDryRun = McpCharJson::Flag(Payload, TEXT("dryRun"), false);
	// The write rebuilds LOD 0 from its source data, which deletes the morph targets only its render data holds. They are
	// asked about before the solve, as every other source-data writer asks, so a refusal costs no solve.
	TArray<TSharedPtr<FJsonValue>> Dropped;
	if (!bDryRun)
	{
		McpSkinSource::FSourceMesh WithMorphs;
		if (!McpSkinSource::Read(T.Mesh, 0, true, WithMorphs, Code, Why))
		{
			Self.SendAutomationError(Socket, RequestId, Why, Code);
			return true;
		}
		if (!McpSkinSource::CheckRenderOnlyMorphs(T.Mesh, WithMorphs, McpCharJson::Flag(Payload, TEXT("dropRenderOnlyMorphs"), false), Dropped, Why))
		{
			Self.SendAutomationError(Socket, RequestId, Why, TEXT("RENDER_ONLY_MORPHS"));
			return true;
		}
	}
	const double Start = FPlatformTime::Seconds();
	FWeightResult R;
	if (!SolveWeights(T.Surface, T.Skeleton, O, R, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("skeletalMeshPath"), T.Mesh->GetPathName());
	Result->SetNumberField(TEXT("vertices"), T.Surface.Positions.Num());
	Result->SetNumberField(TEXT("cells"), R.Unknowns + R.ConstrainedCells);
	Result->SetNumberField(TEXT("freeCells"), R.Unknowns);
	Result->SetNumberField(TEXT("handleCells"), R.ConstrainedCells);
	Result->SetNumberField(TEXT("droppedCells"), R.DroppedCells);
	Result->SetNumberField(TEXT("unreachedVertices"), R.Unreached);
	Result->SetNumberField(TEXT("maxBoundViolation"), R.MaxBoundViolation);
	Result->SetNumberField(TEXT("admmIterations"), R.MaxIterationsUsed);
	Result->SetNumberField(TEXT("admmResidual"), R.MaxResidual);
	Result->SetNumberField(TEXT("factorSeconds"), R.FactorSeconds);
	Result->SetNumberField(TEXT("solveSeconds"), R.SolveSeconds);
	if (R.Mirror.Axis != INDEX_NONE)
	{
		Result->SetStringField(TEXT("mirrorAxis"), R.Mirror.Axis == 0 ? TEXT("x") : (R.Mirror.Axis == 1 ? TEXT("y") : TEXT("z")));
		Result->SetNumberField(TEXT("mirrorMatched"), R.Mirror.Matched);
		Result->SetNumberField(TEXT("symmetryError"), R.SymmetryError);
	}
	TArray<TSharedPtr<FJsonValue>> Handles;
	for (int32 B : R.Handles) Handles.Add(MakeShared<FJsonValueString>(T.Skeleton.Bones[B].Name.ToString()));
	Result->SetArrayField(TEXT("handles"), Handles);
	TArray<TArray<FInfluence>> Proved = R.Vertices;
	bool bUnsaved = false;
	if (!bDryRun)
	{
		McpSkinSource::FSourceMesh Write = T.Source;
		for (int32 V = 0; V < Write.Weights.Num(); ++V)
		{
			Write.Weights[V].Reset();
			for (const FInfluence& I : R.Vertices[V]) Write.Weights[V].Add({T.Skeleton.Bones[I.Bone].Name, I.Weight});
		}
		FString Profile;
		Payload->TryGetStringField(TEXT("profile"), Profile);
		if (!McpSkinSource::Write(T.Mesh, 0, Write, true, {}, Why, Profile.IsEmpty() ? NAME_None : FName(*Profile)))
		{
			Self.SendAutomationError(Socket, RequestId, Why, TEXT("WRITE_FAILED"));
			return true;
		}
		Result->SetArrayField(TEXT("morphTargetsDropped"), Dropped);
		// Proved on what the mesh now holds (quantized and capped by its own build).
		FTarget Back;
		if (!LoadTarget(Payload, false, Back, Why, Code))
		{
			Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("the weights were written but could not be read back: %s"), *Why), TEXT("READ_BACK_FAILED"));
			return true;
		}
		Proved = WeightsOf(Back);
		bUnsaved = !SaveMesh(T.Mesh, Payload, Result) && McpCharJson::Flag(Payload, TEXT("save"), true);
	}
	Result->SetBoolField(TEXT("written"), !bDryRun);
	if (McpCharJson::Flag(Payload, TEXT("audit"), true))
	{
		FAuditOptions A = ReadAudit(Payload);
		A.MaxInfluences = FMath::Max(A.MaxInfluences, O.MaxInfluences);
		// Against the skin the mesh had: a solve replacing a working skin must deform no worse than it did.
		const TArray<TArray<FInfluence>> Previous = WeightsOf(T);
		bool bHadSkin = false;
		for (const TArray<FInfluence>& W : Previous) bHadSkin |= W.Num() > 0;
		if (bHadSkin && McpCharJson::Flag(Payload, TEXT("againstPrevious"), true)) A.Sweep.Reference = &Previous;
		const TSharedPtr<FJsonObject> Proof = AuditSkin(T.Surface, T.Skeleton, Proved, A);
		Result->SetObjectField(TEXT("proof"), Proof);
		Result->SetStringField(TEXT("verdict"), Proof->GetStringField(TEXT("verdict")));
	}
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	if (bUnsaved)
	{
		// A save the caller asked for that fails fails the solve, with its proof.
		Self.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Bounded biharmonic weights for %d bones were written to %s, but it could not be saved. The weights stay in the editor and the mesh stays modified there."),
			R.Handles.Num(), *T.Mesh->GetPathName()), Result, TEXT("SAVE_FAILED"));
		return true;
	}
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Bounded biharmonic weights for %d bones over %d cells of %s%s"), R.Handles.Num(), R.Unknowns + R.ConstrainedCells, *T.Mesh->GetName(),
			Result->HasField(TEXT("verdict")) ? *FString::Printf(TEXT(": %s"), *Result->GetStringField(TEXT("verdict"))) : TEXT("")),
		Result);
	return true;
}

bool HandleAuditSkinWeights(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FTarget T;
	FString Why, Code;
	if (!LoadTarget(Payload, false, T, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	// A profile the mesh lacks would read as the default weights (a write starts it from them): an audit refuses it.
	FString Profile;
	Payload->TryGetStringField(TEXT("profile"), Profile);
	if (!Profile.IsEmpty() && !T.Mesh->GetSkinWeightProfiles().ContainsByPredicate([&Profile](const FSkinWeightProfileInfo& P) { return P.Name.ToString() == Profile; }))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has no skin weight profile %s"), *T.Mesh->GetName(), *Profile), TEXT("PROFILE_NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FJsonObject> Proof = AuditSkin(T.Surface, T.Skeleton, WeightsOf(T), ReadAudit(Payload));
	Proof->SetStringField(TEXT("skeletalMeshPath"), T.Mesh->GetPathName());
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Skin audit of %s: %s (%d rules broken)"), *T.Mesh->GetName(), *Proof->GetStringField(TEXT("verdict")), static_cast<int32>(Proof->GetNumberField(TEXT("failedRules")))),
		Proof);
	return true;
}
} // namespace McpAutoRig

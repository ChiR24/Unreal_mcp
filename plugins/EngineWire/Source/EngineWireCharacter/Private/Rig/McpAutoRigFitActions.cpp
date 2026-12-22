// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics fit_skeleton: the auto-rig skeleton fit on a skeletal mesh's source data, its joints moved into the
// solid's medial axis and written back through a rebuild in one undo step, the skeleton asset updated to match.

#include "Rig/McpAutoRigActions.h"
#include "Rig/McpAutoRig.h"
#include "McpCharJson.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/Skeleton/SkinWeights/McpSkeletonSkinWeightSource.h"
#include "EditorAssetLibrary.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/PlatformTime.h"

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"

namespace McpAutoRig
{
bool HandleFitSkeleton(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FTarget T;
	FString Why, Code;
	const bool bDryRun = McpCharJson::Flag(Payload, TEXT("dryRun"), false);
	if (!LoadTarget(Payload, !bDryRun, T, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	// The write moves the skeleton's reference pose with the mesh's, so the skeleton is judged as the mesh was, before
	// anything is fitted. Its path is left out of the refusal: the caller named the mesh, not where its skeleton lives.
	USkeleton* Skeleton = McpCharJson::Flag(Payload, TEXT("updateSkeleton"), true) ? T.Mesh->GetSkeleton() : nullptr;
	if (!bDryRun && Skeleton && McpSafeOperations::IsEngineContentPackage(Skeleton->GetOutermost()->GetName()))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The skeleton of %s is engine content, which is never changed: pass updateSkeleton false to fit the mesh alone. Nothing was changed."), *T.Mesh->GetPathName()), TEXT("ENGINE_CONTENT"));
		return true;
	}
	if (!bDryRun && Skeleton && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Skeleton))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The skeleton of %s is outside the paths this caller may change: pass updateSkeleton false to fit the mesh alone. Nothing was changed."), *T.Mesh->GetPathName()), TEXT("PATH_NOT_PERMITTED"));
		return true;
	}
	FFitOptions O;
	O.Resolution = static_cast<int32>(McpCharJson::Number(Payload, TEXT("resolution"), O.Resolution, 16.0, 200.0));
	O.MaxSectionRatio = McpCharJson::Number(Payload, TEXT("maxSectionRatio"), O.MaxSectionRatio, 1.0, 100.0);
	O.MaxMove = McpCharJson::Number(Payload, TEXT("maxMove"), -1.0, -1.0, 1e6);
	O.bSymmetric = McpCharJson::Flag(Payload, TEXT("symmetric"), true);
	O.Only = NamesOf(Payload, TEXT("bones"));
	FFitResult R;
	if (!FitSkeleton(T.Surface, T.Skeleton, O, R, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("NO_SOLID"));
		return true;
	}
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("skeletalMeshPath"), T.Mesh->GetPathName());
	TArray<TSharedPtr<FJsonValue>> Rows;
	int32 Fitted = 0;
	double MaxMoved = 0.0;
	for (int32 I = 0; I < T.Skeleton.Bones.Num(); ++I)
	{
		if (!R.bFitted[I] && R.Moved[I] <= 0.0) continue;
		Fitted += R.bFitted[I];
		MaxMoved = FMath::Max(MaxMoved, R.Moved[I]);
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("bone"), T.Skeleton.Bones[I].Name.ToString());
		Row->SetNumberField(TEXT("moved"), R.Moved[I]);
		Row->SetNumberField(TEXT("radius"), R.Radius[I]);
		TSharedPtr<FJsonObject> At = MakeShared<FJsonObject>();
		At->SetNumberField(TEXT("x"), R.Joints[I].X);
		At->SetNumberField(TEXT("y"), R.Joints[I].Y);
		At->SetNumberField(TEXT("z"), R.Joints[I].Z);
		Row->SetObjectField(TEXT("joint"), At);
		if (R.Section[I].Y > 0.0)
		{
			TSharedPtr<FJsonObject> Sec = MakeShared<FJsonObject>();
			Sec->SetNumberField(TEXT("roundness"), R.Section[I].X);
			Sec->SetNumberField(TEXT("inscribedRadius"), R.Section[I].Y);
			if (R.Section[I].Z > 0.0) Sec->SetNumberField(TEXT("areaOverLimb"), R.Section[I].Z);
			Sec->SetBoolField(TEXT("junction"), R.bJunction[I]);
			Row->SetObjectField(TEXT("section"), Sec);
		}
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Result->SetArrayField(TEXT("bones"), Rows);
	TArray<TSharedPtr<FJsonValue>> Junctions;
	for (int32 I = 0; I < T.Skeleton.Bones.Num(); ++I)
	{
		if (R.bJunction[I]) Junctions.Add(MakeShared<FJsonValueString>(T.Skeleton.Bones[I].Name.ToString()));
	}
	Result->SetArrayField(TEXT("junctions"), Junctions);
	TArray<TSharedPtr<FJsonValue>> Unmirrored;
	for (const int32 I : R.Unmirrored) Unmirrored.Add(MakeShared<FJsonValueString>(T.Skeleton.Bones[I].Name.ToString()));
	Result->SetArrayField(TEXT("unmirrored"), Unmirrored);
	Result->SetNumberField(TEXT("fitted"), Fitted);
	Result->SetNumberField(TEXT("maxMoved"), MaxMoved);
	Result->SetNumberField(TEXT("cells"), R.Cells);
	TArray<FString> Saved, Unsaved;
	if (!bDryRun && MaxMoved > 0.0)
	{
		const TArray<FTransform> Locals = LocalsForJoints(T.Skeleton, R.Joints);
		TArray<UObject*> Edited = {T.Mesh};
		if (Skeleton) Edited.Add(Skeleton);
		{
			// One undo step for the mesh and its skeleton; both are saved after it closes.
			const FMcpAssetEdit Edit(TEXT("Fit Skeleton"), Edited, Result);
			{
				FReferenceSkeletonModifier Modifier(T.Mesh->GetRefSkeleton(), T.Mesh->GetSkeleton());
				for (int32 I = 0; I < Locals.Num(); ++I)
				{
					// Every bone whose local transform changes: a moved joint, and a joint that stays while its parent moves.
					if (!Locals[I].Equals(T.Skeleton.Bones[I].Local, 1e-9)) Modifier.UpdateRefPoseTransform(I, Locals[I]);
				}
			}
			T.Mesh->CalculateInvRefMatrices();
			T.Mesh->PostEditChange();
			if (Skeleton) Skeleton->UpdateReferencePoseFromMesh(T.Mesh);
		}
		Result->SetBoolField(TEXT("skeletonUpdated"), Skeleton != nullptr);
		const bool bSave = McpCharJson::Flag(Payload, TEXT("save"), true);
		const bool bSkeletonSaved = Skeleton && bSave && McpSafeOperations::McpSafeAssetSave(Skeleton);
		Result->SetBoolField(TEXT("skeletonSaved"), bSkeletonSaved);
		const bool bMeshSaved = SaveMesh(T.Mesh, Payload, Result);
		if (bSave)
		{
			(bMeshSaved ? Saved : Unsaved).Add(T.Mesh->GetPathName());
			if (Skeleton) (bSkeletonSaved ? Saved : Unsaved).Add(Skeleton->GetPathName());
		}
		// Read back: where the mesh's joints now are.
		double Worst = 0.0;
		const FReferenceSkeleton& Ref = T.Mesh->GetRefSkeleton();
		FSkeleton Back;
		for (int32 I = 0; I < Ref.GetRawBoneNum(); ++I)
		{
			FBone B;
			B.Name = Ref.GetRawRefBoneInfo()[I].Name;
			B.Parent = Ref.GetRawParentIndex(I);
			B.Local = Ref.GetRawRefBonePose()[I];
			Back.Bones.Add(B);
		}
		Back.Resolve();
		for (int32 I = 0; I < Back.Bones.Num() && I < R.Joints.Num(); ++I) Worst = FMath::Max(Worst, FVector3d::Dist(Back.Bones[I].Component.GetLocation(), R.Joints[I]));
		Result->SetNumberField(TEXT("readBackError"), Worst);
	}
	Result->SetBoolField(TEXT("written"), !bDryRun && MaxMoved > 0.0);
	if (Unsaved.Num())
	{
		// A save the caller asked for that fails fails the fit: a mesh and skeleton saved apart hold different reference poses on disk.
		const FString Apart = Saved.Num() ? FString::Printf(TEXT(", while %s was saved: on disk the two now hold different reference poses"), *FString::Join(Saved, TEXT(" and "))) : FString();
		Self.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%d joints of %s were fitted, but %s could not be saved%s. The fit stays in the editor, one undo step, and the unsaved asset stays modified there."),
			Fitted, *T.Mesh->GetName(), *FString::Join(Unsaved, TEXT(" and ")), *Apart), Result, TEXT("SAVE_FAILED"));
		return true;
	}
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("%d joints of %s fitted to the medial axis (largest move %.2f cm)"), Fitted, *T.Mesh->GetName(), MaxMoved), Result);
	return true;
}
} // namespace McpAutoRig

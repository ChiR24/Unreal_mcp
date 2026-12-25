// Copyright (c) 2025 EngineWire Contributors
//
// compile_foot_lock's bake: the plan, the Full Body IK solve and the clip written from it, proven by the oracle and made
// again while the written clip's own plants reach past a hold. The clip is written into a copy of the source staged in
// the transient package and the solve's IK Rig is made there too; both are moved to their paths only once the clip holds
// the rate, length and keys the solve asked for, so a compile refused on the way leaves what an earlier one wrote.

#include "Locomotion/McpFootPlan.h"

#include "Animation/AnimSequence.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpLocomotion
{
bool BakeFootLock(UAnimSequence* Source, USkeletalMesh* Mesh, const FFootInput& In, const FLegs& Legs, FFootPlan& Plan, const FAuditOptions& Prove, int32 KeyRate,
	int32 Iterations, const FString& RigPath, FFootBake& Out)
{
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	auto Fail = [&Out](const TCHAR* Code)
	{
		Out.Code = Code;
		McpDiscardStaged(Out.Clip);
		McpDiscardStaged(Out.Solved.Rig);
		Out.Clip = nullptr;
		Out.Solved.Rig = nullptr;
		return false;
	};
	Out.Clip = StageSequence(Source);
	if (!Out.Clip)
	{
		Out.Error = FString::Printf(TEXT("A copy of %s to write the foot lock into could not be made"), *Source->GetName());
		return Fail(TEXT("BUILD_FAILED"));
	}
	for (Out.Rounds = 1;; ++Out.Rounds)
	{
		PlanTargets(In, Plan);
		PlanBody(In, Legs, Plan);
		// Only the last round's rig is kept: the one before is dropped as this one is made.
		McpDiscardStaged(Out.Solved.Rig);
		Out.Solved = FSolved();
		if (!SolveFootLock(Mesh, In, Legs, Plan, Iterations, RigPath, Out.Solved))
		{
			Out.Error = Out.Solved.Error;
			return Fail(*Out.Solved.Code);
		}
		WriteTracks(Out.Clip, Ref, KeyRate, Out.Solved.Output, TEXT("Foot lock"));
		if (!CheckWritten(Out.Clip, KeyRate, Out.Solved.Output.Num(), Out.Error)) return Fail(TEXT("FRAME_RATE_REFUSED"));
		// The proof: the oracle over the written clip, carried as the source was, on the ground asked for.
		FClip Written;
		if (!ReadClip(Out.Clip, In.Body, 120.0, Written, Out.Error)) return Fail(TEXT("EMPTY_ANIMATION"));
		Written.bRootMotion = In.bRootMotion;
		Out.After = AuditClip(Written, In.Body, Prove);
		if (Out.After.bPass || Out.Rounds >= 3 || !StretchHolds(In, Plan, Out.After.Contact, Written.Dt)) break;
	}
	// Read back at its keys, the written clip is the solve's pose: the oracle's proof is of what the solve made.
	Out.WriteError = ReadBackError(Out.Clip, Ref, 1.0 / KeyRate, Out.Solved.Output);
	return true;
}

bool PlaceFootLock(FFootBake& Bake, UAnimSequence* Source, const FString& OutputPath, const FString& RigPath, const TSharedPtr<FJsonObject>& Result, FString& OutError,
	FString& OutCode)
{
	UObject* Existing = nullptr;
	bool bReplaced = false;
	// The rig's path is asked again first, so a rig that can no longer be replaced refuses the clip with it.
    bool bReady = Bake.Solved.Rig && McpCheckOwnOutputFree(RigPath, Bake.Solved.Rig->GetClass(), Source, Existing, OutError, OutCode);
    if (!Bake.Solved.Rig) { OutCode = TEXT("BUILD_FAILED"); OutError = TEXT("No staged rig to publish."); }
    if (bReady && (RigPath.Equals(OutputPath, ESearchCase::IgnoreCase) || (Existing && Existing->GetOutermost()->IsDirty()))) {
        bReady = false;
        OutCode = TEXT("REPLACE_FAILED"); OutError = TEXT("Choose distinct output paths and save or move the existing rig first.");
    }
    if (bReady) {
        FMcpOutputFileBefore RigFile;
        bReady = RigFile.Keep(RigPath, Existing != nullptr, OutError);
        if (!bReady) OutCode = TEXT("BACKUP_FAILED");
    }
    if (!bReady || !McpMoveStagedToOutput(Bake.Clip, OutputPath, UAnimSequence::StaticClass(), Source, bReplaced, OutError, OutCode))
	{
		McpDiscardStaged(Bake.Clip);
		McpDiscardStaged(Bake.Solved.Rig);
		return false;
	}
	bool bSaved = true;
	Result->SetStringField(TEXT("animationPath"), Bake.Clip->GetPathName());
	Result->SetNumberField(TEXT("seconds"), McpCharJson::RoundTo(Bake.Clip->GetPlayLength(), 0.001));
	Result->SetBoolField(TEXT("replaced"), bReplaced);
	// The rig only once the clip is in place. The editor's own check of what memory holds can still refuse to replace the
	// rig there; the clip is then kept and the reply says why its rig is not beside it.
	FString RigError, RigCode;
	bool bRigReplaced = false;
	if (McpMoveStagedToOutput(Bake.Solved.Rig, RigPath, Bake.Solved.Rig->GetClass(), Source, bRigReplaced, RigError, RigCode))
	{
		Result->SetStringField(TEXT("ikRigPath"), Bake.Solved.Rig->GetPathName());
	}
	else
	{
		McpDiscardStaged(Bake.Solved.Rig);
		bSaved = false;
		Result->SetStringField(TEXT("ikRigError"), RigError);
	}
	Result->SetBoolField(TEXT("ikRigReplaced"), bRigReplaced);
	Result->SetBoolField(TEXT("saved"), bSaved);
    if (!bSaved) { OutCode = TEXT("PARTIAL_FAILURE"); OutError = TEXT("The clip was saved, but not the rig: ") + RigError; }
    return bSaved;
}
} // namespace McpLocomotion

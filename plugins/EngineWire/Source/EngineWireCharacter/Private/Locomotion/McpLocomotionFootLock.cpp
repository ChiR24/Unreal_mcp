// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_foot_lock (procedural FBIK). A clip is read key by key in component space
// and carried through the world as audit_locomotion carries it, on the ground asked for (flat, a slope or stairs). Its
// plants are the oracle's own, so what the oracle later reads as planted is what was held; each plant holds its point
// where it lands, its foot placed whole on a tread (McpFootHolds). Every contact point is driven along a path from the
// holds (McpFootTargets), the pelvis drops for the legs' reach and the trunk banks into a turn (McpFootBody), and the
// engine's Full Body IK solves every key (McpFootSolve). The result is written as a new sequence, which the oracle then
// proves: no planted point faster than 12 cm/s in the world, the points where the holds put them, on their ground, and
// the bank reached.

#include "Locomotion/McpFootPlan.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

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
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Misc/PackageName.h"
#include "McpRigSolvers.h"
#include "UObject/Package.h"

namespace McpLocomotion
{
bool HandleCompileFootLock(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	// The solve is EngineWireFullBodyIK's, loaded only where the IK Rig loads and registering its solver only where the
	// engine has FIKRigProcessor and the FBIK solver struct.
	if (!McpRig::FindSolver<McpRig::IFullBodyIKSolver>())
	{
		Self.SendAutomationError(Socket, RequestId,
			TEXT("compile_foot_lock solves with the IK Rig's Full Body IK (FIKRigProcessor and the FBIK solver struct, UE 5.6 and later, with the IK Rig plugin on); neither is here"),
			TEXT("FBIK_NOT_BUILT"));
		return true;
	}
	FString SourcePath;
	Payload->TryGetStringField(TEXT("animationPath"), SourcePath);
	UAnimSequence* Source = Cast<UAnimSequence>(McpLoadAsset(SanitizeProjectRelativePath(SourcePath)));
	if (!Source || !Source->GetSkeleton())
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No animation sequence at %s"), *SourcePath), SourcePath.IsEmpty() ? TEXT("MISSING_PARAMETER") : TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	USkeletalMesh* Mesh = nullptr;
	if (FString M; Payload->TryGetStringField(TEXT("skeletalMeshPath"), M) && !M.IsEmpty()) Mesh = Cast<USkeletalMesh>(McpLoadAsset(SanitizeProjectRelativePath(M)));
	else Mesh = Source->GetSkeleton()->GetPreviewMesh(true);
	if (!Mesh)
	{
		Self.SendAutomationError(Socket, RequestId, TEXT("No skeletal mesh to solve on: give skeletalMeshPath"), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	FFootInput In;
	FString Why;
	if (!FindLimbs(Payload, Mesh, In.Body, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("NO_FEET"));
		return true;
	}
	FString OutputPath;
	Payload->TryGetStringField(TEXT("outputPath"), OutputPath);
	if (OutputPath.IsEmpty())
	{
		const FString Pkg = Source->GetOutermost()->GetName();
		OutputPath = (Pkg.StartsWith(TEXT("/Game/")) ? FPaths::GetPath(Pkg) : FString(TEXT("/Game/Locomotion"))) / (Source->GetName() + TEXT("_FootLock"));
	}
	OutputPath = SanitizeProjectRelativePath(OutputPath);
	if (OutputPath.IsEmpty() || !OutputPath.StartsWith(TEXT("/Game/")))
	{
		Self.SendAutomationError(Socket, RequestId, TEXT("outputPath is not a /Game path"), TEXT("INVALID_PATH"));
		return true;
	}
	// A sequence there is replaced; anything else there, or the clip itself, is refused before the solve runs.
	{
		UObject* Existing = nullptr;
		FString PathError, PathCode;
		if (!McpCheckOwnOutputPath(OutputPath, UAnimSequence::StaticClass(), Source, Existing, PathError, PathCode))
		{
			Self.SendAutomationError(Socket, RequestId, PathError, PathCode);
			return true;
		}
	}

	// The source at the oracle's 120 Hz, read on its own (flat) ground: its carry, its plants and each point's rest height.
	const FAuditOptions Options = ReadAuditOptions(Payload);
	FClip Fine;
	if (!ReadClip(Source, In.Body, 120.0, Fine, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("EMPTY_ANIMATION"));
		return true;
	}
	FAuditOptions Flat = Options;
	Flat.Ground = FGround();
	const FClipAudit Before = AuditClip(Fine, In.Body, Flat);
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	In.Points = Fine.Points;
	In.PointLimb = Fine.PointLimb;
	for (const FName& N : In.Points) In.PointBone.Add(Ref.FindBoneIndex(N));
	if (In.PointBone.Contains(INDEX_NONE))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("A foot bone of %s is not in %s"), *Source->GetName(), *Mesh->GetName()), TEXT("BONE_NOT_FOUND"));
		return true;
	}
	// Keys at keyRate (default the oracle's 120 Hz): a lock begins and ends between a 30 Hz clip's keys, and the engine
	// interpolates between them, so a coarser bake slides the samples the lock cannot reach.
	In.Length = Source->GetPlayLength();
	const int32 KeyRate = static_cast<int32>(McpCharJson::Number(Payload, TEXT("keyRate"), 120.0, 1.0, 480.0));
	const int32 NK = FMath::Max(2, FMath::RoundToInt(In.Length * KeyRate) + 1);
	In.Dt = In.Length / (NK - 1);
	In.FineDt = Fine.Dt;
	In.Pose = ReadKeys(Source, Ref, NK, In.Dt);
	In.bLoop = MCP_SEQUENCE_LOOPS(*Source);
	In.bRootMotion = Fine.bRootMotion;
	In.Carry = Before.Carry;
	In.Trigger = Options.Trigger;
	In.Contact = Before.Contact;
	In.Seen = Before.World;
	for (const TArray<FVector3d>& Path : Before.World)
	{
		double R = TNumericLimits<double>::Max();
		for (const FVector3d& W : Path) R = FMath::Min(R, W.Z);
		In.Rest.Add(R);
	}
	// The ground asked for, climbing the way the clip travels unless its along was given.
	const FVector3d Travel = Fine.Root.Last() - Fine.Root[0];
	In.Ground = Options.Ground.Toward(In.bRootMotion ? FVector2D(Travel.X, Travel.Y) : In.Carry.Velocity, In.Body.Forward);
	for (int32 K = 0; K < NK; ++K)
	{
		const FVector3d O = CarryOffset(In.Carry, K * In.Dt);
		In.Frames.Key.Add(In.bRootMotion ? FTransform::Identity : FTransform(CarryTurn(In.Carry, K * In.Dt), O + FVector3d(0.0, 0.0, In.Ground.HeightAt(FVector2D(O.X, O.Y)))));
	}
	In.Frames.Cycle = In.bRootMotion ? In.Pose[0][0].Inverse() * In.Pose[NK - 1][0] : FTransform(CarryTurn(In.Carry, In.Length), CarryOffset(In.Carry, In.Length));
	In.BlendIn = McpCharJson::Number(Payload, TEXT("lockBlend"), 0.06, 0.0, 1.0);
	In.BlendOut = McpCharJson::Number(Payload, TEXT("releaseBlend"), 0.12, 0.0, 1.0);
	In.bBank = Payload->HasField(TEXT("bank")) ? Payload->GetBoolField(TEXT("bank")) : true;
	In.MaxBankDeg = McpCharJson::Number(Payload, TEXT("maxBankDeg"), 30.0, 0.0, 60.0);

	const FLegs Legs = FindLegs(Ref, In);
	FFootPlan Plan;
	Plan.Holds = PlaceHolds(In);
	// Plan, solve, write and prove; a hold the written clip's own plants reach past is stretched over them and the clip
	// made again (at most twice more), so the proof finds no planted sample the plan left free.
	FAuditOptions Prove = Options;
	Prove.bVelocity = !In.bRootMotion;
	Prove.Velocity = In.Carry.Velocity;
	Prove.TurnRate = In.Carry.TurnRate;
	Prove.Ground = In.Ground;
	FSolved Solved;
	UAnimSequence* Fixed = nullptr;
	FClipAudit After;
	int32 Rounds = 1;
	for (;; ++Rounds)
	{
		PlanTargets(In, Plan);
		PlanBody(In, Legs, Plan);
		Solved = FSolved();
		if (!SolveFootLock(Mesh, In, Legs, Plan, static_cast<int32>(McpCharJson::Number(Payload, TEXT("ikIterations"), 64.0, 1.0, 1000.0)), OutputPath + TEXT("_IKRig"), Solved))
		{
			Self.SendAutomationError(Socket, RequestId, Solved.Error, Solved.Code);
			return true;
		}
		// The new sequence: a copy of the source with every bone's track rewritten from the solved poses.
		FString CopyError, CopyCode;
		if (!Fixed)
		{
			bool bReplaced = false;
			if (!McpFreeOwnOutputPath(OutputPath, UAnimSequence::StaticClass(), Source, bReplaced, CopyError, CopyCode))
			{
				Self.SendAutomationError(Socket, RequestId, CopyError, CopyCode);
				return true;
			}
			Fixed = Cast<UAnimSequence>(McpDuplicateAssetChecked(FPaths::GetBaseFilename(OutputPath), FPaths::GetPath(OutputPath), Source, CopyError, CopyCode));
		}
		if (!Fixed)
		{
			Self.SendAutomationError(Socket, RequestId, CopyError.IsEmpty() ? FString::Printf(TEXT("The sequence %s could not be made"), *OutputPath) : CopyError, CopyCode.IsEmpty() ? FString(TEXT("BUILD_FAILED")) : CopyCode);
			return true;
		}
		WriteTracks(Fixed, Ref, KeyRate, Solved.Output, TEXT("Foot lock"));
		// The proof: the oracle over the written clip, carried as the source was, on the ground asked for.
		FClip Written;
		if (!ReadClip(Fixed, In.Body, 120.0, Written, Why))
		{
			Self.SendAutomationError(Socket, RequestId, Why, TEXT("EMPTY_ANIMATION"));
			return true;
		}
		Written.bRootMotion = In.bRootMotion;
		After = AuditClip(Written, In.Body, Prove);
		if (After.bPass || Rounds >= 3 || !StretchHolds(In, Plan, After.Contact, Written.Dt)) break;
	}
	const bool bSaved = McpSafeAssetSave(Fixed) && McpSafeAssetSave(Solved.Rig);
	// Planted points on their ground: height over the ground under them against their rest height.
	double GroundError = 0.0;
	for (int32 P = 0; P < In.Points.Num(); ++P)
	{
		for (int32 I = 0; I < After.World[P].Num(); ++I)
		{
			if (!After.Contact[P][I]) continue;
			const FVector3d& X = After.World[P][I];
			GroundError = FMath::Max(GroundError, FMath::Abs(X.Z - In.Ground.HeightAt(FVector2D(X.X, X.Y)) - In.Rest[P]));
		}
	}
	// The bank reached: the trunk's roll in the written clip less the source's, over the clip's second half.
	double Expected = 0.0, Measured = 0.0;
	int32 Counted = 0;
	for (int32 K = NK / 2; K < NK; ++K, ++Counted)
	{
		Expected += Plan.Bank[K];
		Measured += TrunkRollDeg(Solved.Output[K][Legs.Pelvis].GetLocation(), Solved.Output[K][Legs.Top].GetLocation(), In.Body.Forward)
			- TrunkRollDeg(In.Pose[K][Legs.Pelvis].GetLocation(), In.Pose[K][Legs.Top].GetLocation(), In.Body.Forward);
	}
	Expected /= FMath::Max(Counted, 1);
	Measured /= FMath::Max(Counted, 1);
	const double Tolerance = McpCharJson::Number(Payload, TEXT("tolerance"), 1.0, 0.01, 50.0);
	const bool bSkate = After.bPass;
	const bool bReach = Solved.Residual <= Tolerance;
	const bool bGround = GroundError <= 1.5 * Tolerance;
	const bool bBanked = FMath::Abs(Expected) < 1.0 || FMath::Abs(Measured - Expected) <= 2.0;
	const bool bPass = bSkate && bReach && bGround && bBanked;

	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("animationPath"), Fixed->GetPathName());
	Result->SetStringField(TEXT("ikRigPath"), Solved.Rig->GetPathName());
	Result->SetBoolField(TEXT("saved"), bSaved);
	Result->SetStringField(TEXT("solver"), TEXT("IK Rig Full Body IK"));
	Result->SetStringField(TEXT("pelvis"), Ref.GetBoneName(Legs.Pelvis).ToString());
	Result->SetNumberField(TEXT("keys"), NK);
	Result->SetNumberField(TEXT("keyRate"), KeyRate);
	Result->SetNumberField(TEXT("plants"), Plan.Holds.Num());
	int32 Placed = 0;
	for (int32 I = 0; I < Plan.Holds.Num(); ++I) Placed += Plan.Holds[I].Stance == I && !Plan.Holds[I].Shift.IsNearlyZero() ? 1 : 0;
	Result->SetNumberField(TEXT("feetPlaced"), Placed);
	Result->SetNumberField(TEXT("holdsStretched"), Plan.Stretched);
	Result->SetNumberField(TEXT("rounds"), Rounds);
	Result->SetNumberField(TEXT("goals"), Solved.Goals);
	Result->SetNumberField(TEXT("jurybound"), McpCharJson::RoundTo(JuryBoundHz(1.0, In.Dt), 0.1));
	Result->SetObjectField(TEXT("before"), Before.Json);
	Result->SetObjectField(TEXT("after"), After.Json);
	Result->SetNumberField(TEXT("skateBefore"), Before.SkateSamples);
	Result->SetNumberField(TEXT("skateAfter"), After.SkateSamples);
	Result->SetNumberField(TEXT("ikResidual"), McpCharJson::RoundTo(Solved.Residual, 0.001));
	if (Solved.Point != INDEX_NONE)
	{
		Result->SetStringField(TEXT("ikResidualBone"), In.Points[Solved.Point].ToString());
		Result->SetNumberField(TEXT("ikResidualTime"), McpCharJson::RoundTo(Solved.Key * In.Dt, 0.001));
	}
	Result->SetNumberField(TEXT("groundError"), McpCharJson::RoundTo(GroundError, 0.001));
	Result->SetNumberField(TEXT("expectedBankDeg"), McpCharJson::RoundTo(Expected));
	Result->SetNumberField(TEXT("measuredBankDeg"), McpCharJson::RoundTo(Measured));
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	auto Rule = [&](const TCHAR* Name, bool bOk, double Value)
	{
		TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
		R->SetBoolField(TEXT("pass"), bOk);
		R->SetNumberField(TEXT("value"), McpCharJson::RoundTo(Value, 0.001));
		Rules->SetObjectField(Name, R);
	};
	Rule(TEXT("skate"), bSkate, After.SkateSamples);
	Rule(TEXT("reach"), bReach, Solved.Residual);
	Rule(TEXT("ground"), bGround, GroundError);
	Rule(TEXT("bank"), bBanked, Measured - Expected);
	Result->SetObjectField(TEXT("rules"), Rules);
	Result->SetStringField(TEXT("verdict"), bPass ? TEXT("pass") : TEXT("fail"));
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Foot lock %s: %d plants, skate %d -> %d samples, IK residual %.2f cm; %s"), *Fixed->GetName(), Plan.Holds.Num(), Before.SkateSamples, After.SkateSamples, Solved.Residual, bPass ? TEXT("pass") : TEXT("fail")),
		Result);
	return true;
}
} // namespace McpLocomotion

// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigProfile.h"
#include "Rig/McpRigActions.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"

#if MCP_HAS_RIGLOGIC
#include "Commands/DNACalibRemoveJointAnimationCommand.h"
#include "DNA.h"
#include "DNACalibDNAReader.h"
#include "DNAReader.h"
#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPathsResolve.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Rig/McpRigProve.h"
#include "Rig/McpRigVerify.h"
#endif

namespace McpRig
{
#if MCP_HAS_RIGLOGIC
namespace
{
/** Joint groups' rows per LOD and LOD joint lists, as one comparable text. */
FString Signature(const FBehavior& B)
{
	TArray<FString> Parts;
	for (const FGroup& G : B.Groups) Parts.Add(FString::Printf(TEXT("%d/%d/%d"), G.Outputs.Num(), G.Inputs.Num(), G.Lods.Num() ? int32(G.Lods.Last()) : 0));
	for (const TArray<uint16>& L : B.LodJoints) Parts.Add(FString::FromInt(L.Num()));
	return FString::Join(Parts, TEXT(","));
}

int32 Rows(const FBehavior& B, int32 Lod)
{
	int32 N = 0;
	for (const FGroup& G : B.Groups) N += G.Lods.IsValidIndex(Lod) ? G.Lods[Lod] : 0;
	return N;
}

/** Rows per joint over every group. */
TArray<int32> JointRows(const FBehavior& B)
{
	TArray<int32> Out;
	Out.Init(0, B.JointNames.Num());
	for (const FGroup& G : B.Groups)
		for (const uint16 O : G.Outputs)
			if (Out.IsValidIndex(O / AttrsPerJoint)) ++Out[O / AttrsPerJoint];
	return Out;
}
} // namespace

bool HandleCompileRigProfile(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const double Start = FPlatformTime::Seconds();
	FString Code, Why;
	auto Fail = [&](const FString& Message, const FString& ErrorCode)
	{
		Self.SendAutomationError(Socket, RequestId, Message, ErrorCode);
		return true;
	};
	FSource Source;
	if (!ResolveSource(Payload, Source, Code, Why)) return Fail(Why, Code);
	FBehavior Rig;
	if (!ReadBehavior(*Source.Reader, Rig, Why)) return Fail(Why, TEXT("READ_FAILED"));
	FString AssetPath = FString::Printf(TEXT("/Game/MetaHumans/DNA/DNA_%s_Profile"), *Source.Name), FilePath = FString::Printf(TEXT("Saved/EngineWire/DNA/%s_Profile.dna"), *Source.Name);
	Payload->TryGetStringField(TEXT("outputPath"), AssetPath);
	Payload->TryGetStringField(TEXT("dnaFile"), FilePath);
	AssetPath.RemoveFromEnd(TEXT("/"));
	if (AssetPath.Contains(TEXT("."))) AssetPath = AssetPath.Left(AssetPath.Find(TEXT(".")));
	if (!AssetPath.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(AssetPath))
		return Fail(FString::Printf(TEXT("outputPath %s is no package path under /Game"), *AssetPath), TEXT("INVALID_PATH"));
	FString MeshPath;
	Payload->TryGetStringField(TEXT("skeletalMeshPath"), MeshPath);
	if (!MeshPath.IsEmpty() && (!MeshPath.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(MeshPath)))
		return Fail(FString::Printf(TEXT("skeletalMeshPath %s is no package path under /Game"), *MeshPath), TEXT("INVALID_PATH"));
	// The mesh's DNA import also makes a DNA asset of its own beside it (<mesh>_DNA), which would take the output's or
	// the source's place.
	const FString MeshDna = MeshPath + TEXT("_DNA");
	if (!MeshPath.IsEmpty() && (MeshPath.Equals(AssetPath, ESearchCase::IgnoreCase) || MeshDna.Equals(AssetPath, ESearchCase::IgnoreCase) ||
		(Source.Asset && MeshDna.Equals(Source.Asset->GetOutermost()->GetName(), ESearchCase::IgnoreCase))))
		return Fail(FString::Printf(TEXT("skeletalMeshPath %s and its DNA asset %s must be neither outputPath nor the source DNA asset. Nothing was changed."), *MeshPath, *MeshDna), TEXT("INVALID_ARGUMENT"));
	// Every output checked before anything is built: a DNA asset or skeletal mesh there is replaced, the source DNA
	// asset refused (it is never replaced by what is made from it), any other asset there (on disk or only in memory)
	// refused, and so is a DNA asset without DNA data, which a failed write could not put back.
	{
		UObject* Existing = nullptr;
		if (!McpCheckOwnOutputPath(AssetPath, UDNA::StaticClass(), Source.Asset, Existing, Why, Code)) return Fail(Why, Code);
		if (!CanReplaceDnaAsset(AssetPath, Code, Why)) return Fail(Why, Code);
		if (!MeshPath.IsEmpty() && !McpCheckOwnOutputPath(MeshPath, USkeletalMesh::StaticClass(), Source.Asset, Existing, Why, Code)) return Fail(Why, Code);
		if (!MeshPath.IsEmpty() && !CanRebuildMesh(MeshPath, Code, Why)) return Fail(Why, Code);
	}
	FString FileAbs, FileError;
	if (!FilePath.EndsWith(TEXT(".dna")) || !McpResolveProjectFilePath(FilePath, FileAbs, FileError)) return Fail(FileError.IsEmpty() ? FString::Printf(TEXT("dnaFile %s: a .dna path in the project"), *FilePath) : FileError, TEXT("INVALID_PATH"));
	if (SameFileOnDisk(FileAbs, Source.File))
		return Fail(FString::Printf(TEXT("dnaFile %s is the file this compile reads from (by its path or a link to it); give another dnaFile. Nothing was changed."), *FilePath), TEXT("INVALID_ARGUMENT"));
	// Tolerances per LOD, cm: given, or tolerance x lodGrowth^l.
	TArray<double> Tol;
	const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
	if (Payload->TryGetArrayField(TEXT("tolerances"), Given) && Given)
		for (const TSharedPtr<FJsonValue>& V : *Given) Tol.Add(FMath::Max(0.0, V->AsNumber()));
	double Base = 0.01, Growth = 2.0, Samples = 32, Seed = 1;
	Payload->TryGetNumberField(TEXT("tolerance"), Base);
	Payload->TryGetNumberField(TEXT("lodGrowth"), Growth);
	Payload->TryGetNumberField(TEXT("samples"), Samples);
	Payload->TryGetNumberField(TEXT("seed"), Seed);
	for (int32 L = Tol.Num(); L < Rig.LodCount; ++L) Tol.Add(FMath::Max(0.0, Base) * FMath::Pow(FMath::Max(1.0, Growth), L));
	FGeometry Geometry;
	ReadGeometry(*Source.Reader, false, Geometry);
	FEval Before(Source.Reader);
	if (!Before.IsValid()) return Fail(FString::Printf(TEXT("RigLogic could not be built from %s"), *Source.Origin), TEXT("RIGLOGIC_FAILED"));
	// Reach: the farthest neutral joint or vertex of any LOD each joint carries.
	const TArray<double> Reaches = MeasureScale(Rig, Before, Geometry, 0).JointReach;
	const FProfile Profile = Prune(Rig, JointErrors(Rig, Reaches), Tol, Geometry.Skinning);
	// DNACalib: the joints pruned at every LOD lose their animation through DNACalib's own RemoveJointAnimation command
	// on DNACalib's reader. DNACalib has no command that cuts a joint's rows from some LODs only (its commands remove
	// whole joints, whole animation or whole LODs), so the per-LOD prefixes are then written onto DNACalib's result.
	const TArray<int32> RowsBefore = JointRows(Rig);
	TArray<uint16> Dead;
	for (int32 J = 0; J < Rig.JointNames.Num(); ++J)
		if (Profile.KeptTo[J] == INDEX_NONE && RowsBefore[J] > 0) Dead.Add(uint16(J));
	TSharedPtr<FDNACalibDNAReader> Calib = MakeShared<FDNACalibDNAReader>(Source.Reader.Get());
	if (Dead.Num())
	{
		FDNACalibRemoveJointAnimationCommand Remove(TArrayView<uint16>(Dead.GetData(), Dead.Num()));
		Remove.Run(Calib.Get());
	}
	FBehavior Calibrated;
	if (!ReadBehavior(*Calib, Calibrated, Why)) return Fail(Why, TEXT("DNACALIB_FAILED"));
	const TArray<int32> RowsCalibrated = JointRows(Calibrated);
	const TSet<uint16> DeadSet(Dead);
	int32 CalibWrong = 0;
	for (int32 J = 0; J < Rig.JointNames.Num(); ++J)
		CalibWrong += (DeadSet.Contains(uint16(J)) ? RowsCalibrated.IsValidIndex(J) && RowsCalibrated[J] != 0 : !RowsCalibrated.IsValidIndex(J) || RowsCalibrated[J] != RowsBefore[J]) ? 1 : 0;
	const FBehavior Pruned = Apply(Calibrated, Profile);
	TArray<uint8> Bytes;
	const TSharedPtr<IDNAReader> Written = WriteBehavior(*Calib, Pruned, Bytes, Code, Why);
	if (!Written.IsValid()) return Fail(Why, Code);
	// Every output is built and checked before any is written.
	FBehavior Back;
	if (!ReadBehavior(*Written, Back, Why)) return Fail(FString::Printf(TEXT("the pruned DNA does not read back (%s). Nothing was changed."), *Why), TEXT("READ_BACK_FAILED"));
	FEval After(Written);
	if (!After.IsValid()) return Fail(TEXT("RigLogic could not be built from the pruned DNA"), TEXT("RIGLOGIC_FAILED"));
	const TArray<FLodProof> Proof = ProveDeviation(Before, After, Geometry, Back, int32(FMath::Clamp(Samples, 0.0, 512.0)), int32(Seed));
	FProfileOutputs Outputs;
	Outputs.AssetPath = AssetPath;
	Outputs.FileAbs = FileAbs;
	Outputs.FilePath = FilePath;
	Outputs.SourceFile = Source.File;
	if (!MeshPath.IsEmpty())
	{
		// The skeletal mesh one to one with the pruned DNA, built in the editor; saved with the rest below, with every
		// package the build made or changed (nothing is saved yet: those with a file are as they were on disk).
		const TSet<FString> DirtyBefore = DirtyPackageNames();
		Outputs.LoadedBefore = LoadedPackageNames();
		Outputs.Mesh = BuildSkeletalMesh(Written, Back, MeshPath, Code, Why);
		Outputs.MeshPackages = PackagesChangedSince(DirtyBefore, MeshPath);
		if (!Outputs.Mesh)
		{
			TSet<FString> OnDisk;
			for (const FString& Name : Outputs.MeshPackages)
			{
				if (FPackageName::DoesPackageExist(Name)) OnDisk.Add(Name);
			}
			// Nothing was saved yet: a package the build made has no file of this call's to remove.
			const FString Left = PutBackPackages(Outputs.MeshPackages, OnDisk, Outputs.LoadedBefore, [](const FString&, FString&) { return true; });
			return Fail(Left.IsEmpty() ? Why + TEXT(". Nothing was changed.") : FString::Printf(TEXT("%s; these could not be put back and need recovering: %s."), *Why, *Left), Code);
		}
	}
	bool bReplaced = false;
	UDNA* Asset = WriteProfileOutputs(Outputs, Written, Bytes, bReplaced, Code, Why);
	if (!Asset) return Fail(Why, Code);
	// Rules.
	int32 Failed = 0;
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	auto Add = [&](const TCHAR* Name, int32 Checked, int32 Bad, const FString& Text)
	{
		Failed += Bad;
		Rules->SetObjectField(Name, RuleRow(Checked, Bad, Text));
	};
	int32 Over = 0, Unbounded = 0;
	double Worst = 0.0, WorstBoundGap = 0.0;
	TArray<TSharedPtr<FJsonValue>> Lods;
	for (int32 L = 0; L < Proof.Num(); ++L)
	{
		const FLodProof& P = Proof[L];
		const double Moved = FMath::Max(P.MaxJoint, P.MaxVertex);
		Over += Moved > Tol[FMath::Min(L, Tol.Num() - 1)] + 1e-6 ? 1 : 0;
		Unbounded += Moved > Profile.Bound[L] + 1e-4 ? 1 : 0;
		Worst = FMath::Max(Worst, Moved);
		WorstBoundGap = FMath::Max(WorstBoundGap, Moved - Profile.Bound[L]);
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("lod"), L);
		Row->SetNumberField(TEXT("tolerance"), Tol[FMath::Min(L, Tol.Num() - 1)]);
		Row->SetNumberField(TEXT("bound"), Profile.Bound[L]);
		Row->SetNumberField(TEXT("maxJointDeviation"), P.MaxJoint);
		Row->SetNumberField(TEXT("maxVertexDeviation"), P.MaxVertex);
		Row->SetStringField(TEXT("worstJoint"), P.WorstJoint);
		Row->SetStringField(TEXT("worstVertex"), P.WorstVertex);
		Row->SetNumberField(TEXT("movedJointsBefore"), P.MovedBefore);
		Row->SetNumberField(TEXT("movedJointsAfter"), P.MovedAfter);
		Row->SetNumberField(TEXT("animatedJointsBefore"), Profile.AnimatedBefore[L]);
		Row->SetNumberField(TEXT("animatedJointsAfter"), Profile.AnimatedAfter[L]);
		Row->SetNumberField(TEXT("jointsBefore"), Rig.LodJoints[L].Num());
		Row->SetNumberField(TEXT("jointsAfter"), Back.LodJoints.IsValidIndex(L) ? Back.LodJoints[L].Num() : 0);
		Row->SetNumberField(TEXT("rowsBefore"), Rows(Rig, L));
		Row->SetNumberField(TEXT("rowsAfter"), Rows(Back, L));
		Row->SetNumberField(TEXT("p95MicrosBefore"), P.P95Before);
		Row->SetNumberField(TEXT("p95MicrosAfter"), P.P95After);
		Row->SetNumberField(TEXT("samples"), P.Samples);
		Lods.Add(MakeShared<FJsonValueObject>(Row));
	}
	Add(TEXT("deviation"), Proof.Num(), Over, FString::Printf(TEXT("the pruned rig stays within each LOD's tolerance of the original on every sample: worst %.5f cm"), Worst));
	Add(TEXT("bound"), Proof.Num(), Unbounded, FString::Printf(TEXT("what was measured stays under the L_inf chain bound at every LOD (worst excess %.2g cm)"), FMath::Max(0.0, WorstBoundGap)));
	Add(TEXT("dnacalib"), Rig.JointNames.Num(), CalibWrong,
		FString::Printf(TEXT("DNACalib's RemoveJointAnimation took every row of the %d joints pruned at every LOD and no other (%d joints wrong)"), Dead.Num(), CalibWrong));
	const FCookProof Cook = ProveCooking(Written, Asset->RigLogicConfiguration, Back, Reaches, 5, int32(Seed));
	const bool bCooked = Asset->bUseOptimizedCooking && Cook.bRestored && Cook.ExactGap <= 1e-6;
	Add(TEXT("optimizedCooking"), 1, bCooked ? 0 : 1,
		FString::Printf(TEXT("the asset cooks RigLogic's state (bUseOptimizedCooking %s): restoring it takes %.0f us against %.0f us to build RigLogic from the DNA (%.1fx), and on %d settings it evaluates exactly as RigLogic built from the DNA at the precision it restores to (%s; worst gap %.2g)"),
			Asset->bUseOptimizedCooking ? TEXT("on") : TEXT("off"), Cook.FromStateMicros, Cook.FromDnaMicros, Cook.FromStateMicros > 0.0 ? Cook.FromDnaMicros / Cook.FromStateMicros : 0.0, Cook.Samples,
			*Cook.RestoredPrecision, Cook.ExactGap));
	// The cooked rig against the original: the pruning's measured deviation plus what the restored precision moves.
	int32 OverCooked = 0;
	double WorstCooked = 0.0;
	for (int32 L = 0; L < FMath::Min(Cook.LodMoved.Num(), Proof.Num()); ++L)
	{
		const double Total = FMath::Max(Proof[L].MaxJoint, Proof[L].MaxVertex) + Cook.LodMoved[L];
		OverCooked += Total > Tol[FMath::Min(L, Tol.Num() - 1)] + 1e-6 ? 1 : 0;
		WorstCooked = FMath::Max(WorstCooked, Cook.LodMoved[L]);
	}
	Add(TEXT("cookedPrecision"), Cook.LodMoved.Num(), Cook.bRestored ? OverCooked : 1,
		FString::Printf(TEXT("RigLogic's dumped state restores at %s precision against %s as built (its configuration serializer leaves the floating point type out): that moves a joint chain at most %.3g cm, and with the pruning's deviation it stays within %d of %d LODs' tolerance"),
			*Cook.RestoredPrecision, *Cook.BuiltPrecision, WorstCooked, Cook.LodMoved.Num() - OverCooked, Cook.LodMoved.Num()));
	const int32 Broken = ClosureViolations(Back);
	Add(TEXT("closure"), Back.LodJoints.Num(), Broken, FString::Printf(TEXT("%d joints listed without their parent or LOD rows not nested"), Broken));
	TSharedPtr<IDNAReader> Stored = Asset->GetDNAReader();
	FBehavior FromAsset;
	const bool bStored = Stored.IsValid() && ReadBehavior(*Stored, FromAsset, Why) && Signature(FromAsset) == Signature(Pruned);
	Add(TEXT("stored"), 1, bStored ? 0 : 1, bStored ? TEXT("the saved DNA asset holds the pruned joint groups and LOD joint lists") : TEXT("the saved DNA asset differs from what was written"));
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Changed = {MakeShared<FJsonValueString>(Asset->GetPathName())};
	if (Outputs.Mesh)
	{
		// The mesh's LOD pyramid checked against the pruned DNA.
		Failed += CheckLodSync(Back, Outputs.Mesh, FString(), *Rules, *Result, Code, Why);
		Result->SetStringField(TEXT("skeletalMeshPath"), Outputs.Mesh->GetPathName());
		for (const FString& Name : Outputs.MeshPackages) Changed.Add(MakeShared<FJsonValueString>(Name == Outputs.Mesh->GetOutermost()->GetName() ? Outputs.Mesh->GetPathName() : Name));
	}
	Result->SetStringField(TEXT("assetPath"), Asset->GetPathName());
	Result->SetBoolField(TEXT("replaced"), bReplaced);
	Result->SetStringField(TEXT("dnaFile"), FilePath);
	Result->SetStringField(TEXT("source"), Source.Origin);
	Result->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
	Result->SetNumberField(TEXT("failed"), Failed);
	Result->SetObjectField(TEXT("rules"), Rules);
	Result->SetArrayField(TEXT("lods"), Lods);
	Result->SetNumberField(TEXT("joints"), Rig.JointNames.Num());
	Result->SetNumberField(TEXT("rawControls"), Before.RawControls());
	Result->SetNumberField(TEXT("jointGroups"), Rig.Groups.Num());
	Result->SetNumberField(TEXT("meshes"), Geometry.Meshes.Num());
	Result->SetNumberField(TEXT("ancestorsAdded"), Profile.AncestorsAdded);
	Result->SetNumberField(TEXT("dnaBytes"), Bytes.Num());
	Result->SetNumberField(TEXT("jointsAnimationRemoved"), Dead.Num());
	TSharedPtr<FJsonObject> CookRow = MakeShared<FJsonObject>();
	CookRow->SetBoolField(TEXT("useOptimizedCooking"), Asset->bUseOptimizedCooking);
	CookRow->SetNumberField(TEXT("initMicrosFromDna"), Cook.FromDnaMicros);
	CookRow->SetNumberField(TEXT("initMicrosFromCookedState"), Cook.FromStateMicros);
	CookRow->SetNumberField(TEXT("speedup"), Cook.FromStateMicros > 0.0 ? Cook.FromDnaMicros / Cook.FromStateMicros : 0.0);
	CookRow->SetNumberField(TEXT("stateBytes"), Cook.StateBytes);
	CookRow->SetStringField(TEXT("builtPrecision"), Cook.BuiltPrecision);
	CookRow->SetStringField(TEXT("restoredPrecision"), Cook.RestoredPrecision);
	CookRow->SetNumberField(TEXT("restoredExactGap"), Cook.ExactGap);
	{
		TArray<TSharedPtr<FJsonValue>> M;
		for (const double V : Cook.LodMoved) M.Add(MakeShared<FJsonValueNumber>(V));
		CookRow->SetArrayField(TEXT("precisionMovedCm"), M);
	}
	Result->SetObjectField(TEXT("cooking"), CookRow);
	TSharedPtr<FJsonObject> Inputs = MakeShared<FJsonObject>();
	Inputs->SetNumberField(TEXT("curveControls"), Rig.CurveControls);
	Inputs->SetNumberField(TEXT("driverJointControls"), Rig.DriverControls);
	Inputs->SetNumberField(TEXT("psdControls"), Rig.PsdControls);
	Inputs->SetNumberField(TEXT("mlControls"), Rig.MlControls);
	Inputs->SetNumberField(TEXT("rbfControls"), Rig.RbfControls);
	Result->SetObjectField(TEXT("inputs"), Inputs);
	Result->SetArrayField(TEXT("changedAssets"), Changed);
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Profiled %s into %s: %d LODs pruned within tolerance, %s."), *Source.Name, *Asset->GetPathName(), Rig.LodCount,
		Failed == 0 ? TEXT("every rule held") : *FString::Printf(TEXT("%d failed"), Failed)), Result);
	return true;
}
#else
bool HandleCompileRigProfile(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Self.SendAutomationError(Socket, RequestId, TEXT("compile_rig_profile needs RigLogic's dedicated DNA asset (UE 5.8 and later), which this engine lacks."), TEXT("RIGLOGIC_UNAVAILABLE"));
	return true;
}
#endif
} // namespace McpRig

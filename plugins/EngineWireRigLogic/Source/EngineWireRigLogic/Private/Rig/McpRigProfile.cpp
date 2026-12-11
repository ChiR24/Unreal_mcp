// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigActions.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"

#if MCP_HAS_RIGLOGIC
#include "Commands/DNACalibRemoveJointAnimationCommand.h"
#include "DNA.h"
#include "DNACalibDNAReader.h"
#include "DNAReader.h"
#include "RigInstance.h"
#include "RigLogic.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPathsResolve.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Math/RandomStream.h"
#include "Rig/McpRigProve.h"
#include "Rig/McpRigVerify.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#endif

namespace McpRig
{
#if MCP_HAS_RIGLOGIC
namespace
{
/** The DNA asset at Path: the one there (replaced in place) or a new one. */
UDNA* DnaAssetAt(const FString& Path, FString& Code, FString& Why)
{
	const FString Name = FPackageName::GetShortName(Path);
	if (UDNA* Existing = LoadObject<UDNA>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet)) return Existing;
	if (FPackageName::DoesPackageExist(Path))
	{
		Code = TEXT("ASSET_EXISTS");
		Why = FString::Printf(TEXT("%s holds an asset that is not a DNA asset; it is not replaced"), *Path);
		return nullptr;
	}
	UPackage* Package = McpCreatePackageForNewAsset(Path, Why, Code);
	return Package ? NewObject<UDNA>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
}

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

/** The cooked runtime against the DNA one. bUseOptimizedCooking stores RigLogic's dumped state and loads it with
 *  FRigLogic(FArchive*); RigLogicLib's Configuration serializer writes every field but floatingPointType, so the state
 *  always comes back with the library default, half floats, whatever precision the rig was built at (Auto resolves to
 *  full floats on this platform). The proof therefore has two parts: the restored rig must evaluate exactly as RigLogic
 *  built from the DNA at the precision it restores to (the dump itself loses nothing), and the precision it loses
 *  against the rig as built (what the editor evaluates) is measured as movement, with the pruning's own error model:
 *  per joint |dt| + reach x (the angle between the rotations + |ds|), summed along each root-to-joint chain, against
 *  each LOD's tolerance. Both initialisations are timed, best of Runs. */
struct FCookProof
{
	double FromDnaMicros = 0.0, FromStateMicros = 0.0, ExactGap = 0.0;
	TArray<double> LodMoved;
	int32 StateBytes = 0, Samples = 0;
	bool bRestored = false;
	FString BuiltPrecision, RestoredPrecision;
};

FString PrecisionName(const FRigLogic& R)
{
	return R.GetConfiguration().FloatingPointTypePerPlatform.GetEnumValue() == ERigLogicFloatingPointType::HalfFloat ? TEXT("half") : TEXT("float");
}

FCookProof ProveCooking(const TSharedPtr<IDNAReader>& Reader, const FRigLogicConfiguration& Config, const FBehavior& Rig, const TArray<double>& Reaches, int32 Runs, int32 Seed)
{
	FCookProof P;
	TUniquePtr<FRigLogic> FromDna;
	double Best = TNumericLimits<double>::Max();
	for (int32 R = 0; R < Runs; ++R)
	{
		const double T = FPlatformTime::Seconds();
		FromDna = MakeUnique<FRigLogic>(Reader.Get(), Config);
		Best = FMath::Min(Best, FPlatformTime::Seconds() - T);
	}
	P.FromDnaMicros = Best * 1e6;
	TArray<uint8> State;
	FMemoryWriter Writer(State);
	FromDna->Dump(&Writer);
	P.StateBytes = State.Num();
	TUniquePtr<FRigLogic> FromState;
	Best = TNumericLimits<double>::Max();
	for (int32 R = 0; R < Runs; ++R)
	{
		FMemoryReader In(State);
		const double T = FPlatformTime::Seconds();
		FromState = MakeUnique<FRigLogic>(&In, Config);
		Best = FMath::Min(Best, FPlatformTime::Seconds() - T);
	}
	P.FromStateMicros = Best * 1e6;
	P.bRestored = FromState.IsValid() && FromState->GetLODCount() == FromDna->GetLODCount();
	if (!P.bRestored) return P;
	P.BuiltPrecision = PrecisionName(*FromDna);
	P.RestoredPrecision = PrecisionName(*FromState);
	// RigLogic from the DNA at the precision the state restores to.
	FRigLogicConfiguration Same = Config;
	Same.FloatingPointTypePerPlatform = FromState->GetConfiguration().FloatingPointTypePerPlatform;
	TUniquePtr<FRigLogic> AtRestored = MakeUnique<FRigLogic>(Reader.Get(), Same);
	FRigInstance Built(FromDna.Get()), Cooked(FromState.Get()), Twin(AtRestored.Get());
	FRandomStream Rng(Seed);
	TArray<float> C;
	const int32 Joints = Rig.JointNames.Num();
	TArray<double> E;
	for (int32 L = 0; L < FromDna->GetLODCount(); ++L)
	{
		Built.SetLOD(uint16(L));
		Cooked.SetLOD(uint16(L));
		Twin.SetLOD(uint16(L));
		double Moved = 0.0;
		for (int32 S = 0; S < 8; ++S)
		{
			RandomControls(Rng, Rig.InputRanges, Built.GetRawControlCount(), 0.15, C);
			for (int32 I = 0; I < Built.GetRawControlCount(); ++I)
			{
				Built.SetRawControl(uint16(I), C[I]);
				Cooked.SetRawControl(uint16(I), C[I]);
				Twin.SetRawControl(uint16(I), C[I]);
			}
			FromDna->Calculate(&Built);
			FromState->Calculate(&Cooked);
			AtRestored->Calculate(&Twin);
			const TArrayView<const float> JB = Built.GetJointOutputs(), JC = Cooked.GetJointOutputs(), JT = Twin.GetJointOutputs();
			const TArrayView<const float> BC = Cooked.GetBlendShapeOutputs(), BT = Twin.GetBlendShapeOutputs();
			P.ExactGap += JC.Num() == JT.Num() && JC.Num() == JB.Num() && BC.Num() == BT.Num() ? 0.0 : 1.0;
			for (int32 I = 0; I < FMath::Min(JC.Num(), JT.Num()); ++I) P.ExactGap = FMath::Max(P.ExactGap, double(FMath::Abs(JC[I] - JT[I])));
			for (int32 I = 0; I < FMath::Min(BC.Num(), BT.Num()); ++I) P.ExactGap = FMath::Max(P.ExactGap, double(FMath::Abs(BC[I] - BT[I])));
			// Joint outputs are 10 per joint: translation, rotation quaternion (x, y, z, w), scale.
			E.Init(0.0, Joints);
			for (int32 J = 0; J < Joints && (J + 1) * 10 <= FMath::Min(JB.Num(), JC.Num()); ++J)
			{
				const float* A = JB.GetData() + J * 10;
				const float* B = JC.GetData() + J * 10;
				const double Dt = FVector(A[0] - B[0], A[1] - B[1], A[2] - B[2]).Size();
				const double Angle = FQuat(A[3], A[4], A[5], A[6]).GetNormalized().AngularDistance(FQuat(B[3], B[4], B[5], B[6]).GetNormalized());
				const double Ds = FMath::Max3(FMath::Abs(A[7] - B[7]), FMath::Abs(A[8] - B[8]), FMath::Abs(A[9] - B[9]));
				const double Reach = Reaches.IsValidIndex(J) ? Reaches[J] : 0.0;
				E[J] = Dt + Reach * (Chord(1.0, Angle) + Ds);
			}
			for (int32 J = 0; J < Joints; ++J)
			{
				double Sum = 0.0;
				for (int32 K = J, Guard = 0; K >= 0 && Guard <= Joints; K = Rig.Parents.IsValidIndex(K) ? Rig.Parents[K] : -1, ++Guard) Sum += E[K];
				Moved = FMath::Max(Moved, Sum);
			}
			++P.Samples;
		}
		P.LodMoved.Add(Moved);
	}
	return P;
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
	// Both outputs checked before anything is written: a DNA asset or skeletal mesh there is replaced, any other asset
	// there (on disk or only in memory) refused.
	{
		UObject* Existing = nullptr;
		if (!McpCheckOwnOutputPath(AssetPath, UDNA::StaticClass(), nullptr, Existing, Why, Code)) return Fail(Why, Code);
		if (!MeshPath.IsEmpty() && !McpCheckOwnOutputPath(MeshPath, USkeletalMesh::StaticClass(), nullptr, Existing, Why, Code)) return Fail(Why, Code);
	}
	FString FileAbs, FileError;
	if (!FilePath.EndsWith(TEXT(".dna")) || !McpResolveProjectFilePath(FilePath, FileAbs, FileError)) return Fail(FileError.IsEmpty() ? FString::Printf(TEXT("dnaFile %s: a .dna path in the project"), *FilePath) : FileError, TEXT("INVALID_PATH"));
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
	const TSharedPtr<IDNAReader> Written = WriteBehavior(*Calib, Pruned, Bytes, Why);
	if (!Written.IsValid()) return Fail(Why, TEXT("WRITE_FAILED"));
	FBehavior Back;
	ReadBehavior(*Written, Back, Why);
	FEval After(Written);
	if (!After.IsValid()) return Fail(TEXT("RigLogic could not be built from the pruned DNA"), TEXT("RIGLOGIC_FAILED"));
	const TArray<FLodProof> Proof = ProveDeviation(Before, After, Geometry, Back, int32(FMath::Clamp(Samples, 0.0, 512.0)), int32(Seed));
	UDNA* Asset = DnaAssetAt(AssetPath, Code, Why);
	if (!Asset) return Fail(Why, Code);
	const bool bReplaced = Asset->GetDNAReader().IsValid();
	Asset->Modify();
	// The dedicated DNA asset cooks RigLogic's initialized state rather than the DNA to initialize it from.
	Asset->bUseOptimizedCooking = true;
	Asset->SetDNAReader(Written);
	Asset->MarkPackageDirty();
	if (!McpSafeOperations::McpSafeAssetSave(Asset)) return Fail(FString::Printf(TEXT("%s could not be saved"), *AssetPath), TEXT("SAVE_FAILED"));
	if (!FFileHelper::SaveArrayToFile(Bytes, *FileAbs)) return Fail(FString::Printf(TEXT("%s could not be written"), *FilePath), TEXT("WRITE_FAILED"));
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
	if (!MeshPath.IsEmpty())
	{
		// The skeletal mesh one to one with the pruned DNA, and its LOD pyramid checked against it.
		USkeletalMesh* Mesh = BuildSkeletalMesh(Written, Back, MeshPath, Code, Why);
		if (!Mesh) return Fail(Why, Code);
		if (!McpSafeOperations::McpSafeAssetSave(Mesh)) return Fail(FString::Printf(TEXT("%s could not be saved"), *MeshPath), TEXT("SAVE_FAILED"));
		Failed += CheckLodSync(Back, Mesh, FString(), *Rules, *Result, Code, Why);
		Result->SetStringField(TEXT("skeletalMeshPath"), Mesh->GetPathName());
		Changed.Add(MakeShared<FJsonValueString>(Mesh->GetPathName()));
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

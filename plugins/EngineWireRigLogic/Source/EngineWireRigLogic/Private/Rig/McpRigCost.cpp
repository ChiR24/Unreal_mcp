// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigVerify.h"

#if MCP_HAS_RIGLOGIC
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/Skeleton.h"
#include "AnimNode_RigLogic.h"
#include "BonePose.h"
#include "Components/SkeletalMeshComponent.h"
#include "DNA.h"
#include "DNAAssetUserData.h"
#include "DNAReader.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "GuiToRawControlsUtils.h"
#include "LiveLinkRemapAsset.h"
#include "LiveLinkTypes.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/MemStack.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rig/McpRigProve.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace McpRig
{
namespace
{
/** The proxy the anim node runs under, its setup steps reachable without a full anim blueprint (the way RigLogic's own
 *  anim node tests drive it). */
struct FCostProxy : public FAnimInstanceProxy
{
	using FAnimInstanceProxy::FAnimInstanceProxy;
	using FAnimInstanceProxy::Initialize;
	using FAnimInstanceProxy::PreUpdate;
	using FAnimInstanceProxy::RecalcRequiredBones;
};

/** A transient skeletal mesh whose skeleton is the DNA's joints at their neutral pose, with the DNA attached as its DNA
 *  asset user data: what the anim node needs when no skeletal mesh is given. */
USkeletalMesh* TransientMesh(const TSharedPtr<IDNAReader>& Reader, const FEval& Eval)
{
	USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
	{
		FReferenceSkeletonModifier Modifier(Skeleton);
		const TArray<FTransform>& World = Eval.NeutralWorld();
		for (int32 J = 0; J < Reader->GetJointCount(); ++J)
		{
			const int32 P = Reader->GetJointParentIndex(uint16(J));
			const FString Name = Reader->GetJointName(uint16(J));
			const int32 Parent = P == J ? INDEX_NONE : Modifier.FindBoneIndex(FName(*Reader->GetJointName(uint16(P))));
			const FTransform Local = Parent == INDEX_NONE || !World.IsValidIndex(P) ? World[J] : World[J].GetRelativeTransform(World[P]);
			Modifier.Add(FMeshBoneInfo(FName(*Name), Name, Parent), Local);
		}
	}
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	Mesh->SetSkeleton(Skeleton);
	Mesh->SetRefSkeleton(Skeleton->GetReferenceSkeleton());
	UDNA* Dna = NewObject<UDNA>(Mesh, NAME_None, RF_Transient);
	Dna->SetDNAReader(Reader);
	UDNAAssetUserData* Data = NewObject<UDNAAssetUserData>(Mesh, NAME_None, RF_Transient);
	Data->DNAAsset = Dna;
	Mesh->AddAssetUserData(Data);
	return Mesh;
}

/** The bones a component of Mesh evaluates at Lod: the mesh's own required bones where it has render data, else the
 *  DNA's LOD list closed under parents. */
TArray<FBoneIndexType> LodBones(USkeletalMeshComponent* Component, USkeletalMesh* Mesh, const FBehavior& Rig, int32 Lod)
{
	TArray<FBoneIndexType> Bones, Fill;
	if (Mesh->GetResourceForRendering() && Mesh->GetResourceForRendering()->LODRenderData.IsValidIndex(Lod))
		Component->ComputeRequiredBones(Bones, Fill, Lod, true);
	if (Bones.Num() == 0 && Rig.LodJoints.IsValidIndex(Lod))
	{
		TSet<FBoneIndexType> Set;
		for (const uint16 J : Rig.LodJoints[Lod])
			for (int32 A = J; A != INDEX_NONE && Rig.JointNames.IsValidIndex(A); A = Rig.Parents[A])
			{
				const int32 B = Mesh->GetRefSkeleton().FindBoneIndex(FName(*Rig.JointNames[A]));
				for (int32 C = B; C != INDEX_NONE; C = Mesh->GetRefSkeleton().GetParentIndex(C)) Set.Add(FBoneIndexType(C));
			}
		Bones = Set.Array();
	}
	Bones.Sort();
	return Bones;
}

/** RigLogic's anim node set up on a component of Mesh at one LOD, as an anim graph would run it. */
struct FFaceNode
{
	TStrongObjectPtr<USkeletalMeshComponent> Component;
	TStrongObjectPtr<UAnimInstance> Anim;
	FCostProxy Proxy;
	FAnimNode_RigLogic Node;
	bool bReady = false;

	FFaceNode(USkeletalMesh* Mesh, const FBehavior& Rig, int32 Lod)
	{
		Component.Reset(NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient));
		Component->SetSkinnedAssetAndUpdate(Mesh, true);
		Component->SetPredictedLODLevel(Lod);
		Component->RequiredBones = LodBones(Component.Get(), Mesh, Rig, Lod);
		Anim.Reset(NewObject<UAnimInstance>(Component.Get(), UAnimInstance::StaticClass(), NAME_None, RF_Transient));
		Proxy.Initialize(Anim.Get());
		Proxy.PreUpdate(Anim.Get(), 0.f);
		Proxy.RecalcRequiredBones(Component.Get(), Mesh);
		bReady = Proxy.GetRequiredBones().IsValid();
		if (!bReady) return;
		FAnimationInitializeContext Init(&Proxy);
		Node.Initialize_AnyThread(Init);
		FAnimationCacheBonesContext Cache(&Proxy);
		Node.CacheBones_AnyThread(Cache);
	}
};

/** Sparse random settings of the curve-fed raw controls: each on with probability 0.15, uniform in its range. */
TArray<TArray<float>> RandomSettings(const FBehavior& Rig, int32 Raw, const TArray<int32>& Controls, int32 Samples, int32 Seed)
{
	FRandomStream Rng(Seed);
	TArray<TArray<float>> Out;
	for (int32 S = 0; S < Samples; ++S)
	{
		TArray<float>& C = Out.AddDefaulted_GetRef();
		C.Init(0.f, Raw);
		for (const int32 I : Controls)
			if (Rng.FRand() < 0.15) C[I] = float(FMath::Lerp(Rig.InputRanges.IsValidIndex(I) ? Rig.InputRanges[I].X : 0.0, Rig.InputRanges.IsValidIndex(I) ? Rig.InputRanges[I].Y : 1.0, double(Rng.FRand())));
	}
	return Out;
}

USkeletalMesh* FaceMeshFor(const TSharedPtr<IDNAReader>& Reader, const FEval& Eval, USkeletalMesh* Given)
{
	return Given ? Given : TransientMesh(Reader, Eval);
}
} // namespace

void CurveControls(const IDNAReader& Reader, const FBehavior& Rig, int32 Raw, TArray<int32>& Controls, TArray<FName>& Names)
{
	for (int32 C = 0; C < Raw; ++C)
	{
		const FVector2d R = Rig.InputRanges.IsValidIndex(C) ? Rig.InputRanges[C] : FVector2d(0.0, 1.0);
		if (R.X < 0.0) continue;
		FString Name = Reader.GetRawControlName(uint16(C)), Object, Attr;
		Controls.Add(C);
		Names.Add(FName(*(Name.Split(TEXT("."), &Object, &Attr) ? Object + TEXT("_") + Attr : Name)));
	}
}

int32 CheckBudget(FEval& Eval, const FBehavior& Rig, const TSharedPtr<IDNAReader>& Reader, USkeletalMesh* GivenMesh, const TArray<TArray<float>>& Frames, const TArray<int32>& Crowd, double BudgetMs,
	int32 Samples, int32 Seed, FJsonObject& Rules, FJsonObject& Report)
{
	const int32 Raw = Eval.RawControls();
	TArray<int32> Controls;
	TArray<FName> Names;
	CurveControls(*Reader, Rig, Raw, Controls, Names);
	// The frames: a performance's when one is given, else sparse random settings.
	const TArray<TArray<float>> Settings = Frames.Num() ? Frames : RandomSettings(Rig, Raw, Controls, Samples, Seed);
	TStrongObjectPtr<USkeletalMesh> Mesh(FaceMeshFor(Reader, Eval, GivenMesh));
	TArray<TSharedPtr<FJsonValue>> Rows;
	double Total = 0.0, RigTotal = 0.0;
	int32 Undriven = 0;
	for (int32 L = 0; L < Eval.Lods(); ++L)
	{
		Eval.SetLOD(L);
		TArray<uint64> RigCycles, FaceCycles;
		for (const TArray<float>& C : Settings) RigCycles.Add(FastestRun([&](int32) { return Eval.Run(C); }));
		// One frame of the face as an anim graph runs it: RigLogic's anim node (curves into raw controls, driver joints,
		// RigLogic, joints and blend shape and animated map curves out) on the LOD's bones, then the component-space pose
		// the mesh is skinned from. Each frame (and RigLogic alone, above) is timed as the fastest of FrameRuns runs.
		FFaceNode Face(Mesh.Get(), Rig, L);
		int32 Moved = 0, Bones = 0;
		if (Face.bReady)
			for (const TArray<float>& C : Settings)
				FaceCycles.Add(FastestRun([&](int32 Run)
				{
					FMemMark Mark(FMemStack::Get());
					FPoseContext Output(&Face.Proxy);
					Output.ResetToRefPose();
					for (int32 I = 0; I < Controls.Num(); ++I) Output.Curve.Set(Names[I], C[Controls[I]]);
					const uint64 Start = FPlatformTime::Cycles64();
					Face.Node.Evaluate_AnyThread(Output);
					FCSPose<FCompactPose> Space;
					Space.InitPose(Output.Pose);
					for (const FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex()) Space.GetComponentSpaceTransform(B);
					const uint64 Cycles = FPlatformTime::Cycles64() - Start;
					if (Run == 0)
					{
						Bones = Output.Pose.GetNumBones();
						int32 Now = 0;
						for (const FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex()) Now += Output.Pose[B].Equals(Output.Pose.GetRefPose(B), 1e-4) ? 0 : 1;
						Moved = FMath::Max(Moved, Now);
					}
					return Cycles;
				}));
		const double P95 = P95Micros(FaceCycles), RigP95 = P95Micros(RigCycles);
		Undriven += Moved == 0 && Eval.MovedJoints().Num() > 0 ? 1 : 0;
		const int32 Count = Crowd.IsValidIndex(L) ? Crowd[L] : 0;
		Total += Count * P95;
		RigTotal += Count * RigP95;
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("lod"), L);
		Row->SetNumberField(TEXT("p95Micros"), P95);
		Row->SetNumberField(TEXT("p95MicrosRigLogic"), RigP95);
		Row->SetNumberField(TEXT("bones"), Bones);
		Row->SetNumberField(TEXT("bonesMoved"), Moved);
		Row->SetNumberField(TEXT("characters"), Count);
		Row->SetNumberField(TEXT("charactersWithinBudget"), P95 > 0.0 ? FMath::FloorToInt32(BudgetMs * 1000.0 / P95) : 0);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Report.SetArrayField(TEXT("budgetLods"), Rows);
	Report.SetNumberField(TEXT("crowdMicros"), Total);
	Report.SetNumberField(TEXT("crowdMicrosRigLogic"), RigTotal);
	Report.SetStringField(TEXT("budgetMesh"), GivenMesh ? GivenMesh->GetPathName() : TEXT("the DNA's joints as a transient skeleton"));
	Report.SetStringField(TEXT("budgetFrames"), Frames.Num() ? FString::Printf(TEXT("%d performance frames"), Frames.Num()) : FString::Printf(TEXT("%d random settings"), Settings.Num()));
	const bool bOver = Total > BudgetMs * 1000.0;
	Rules.SetObjectField(TEXT("crowdBudget"), RuleRow(1, bOver ? 1 : 0,
		FString::Printf(TEXT("the crowd costs %.1f us of face animation a frame (RigLogic's anim node and the component-space pose, each LOD's p95 over %d frames, each frame the fastest of %d runs; RigLogic alone %.1f us), against %.1f us"),
			Total, Settings.Num(), FrameRuns, RigTotal, BudgetMs * 1000.0)));
	Rules.SetObjectField(TEXT("animNodeDrives"), RuleRow(Eval.Lods(), Undriven,
		FString::Printf(TEXT("RigLogic's anim node moves bones at %d of %d LODs whose DNA animates joints"), Eval.Lods() - Undriven, Eval.Lods())));
	return (bOver ? 1 : 0) + Undriven;
}

int32 CheckLiveLink(FEval& Eval, const FBehavior& Rig, const TSharedPtr<IDNAReader>& Reader, USkeletalMesh* GivenMesh, int32 Samples, int32 Seed, FJsonObject& Rules, FJsonObject& Report)
{
	const int32 Raw = Eval.RawControls();
	TArray<int32> Controls;
	TArray<FName> Names;
	CurveControls(*Reader, Rig, Raw, Controls, Names);
	// The properties a MetaHuman Live Link Face subject streams: the raw controls MetaHuman's GUI-to-raw conversion
	// produces (what its Live Link sources push as static data).
	TArray<FName> Stream;
	for (const TPair<FString, float>& P : GuiToRawControlsUtils::ConvertGuiToRawControls(TMap<FString, float>())) Stream.Add(FName(*P.Key));
	const TSet<FName> Streamed(Stream), Read(Names);
	TArray<TSharedPtr<FJsonValue>> Unfed, Unused;
	for (const FName& N : Names)
		if (!Streamed.Contains(N) && Unfed.Num() < 20) Unfed.Add(MakeShared<FJsonValueString>(N.ToString()));
	int32 UnfedCount = 0, UnusedCount = 0;
	for (const FName& N : Names) UnfedCount += Streamed.Contains(N) ? 0 : 1;
	for (const FName& N : Stream)
		if (!Read.Contains(N))
		{
			++UnusedCount;
			if (Unused.Num() < 20) Unused.Add(MakeShared<FJsonValueString>(N.ToString()));
		}
	// The stream through Live Link's remap asset into the anim node, against the same values set as curves directly.
	TStrongObjectPtr<USkeletalMesh> Mesh(FaceMeshFor(Reader, Eval, GivenMesh));
	TStrongObjectPtr<ULiveLinkRemapAsset> Remap(NewObject<ULiveLinkRemapAsset>(GetTransientPackage(), NAME_None, RF_Transient));
	FFaceNode Face(Mesh.Get(), Rig, 0);
	const TArray<TArray<float>> Settings = RandomSettings(Rig, Raw, Controls, Samples, Seed);
	TMap<FName, int32> ControlOf;
	for (int32 I = 0; I < Names.Num(); ++I) ControlOf.Add(Names[I], Controls[I]);
	FLiveLinkBaseStaticData Static;
	Static.PropertyNames = Stream;
	int32 Differ = 0;
	double Worst = 0.0;
	if (Face.bReady)
		for (const TArray<float>& C : Settings)
		{
			FMemMark Mark(FMemStack::Get());
			FLiveLinkBaseFrameData Frame;
			for (const FName& N : Stream)
			{
				const int32* At = ControlOf.Find(N);
				Frame.PropertyValues.Add(At ? C[*At] : 0.f);
			}
			FPoseContext Live(&Face.Proxy), Direct(&Face.Proxy);
			Live.ResetToRefPose();
			Direct.ResetToRefPose();
			Remap->BuildPoseAndCurveFromBaseData(0.f, &Static, &Frame, Live.Pose, Live.Curve);
			for (int32 I = 0; I < Controls.Num(); ++I) Direct.Curve.Set(Names[I], C[Controls[I]]);
			Face.Node.Evaluate_AnyThread(Live);
			Face.Node.Evaluate_AnyThread(Direct);
			// Rotations compared as unit quaternions: RigLogic's neutral x delta composition is not exactly unit length,
			// and the angle between two unnormalized copies of one rotation is not zero.
			double Gap = 0.0;
			for (const FCompactPoseBoneIndex B : Direct.Pose.ForEachBoneIndex())
				Gap = FMath::Max(Gap, FVector::Distance(Live.Pose[B].GetLocation(), Direct.Pose[B].GetLocation()) +
					Live.Pose[B].GetRotation().GetNormalized().AngularDistance(Direct.Pose[B].GetRotation().GetNormalized()));
			Worst = FMath::Max(Worst, Gap);
			Differ += Gap > 1e-4 ? 1 : 0;
		}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("streamedProperties"), Stream.Num());
	Out->SetNumberField(TEXT("curveControls"), Names.Num());
	Out->SetNumberField(TEXT("unfedControls"), UnfedCount);
	Out->SetArrayField(TEXT("unfed"), Unfed);
	Out->SetNumberField(TEXT("unusedProperties"), UnusedCount);
	Out->SetArrayField(TEXT("unused"), Unused);
	Out->SetNumberField(TEXT("samples"), Face.bReady ? Settings.Num() : 0);
	Out->SetNumberField(TEXT("worstGap"), Worst);
	Report.SetObjectField(TEXT("liveLink"), Out);
	Rules.SetObjectField(TEXT("liveLinkCoverage"), RuleRow(Names.Num(), UnfedCount,
		FString::Printf(TEXT("%d of the rig's %d curve-fed controls are among the %d properties a MetaHuman Live Link Face subject streams (%d streamed properties the rig does not read)"),
			Names.Num() - UnfedCount, Names.Num(), Stream.Num(), UnusedCount)));
	const int32 Ran = Face.bReady ? Settings.Num() : 0;
	Rules.SetObjectField(TEXT("liveLinkDrive"), RuleRow(Ran, Face.bReady ? Differ : 1,
		Face.bReady ? FString::Printf(TEXT("%d of %d frames streamed through Live Link's remap asset pose the face as the same values set as curves do (worst gap %.2g)"), Ran - Differ, Ran, Worst)
					: FString(TEXT("RigLogic's anim node could not be set up on the face"))));
	return UnfedCount + (Face.bReady ? Differ : 1);
}
} // namespace McpRig
#endif

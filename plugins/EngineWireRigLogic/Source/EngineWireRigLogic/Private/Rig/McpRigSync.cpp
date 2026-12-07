// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigVerify.h"

#if MCP_HAS_RIGLOGIC
#include "Components/LODSyncComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rig/McpRigProve.h"

namespace McpRig
{
namespace
{
/** The mapping the face should follow: sync LOD i to the mesh LOD proportionally down the pyramid. */
TArray<int32> Recommended(int32 SyncLods, int32 MeshLods)
{
	TArray<int32> Out;
	for (int32 I = 0; I < SyncLods; ++I) Out.Add(SyncLods <= 1 ? 0 : FMath::RoundToInt32(double(I) * (MeshLods - 1) / (SyncLods - 1)));
	return Out;
}

TArray<TSharedPtr<FJsonValue>> Numbers(const TArray<int32>& V)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const int32 X : V) Out.Add(MakeShared<FJsonValueNumber>(X));
	return Out;
}

AActor* FindActor(const FString& Name)
{
	if (UWorld* World = McpHandlerUtils::GetEditorWorld())
		for (TActorIterator<AActor> It(World); It; ++It)
			if (It->GetActorLabel() == Name || It->GetName() == Name) return *It;
	return nullptr;
}
} // namespace

int32 CheckLodSync(const FBehavior& Rig, USkeletalMesh* Mesh, const FString& ActorName, FJsonObject& Rules, FJsonObject& Report, FString& Code, FString& Why)
{
	const FSkeletalMeshModel* Model = Mesh->GetImportedModel();
	const int32 MeshLods = Mesh->GetLODNum();
	int32 Failed = MeshLods == Rig.LodCount ? 0 : 1;
	Rules.SetObjectField(TEXT("lodCount"), RuleRow(1, Failed, FString::Printf(TEXT("the DNA has %d LODs and %s has %d"), Rig.LodCount, *Mesh->GetName(), MeshLods)));
	int32 Checked = 0, Missing = 0, Extra = 0, Kept = 0;
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (int32 L = 0; L < FMath::Min(MeshLods, Rig.LodCount); ++L)
	{
		TSet<FName> Bones, Listed;
		if (Model && Model->LODModels.IsValidIndex(L))
			for (const FBoneIndexType B : Model->LODModels[L].RequiredBones) Bones.Add(Mesh->GetRefSkeleton().GetBoneName(B));
		TArray<TSharedPtr<FJsonValue>> Absent, Surplus;
		for (const uint16 J : Rig.LodJoints[L])
		{
			for (int32 A = J; A != INDEX_NONE; A = Rig.Parents[A]) Listed.Add(FName(*Rig.JointNames[A]));
			++Checked;
			if (Bones.Contains(FName(*Rig.JointNames[J]))) continue;
			++Missing;
			if (Absent.Num() < 10) Absent.Add(MakeShared<FJsonValueString>(Rig.JointNames[J]));
		}
		// DNA joints the mesh keeps as bones that the DNA's LOD neither lists nor needs as a parent: skinning and pose work
		// for nothing (bones that are no DNA joint, such as a root above it, are outside the DNA's say).
		const TSet<FString> Joints(Rig.JointNames);
		for (const FName& B : Bones)
		{
			if (!Joints.Contains(B.ToString())) continue;
			++Kept;
			if (Listed.Contains(B)) continue;
			++Extra;
			if (Surplus.Num() < 10) Surplus.Add(MakeShared<FJsonValueString>(B.ToString()));
		}
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("lod"), L);
		Row->SetNumberField(TEXT("dnaJoints"), Rig.LodJoints[L].Num());
		Row->SetNumberField(TEXT("meshBones"), Bones.Num());
		Row->SetArrayField(TEXT("missing"), Absent);
		Row->SetArrayField(TEXT("extra"), Surplus);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Failed += Missing + Extra;
	Rules.SetObjectField(TEXT("lodBones"), RuleRow(Checked, Missing, FString::Printf(TEXT("%d of %d joints the DNA lists per LOD are bones the mesh keeps at that LOD"), Checked - Missing, Checked)));
	Rules.SetObjectField(TEXT("lodExtraBones"), RuleRow(Kept, Extra, FString::Printf(TEXT("%d of the %d DNA joints the mesh keeps as bones over its LODs are neither listed by the DNA at that LOD nor a listed joint's parent"), Extra, Kept)));
	Report.SetArrayField(TEXT("lodSync"), Rows);
	Report.SetStringField(TEXT("skeletalMesh"), Mesh->GetPathName());
	if (ActorName.IsEmpty())
	{
		Report.SetArrayField(TEXT("recommendedMapping"), Numbers(Recommended(MeshLods, MeshLods)));
		return Failed;
	}
	AActor* Actor = FindActor(ActorName);
	if (!Actor)
	{
		Code = TEXT("ACTOR_NOT_FOUND");
		Why = FString::Printf(TEXT("no actor %s in the editor level"), *ActorName);
		return -1;
	}
	ULODSyncComponent* Sync = Actor->FindComponentByClass<ULODSyncComponent>();
	USkeletalMeshComponent* Face = nullptr;
	TArray<USkeletalMeshComponent*> Skinned;
	Actor->GetComponents(Skinned);
	for (USkeletalMeshComponent* C : Skinned)
		if (C->GetSkeletalMeshAsset() == Mesh) Face = C;
	int32 Bad = 0;
	FString Text;
	TArray<int32> Mapping;
	if (!Sync || !Face)
	{
		Bad = 1;
		Text = !Sync ? FString::Printf(TEXT("%s has no LOD sync component"), *ActorName) : FString::Printf(TEXT("no component of %s renders %s"), *ActorName, *Mesh->GetName());
	}
	else
	{
		const FName Name = Face->GetFName();
		int32 SyncLods = Sync->NumLODs;
		for (USkeletalMeshComponent* C : Skinned)
			if (SyncLods < 0 && Sync->ComponentsToSync.ContainsByPredicate([&](const FComponentSync& S) { return S.Name == C->GetFName() && S.SyncOption == ESyncOption::Drive; }) && C->GetSkeletalMeshAsset())
				SyncLods = FMath::Max(SyncLods, C->GetSkeletalMeshAsset()->GetLODNum());
		SyncLods = SyncLods < 0 ? MeshLods : SyncLods;
		const FComponentSync* Entry = Sync->ComponentsToSync.FindByPredicate([&](const FComponentSync& S) { return S.Name == Name; });
		if (const FLODMappingData* Custom = Sync->CustomLODMapping.Find(Name)) Mapping = Custom->Mapping;
		else for (int32 I = 0; I < SyncLods; ++I) Mapping.Add(FMath::Min(I, MeshLods - 1));
		int32 Wrong = !Entry || Entry->SyncOption == ESyncOption::Disabled ? 1 : 0;
		Wrong += Mapping.Num() < SyncLods ? 1 : 0;
		for (int32 I = 0; I < Mapping.Num(); ++I)
			Wrong += Mapping[I] < 0 || Mapping[I] >= MeshLods || (I > 0 && Mapping[I] < Mapping[I - 1]) ? 1 : 0;
		Wrong += Mapping.Num() && Mapping[0] != 0 ? 1 : 0;
		Bad = Wrong ? 1 : 0;
		Text = FString::Printf(TEXT("%s syncs %d LODs; %s %s maps them to %s (monotonic from 0 within its %d LODs: %s)"), *ActorName, SyncLods, *Name.ToString(),
			Sync->CustomLODMapping.Contains(Name) ? TEXT("by its custom mapping") : TEXT("one to one"),
			*FString::JoinBy(Mapping, TEXT(","), [](int32 X) { return FString::FromInt(X); }), MeshLods, Wrong ? TEXT("no") : TEXT("yes"));
		if (!Entry) Text += TEXT("; the face is not among the components it syncs");
		Report.SetArrayField(TEXT("recommendedMapping"), Numbers(Recommended(SyncLods, MeshLods)));
	}
	Report.SetArrayField(TEXT("lodSyncMapping"), Numbers(Mapping));
	Rules.SetObjectField(TEXT("lodSyncMapping"), RuleRow(1, Bad, Text));
	return Failed + Bad;
}
} // namespace McpRig
#endif

// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigVerify.h"

#if MCP_HAS_RIGLOGIC
#include "DNAReader.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Misc/PackageName.h"
#include "Rig/McpRig.h"
#if MCP_HAS_DNA_IMPORT
#include "InterchangeDnaModule.h"
#include "MetaHumanSDKSettings.h"
#endif

namespace McpRig
{
USkeletalMesh* BuildSkeletalMesh(const TSharedPtr<IDNAReader>& Reader, const FBehavior& Rig, const FString& Path, FString& Code, FString& Why)
{
#if MCP_HAS_DNA_IMPORT
	const FString Name = FPackageName::GetShortName(Path);
	if (FPackageName::DoesPackageExist(Path) && !LoadObject<USkeletalMesh>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		Code = TEXT("ASSET_EXISTS");
		Why = FString::Printf(TEXT("%s holds an asset that is not a skeletal mesh; it is not replaced"), *Path);
		return nullptr;
	}
	// The SDK's own import pipeline asset; an engine installed without the MetaHuman SDK's content has none.
	const FSoftObjectPath Pipeline = GetDefault<UMetaHumanSDKSettings>()->DefaultDNAPipelinePath;
	if (!Pipeline.TryLoad())
	{
		Code = TEXT("DNA_IMPORT_UNAVAILABLE");
		Why = FString::Printf(TEXT("the MetaHuman SDK's DNA import pipeline %s is missing from this engine's MetaHumanSDK content"), *Pipeline.ToString());
		return nullptr;
	}
	// The import the MetaHuman Character editor makes: legacy coordinates, transformed, so the attached DNA matches.
	FInterchangeDnaModule& Import = FInterchangeDnaModule::GetModule();
	USkeletalMesh* Mesh = Import.ImportSync(Name, FPackageName::GetLongPackagePath(Path), Reader, nullptr, FDNAConfig::Legacy(ECoordinateSystemTransformPolicy::Transform));
	if (!Mesh)
	{
		Code = TEXT("IMPORT_FAILED");
		Why = FString::Printf(TEXT("the Interchange DNA import built no skeletal mesh at %s"), *Path);
		return nullptr;
	}
	Import.CreateAndAttachDNAToSkeletalMesh(Mesh, Reader);
	// The LOD pyramid one to one with the DNA's: each LOD removes the joints its list (closed under parents) does not
	// hold, through the mesh's own bone reduction on build, so the anim node and skinning do no work the DNA's LOD
	// does not ask for.
	// Bones that are no joint of the DNA (a root the import adds above it) stay at every LOD.
	const TSet<FString> Joints(Rig.JointNames);
	const int32 Lods = FMath::Min(Mesh->GetLODNum(), Rig.LodJoints.Num());
	for (int32 L = 0; L < Lods; ++L)
	{
		TSet<FName> Keep;
		for (const uint16 J : Rig.LodJoints[L])
			for (int32 A = J; A != INDEX_NONE && Rig.JointNames.IsValidIndex(A); A = Rig.Parents[A]) Keep.Add(FName(*Rig.JointNames[A]));
		FSkeletalMeshLODInfo* Info = Mesh->GetLODInfo(L);
		Info->BonesToRemove.Reset();
		for (int32 B = 0; B < Mesh->GetRefSkeleton().GetRawBoneNum(); ++B)
			if (Joints.Contains(Mesh->GetRefSkeleton().GetBoneName(B).ToString()) && !Keep.Contains(Mesh->GetRefSkeleton().GetBoneName(B))) Info->BonesToRemove.Add(FBoneReference(Mesh->GetRefSkeleton().GetBoneName(B)));
	}
	Mesh->Build();
	Mesh->MarkPackageDirty();
	return Mesh;
#else
	Code = TEXT("DNA_IMPORT_UNAVAILABLE");
	Why = TEXT("this engine's MetaHuman SDK cannot build a skeletal mesh from a DNA (Interchange DNA import with a DNA config)");
	return nullptr;
#endif
}
} // namespace McpRig
#endif

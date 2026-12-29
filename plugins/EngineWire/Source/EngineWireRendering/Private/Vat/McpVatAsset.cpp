// Copyright (c) 2025 EngineWire Contributors
//
// Vertex animation textures as the engine holds them. A bake poses the skeletal mesh frame by frame (the sequence
// evaluated on the mesh's skeleton, as the animation scripting API does) and skins LOD 0 on the CPU with the pose's
// reference-to-local matrices, each vertex blended by its weights through its section's bone map: its offset from
// the bind pose and its normal. The textures are 16-bit float, unfiltered, unmipped and never resized; the static mesh is LOD 0 rebuilt
// vertex for vertex with one more UV channel, each vertex's lookup, kept at full precision, its bounds extended to
// hold the motion.

#include "Vat/McpVat.h"

#include "AnimPose.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticMeshAttributes.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "UObject/Package.h"

namespace McpVat
{
namespace
{
template <typename T>
T* NewAsset(const FString& Package)
{
	FString Unique, Name, Error, Code;
	FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().CreateUniqueAssetName(Package, TEXT(""), Unique, Name);
	UPackage* Outer = McpCreatePackageForNewAsset(Unique, Error, Code); // checked: the caller's paths, a name the engine takes
	return Outer ? NewObject<T>(Outer, *Name, RF_Public | RF_Standalone | RF_Transactional) : nullptr;
}

void Skin(const FSkeletalMeshLODRenderData& Lod, const TArray<FMatrix44f>& RefToLocal, TArray<FVector3f>& Positions, TArray<FVector3f>& Normals)
{
	const FSkinWeightVertexBuffer& Weights = *Lod.GetSkinWeightVertexBuffer();
	for (const FSkelMeshRenderSection& Section : Lod.RenderSections)
	{
		for (uint32 Vertex = Section.BaseVertexIndex; Vertex < Section.BaseVertexIndex + Section.NumVertices; ++Vertex)
		{
			FMatrix44f Blend(ForceInitToZero);
			float Total = 0.f;
			for (uint32 Influence = 0; Influence < Weights.GetMaxBoneInfluences(); ++Influence)
			{
				const float Weight = Weights.GetBoneWeight(Vertex, Influence);
				const int32 Local = static_cast<int32>(Weights.GetBoneIndex(Vertex, Influence));
				if (Weight > 0.f && Section.BoneMap.IsValidIndex(Local) && RefToLocal.IsValidIndex(Section.BoneMap[Local]))
				{
					Blend += RefToLocal[Section.BoneMap[Local]] * Weight;
					Total += Weight;
				}
			}
			const FVector3f Rest = Lod.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(Vertex);
			const FVector3f Normal(Lod.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(Vertex));
			Positions[Vertex] = Total > 0.f ? FVector3f((Blend * (1.f / Total)).TransformPosition(Rest)) : Rest;
			Normals[Vertex] = Total > 0.f ? FVector3f((Blend * (1.f / Total)).TransformVector(Normal)).GetSafeNormal() : Normal;
		}
	}
}

FBox Range(const TArray<FVector3f>& Values)
{
	FBox Out(ForceInit);
	for (const FVector3f& Value : Values)
	{
		Out += FVector(Value);
	}
	return Out;
}
} // namespace

bool Bake(USkeletalMesh& Mesh, UAnimSequence& Animation, double FrameRate, int32 MaxFrames, FBake& Out, FString& Error)
{
	const FSkeletalMeshRenderData* Render = Mesh.GetResourceForRendering();
	if (!Render || Render->LODRenderData.IsEmpty() || !Render->LODRenderData[0].GetSkinWeightVertexBuffer())
	{
		Error = FString::Printf(TEXT("%s has no LOD 0 render data to skin."), *Mesh.GetName());
		return false;
	}
	const FSkeletalMeshLODRenderData& Lod = Render->LODRenderData[0];
	const int32 Vertices = static_cast<int32>(Lod.GetNumVertices());
	Out.AnimationFrames = FMath::Max(1, FMath::FloorToInt(Animation.GetPlayLength() * FrameRate + 1e-3) + 1);
	const int32 Frames = FMath::Min(Out.AnimationFrames, MaxFrames);
	Out.Layout = LayoutFor(Vertices, Frames);
	// Checked before anything is baked: the bake holds every frame of every vertex, gigabytes past this size.
	if (Out.Layout.Height() > 16384)
	{
		Error = FString::Printf(TEXT("%d frames of %d vertices need %d rows, over the 16384 a texture holds: lower maxFrames or frameRate."), Out.Layout.Frames, Out.Layout.Vertices, Out.Layout.Height());
		return false;
	}
	Out.FrameRate = FrameRate;
	Out.Rest.SetNumUninitialized(Vertices);
	for (int32 Vertex = 0; Vertex < Vertices; ++Vertex)
	{
		Out.Rest[Vertex] = Lod.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(Vertex);
	}
	// The sequence is posed on the mesh's own skeleton at each frame, and the pose's component space taken through
	// the mesh's inverse bind matrices gives the reference-to-local matrices the GPU skins with.
	FAnimPoseEvaluationOptions Options;
#if MCP_HAS_ANIM_POSE_MESH
	Options.OptionalSkeletalMesh = &Mesh;
#endif
	const FReferenceSkeleton& Bones = Mesh.GetRefSkeleton();
	const TArray<FMatrix44f>& Inverse = Mesh.GetRefBasesInvMatrix();
	TArray<FMatrix44f> RefToLocal;
	RefToLocal.SetNum(Bones.GetNum());
	TArray<FVector3f> Positions, Normals;
	Positions.SetNumUninitialized(Vertices);
	Normals.SetNumUninitialized(Vertices);
	for (int32 Frame = 0; Frame < Frames; ++Frame)
	{
		FAnimPose Pose;
		UAnimPoseExtensions::GetAnimPoseAtTime(&Animation, FMath::Min(Frame / FrameRate, static_cast<double>(Animation.GetPlayLength())), Options, Pose);
		if (!UAnimPoseExtensions::IsValid(Pose))
		{
			Error = FString::Printf(TEXT("%s gave no pose at frame %d for %s."), *Animation.GetName(), Frame, *Mesh.GetName());
			return false;
		}
		for (int32 Bone = 0; Bone < Bones.GetNum() && Inverse.IsValidIndex(Bone); ++Bone)
		{
			const FTransform Placed = UAnimPoseExtensions::GetBonePose(Pose, Bones.GetBoneName(Bone), EAnimPoseSpaces::World);
			RefToLocal[Bone] = Inverse[Bone] * FMatrix44f(Placed.ToMatrixWithScale());
		}
		Skin(Lod, RefToLocal, Positions, Normals);
		for (int32 Vertex = 0; Vertex < Vertices; ++Vertex)
		{
			Out.Offsets.Add(Positions[Vertex] - Out.Rest[Vertex]);
			Out.Normals.Add(Normals[Vertex]);
		}
	}
	return true;
}

UTexture2D* WriteTexture(const FString& Package, const FLayout& Layout, const TArray<FVector3f>& Values)
{
	TArray<FFloat16Color> Texels;
	Texels.SetNumZeroed(Layout.Width * Layout.Height());
	for (int32 Frame = 0; Frame < Layout.Frames; ++Frame)
	{
		for (int32 Vertex = 0; Vertex < Layout.Vertices; ++Vertex)
		{
			const FIntPoint At = Layout.Texel(Vertex, Frame);
			const FVector3f& Value = Values[Frame * Layout.Vertices + Vertex];
			Texels[At.Y * Layout.Width + At.X] = FFloat16Color(FLinearColor(Value.X, Value.Y, Value.Z, 1.f));
		}
	}
	UTexture2D* Texture = NewAsset<UTexture2D>(Package);
	if (!Texture)
	{
		return nullptr;
	}
	Texture->Source.Init(Layout.Width, Layout.Height(), 1, 1, TSF_RGBA16F, reinterpret_cast<const uint8*>(Texels.GetData()));
	Texture->CompressionSettings = TC_HDR;
	Texture->SRGB = false;
	Texture->MipGenSettings = TMGS_NoMipmaps;
	Texture->Filter = TF_Nearest;
	Texture->NeverStream = true;
	Texture->PowerOfTwoMode = ETexturePowerOfTwoSetting::None;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;
	Texture->PostEditChange();
	FAssetRegistryModule::AssetCreated(Texture);
	Texture->MarkPackageDirty();
	return Texture;
}

UStaticMesh* WriteMesh(const FString& Package, USkeletalMesh& Source, const FBake& Bake, UMaterialInterface* Material, int32& OutChannel)
{
	const FSkeletalMeshLODRenderData& Lod = Source.GetResourceForRendering()->LODRenderData[0];
	const FStaticMeshVertexBuffer& Buffer = Lod.StaticVertexBuffers.StaticMeshVertexBuffer;
	OutChannel = FMath::Min(static_cast<int32>(Buffer.GetNumTexCoords()), MAX_STATIC_TEXCOORDS - 1);
	FMeshDescription Description;
	FStaticMeshAttributes Attributes(Description);
	Attributes.Register();
	Attributes.GetVertexInstanceUVs().SetNumChannels(OutChannel + 1);
	TArray<FVertexInstanceID> Instances;
	for (int32 Vertex = 0; Vertex < Bake.Layout.Vertices; ++Vertex)
	{
		const FVertexID Point = Description.CreateVertex();
		Attributes.GetVertexPositions()[Point] = Bake.Rest[Vertex];
		const FVertexInstanceID Instance = Description.CreateVertexInstance(Point);
		const FVector4f TangentZ = Buffer.VertexTangentZ(Vertex);
		Attributes.GetVertexInstanceNormals()[Instance] = FVector3f(TangentZ);
		Attributes.GetVertexInstanceTangents()[Instance] = FVector3f(Buffer.VertexTangentX(Vertex));
		Attributes.GetVertexInstanceBinormalSigns()[Instance] = TangentZ.W < 0.f ? -1.f : 1.f;
		for (int32 UV = 0; UV < OutChannel; ++UV)
		{
			Attributes.GetVertexInstanceUVs().Set(Instance, UV, Buffer.GetVertexUV(Vertex, UV));
		}
		Attributes.GetVertexInstanceUVs().Set(Instance, OutChannel, Bake.Layout.Lookup(Vertex));
		Instances.Add(Instance);
	}
	TArray<uint32> Indices;
	Lod.MultiSizeIndexContainer.GetIndexBuffer(Indices);
	const FPolygonGroupID Group = Description.CreatePolygonGroup();
	Attributes.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("VAT");
	for (const FSkelMeshRenderSection& Section : Lod.RenderSections)
	{
		for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle)
		{
			const uint32 First = Section.BaseIndex + Triangle * 3;
			Description.CreateTriangle(Group, {Instances[Indices[First]], Instances[Indices[First + 1]], Instances[Indices[First + 2]]});
		}
	}
	UStaticMesh* Mesh = NewAsset<UStaticMesh>(Package);
	if (!Mesh)
	{
		return nullptr;
	}
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Material, TEXT("VAT"), TEXT("VAT")));
	FStaticMeshSourceModel& Model = Mesh->AddSourceModel();
	Model.BuildSettings.bRecomputeNormals = false;
	Model.BuildSettings.bRecomputeTangents = false;
	Model.BuildSettings.bRemoveDegenerates = false;
	Model.BuildSettings.bGenerateLightmapUVs = false;
	Model.BuildSettings.bUseFullPrecisionUVs = true;
	Mesh->CreateMeshDescription(0, MoveTemp(Description));
	Mesh->CommitMeshDescription(0);
	// The bounds hold every frame: the rest box grown by the motion's range, and a centimetre to spare.
	const FBox Motion = Range(Bake.Offsets);
	Mesh->SetPositiveBoundsExtension(Motion.Max.ComponentMax(FVector::ZeroVector) + FVector(1.0));
	Mesh->SetNegativeBoundsExtension((-Motion.Min).ComponentMax(FVector::ZeroVector) + FVector(1.0));
	Mesh->PostEditChange(); // which builds it
	FAssetRegistryModule::AssetCreated(Mesh);
	Mesh->MarkPackageDirty();
	return Mesh;
}
} // namespace McpVat

// Copyright (c) 2025 EngineWire Contributors
//
// What allocate_budgets judges (McpBudgetAllocate.h): each 2D texture the level's static meshes draw, with the surfaces
// drawing it. A surface's density is the texture streamer's reckoning (audit_materials' texel_density): the texture's
// side times the material's sampling scale over the mesh's UV density for the slot, times the component's scale. Its
// area is the surface the slot's source triangles cover at the component's scale (McpBudgetAllocateSurface), else the
// component's box surface shared among the mesh's slots by their triangles. With views, it is what they see of it, and
// each part wants the texels a metre their pixels resolve there (NeedsOf). Components drawing one material in the same
// slot of the same mesh form a slot group: the unit a variant material replaces (FSlotGroup).

#include "Domains/Performance/Allocate/McpBudgetAllocateGather.h"

#include "Components/StaticMeshComponent.h"
#include "Domains/Perception/McpPerception.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "StaticMeshResources.h"
#include "TextureResource.h"
#if !MCP_HAS_MESH_UV_CHANNEL_INFO_HEADER
#include "Components.h"
#else
#include "MeshUVChannelInfo.h"
#endif

namespace McpBudgetAllocate
{
namespace
{
// The slot's share of the mesh's first LOD triangles (an even share when the render data is not built).
double SlotShare(const UStaticMesh& Mesh, int32 Slot, int32 Slots)
{
	const FStaticMeshRenderData* Render = Mesh.GetRenderData();
	if (!Render || Render->LODResources.IsEmpty())
	{
		return 1.0 / FMath::Max(1, Slots);
	}
	double Mine = 0.0, All = 0.0;
	for (const FStaticMeshSection& Section : Render->LODResources[0].Sections)
	{
		All += Section.NumTriangles;
		Mine += Section.MaterialIndex == Slot ? Section.NumTriangles : 0;
	}
	return All > 0.0 ? Mine / All : 1.0 / FMath::Max(1, Slots);
}

// The material's finest sampling of the texture: its scale and UV channel (1 and channel 0 when it holds no data).
void SamplingOf(const UMaterialInterface& Material, const UTexture& Texture, double& OutScale, int32& OutChannel)
{
	OutScale = 1.0;
	OutChannel = 0;
	int32 Lower = 0, Upper = -1;
	bool bFound = false;
	if (!Material.FindTextureStreamingDataIndexRange(Texture.GetFName(), Lower, Upper))
	{
		return;
	}
	for (int32 Entry = Lower; Entry <= Upper; ++Entry)
	{
		const FMaterialTextureInfo& Info = Material.GetTextureStreamingData()[Entry];
		if (Info.IsValid() && (!bFound || Info.SamplingScale > OutScale))
		{
			bFound = true;
			OutScale = Info.SamplingScale;
			OutChannel = FMath::Clamp(Info.UVChannelIndex, 0, MAX_TEXCOORDS - 1);
		}
	}
}

// Bytes of each mip as built for the running platform, from its size and pixel format's blocks (an editor's mips may
// sit in the derived data cache, their bulk data not loaded), and the built top mip's side (until the texture compiler
// finishes a texture just loaded, GetSizeX answers the engine's stand-in texture's size); false when it has no built data.
bool MipsOf(UTexture2D& Texture, TArray<double>& Out, int32& OutSide)
{
	const FTexturePlatformData* Data = Texture.GetPlatformData();
	if (!Data || Data->Mips.IsEmpty() || Data->PixelFormat == PF_Unknown)
	{
		return false;
	}
	OutSide = FMath::Max(Data->SizeX, Data->SizeY);
	const FPixelFormatInfo& Format = GPixelFormats[Data->PixelFormat];
	for (const FTexture2DMipMap& Mip : Data->Mips)
	{
		const double Blocks = double(FMath::DivideAndRoundUp(int32(Mip.SizeX), int32(Format.BlockSizeX))) * FMath::DivideAndRoundUp(int32(Mip.SizeY), int32(Format.BlockSizeY));
		Out.Add(Blocks * Format.BlockBytes * FMath::Max(1, int32(Mip.SizeZ)));
	}
	return Out[0] > 0.0;
}
} // namespace

FGathering IndexOf(const FProblem& Problem)
{
	FGathering Out;
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		Out.TextureAt.Add(Problem.Textures[At].Texture.Get(), At);
	}
	for (int32 At = 0; At < Problem.Materials.Num(); ++At)
	{
		Out.MaterialAt.Add(Problem.Materials[At].Material.Get(), At);
	}
	return Out;
}

int32 MaterialOf(FGathering& Gathering, FProblem& Problem, UMaterialInterface& Material)
{
	if (const int32* Found = Gathering.MaterialAt.Find(&Material))
	{
		return *Found;
	}
	FMaterial Entry;
	Entry.Material = &Material;
	Entry.Path = Material.GetPathName();
	Entry.Blend = int32(Material.GetBlendMode());
	Entry.Shading = int32(Material.GetShadingModels().GetShadingModelField());
	Entry.bTwoSided = Material.IsTwoSided();
	for (UTexture* Used : McpPerception::UsedTexturesOf(&Material))
	{
		UTexture2D* Texture = Cast<UTexture2D>(Used);
		if (!Texture || Gathering.Unbuilt.Contains(Texture))
		{
			continue;
		}
		int32* At = Gathering.TextureAt.Find(Texture);
		if (!At)
		{
			FTexture Built;
			if (!MipsOf(*Texture, Built.MipBytes, Built.Side))
			{
				Gathering.Unbuilt.Add(Texture);
				continue;
			}
			Built.Texture = Texture;
			Built.Path = Texture->GetPathName();
			Built.LODBias = Texture->LODBias;
#if WITH_EDITORONLY_DATA
			Built.Content = Texture->Source.GetId();
#endif
			At = &Gathering.TextureAt.Add(Texture, Problem.Textures.Add(MoveTemp(Built)));
		}
		Entry.Textures.AddUnique(*At);
	}
	return Gathering.MaterialAt.Add(&Material, Problem.Materials.Add(MoveTemp(Entry)));
}

bool SlotSurface(FGathering& Gathering, FSight& Sight, const UStaticMeshComponent& Component, int32 Slot, double& OutArea, TArray<FVector2f>& OutNeeds)
{
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	const FMeshUVChannelInfo* Uv = Mesh ? Mesh->GetUVChannelData(Slot) : nullptr;
	if (!Uv || !Uv->bInitialized)
	{
		return false;
	}
	const double Scale = Component.GetComponentTransform().GetMaximumAxisScale();
	const FVector Size = Component.Bounds.BoxExtent * 2.0 / 100.0; // metres
	const double Box = 2.0 * (Size.X * Size.Y + Size.Y * Size.Z + Size.Z * Size.X);
	const FSurface& Surface = SurfaceOf(*Mesh, Gathering.Surfaces);
	const double Covered = Surface.SlotAreas.IsValidIndex(Slot) ? Surface.SlotAreas[Slot] * Scale * Scale : 0.0;
	OutArea = Covered > 0.0 ? Covered : Box * SlotShare(*Mesh, Slot, Component.GetNumMaterials());
	OutNeeds.Reset();
	if (!Sight.Views.IsEmpty())
	{
		double Seen = 0.0;
		OutNeeds = NeedsOf(Sight, Component, Surface, Slot, OutArea, Seen);
		OutArea = Seen; // the area wanting anything: what the views see
	}
	return true;
}

void AddUses(FProblem& Problem, const UStaticMeshComponent& Component, int32 Slot, int32 MaterialAt, double Area, const TArray<FVector2f>& Needs, int32 Group, int32 Candidate)
{
	const FMaterial& Entry = Problem.Materials[MaterialAt];
	const UMaterialInterface* Material = Entry.Material.Get();
	const FMeshUVChannelInfo* Uv = Component.GetStaticMesh() ? Component.GetStaticMesh()->GetUVChannelData(Slot) : nullptr;
	const double Scale = Component.GetComponentTransform().GetMaximumAxisScale();
	if (!Material || !Uv || Scale <= 0.0)
	{
		return;
	}
	for (const int32 At : Entry.Textures)
	{
		FTexture& Texture = Problem.Textures[At];
		double Sampling = 1.0;
		int32 Channel = 0;
		if (const UTexture2D* Asset = Texture.Texture.Get())
		{
			SamplingOf(*Material, *Asset, Sampling, Channel);
		}
		const double Density = Uv->LocalUVDensities[Channel];
		if (Density > 0.0)
		{
			FUse& Use = Texture.Uses.AddDefaulted_GetRef();
			Use.AreaM2 = Area;
			Use.PerMetre = 100.0 * Texture.Side * Sampling / (Density * Scale);
			Use.Needs = Needs;
			Use.Group = Group;
			Use.Candidate = Candidate;
		}
	}
}

void Gather(UWorld* World, FSight& Sight, FProblem& Problem, int32& OutNotBuilt)
{
	FGathering Gathering;
	TMap<TTuple<const UStaticMesh*, int32, int32>, int32> GroupAt;
	TSet<const UPrimitiveComponent*> Judged;
	TSet<const UMaterialInterface*> Held; // drawn where no pick reaches: their textures stay referenced
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		TInlineComponentArray<UStaticMeshComponent*> Components(*It);
		for (UStaticMeshComponent* Component : Components)
		{
			UStaticMesh* Mesh = Component->GetStaticMesh();
			if (!Mesh || Component->GetComponentTransform().GetMaximumAxisScale() <= 0.0 || !Component->IsVisible())
			{
				continue;
			}
			Judged.Add(Component);
			for (int32 Slot = 0; Slot < Component->GetNumMaterials(); ++Slot)
			{
				UMaterialInterface* Material = Component->GetMaterial(Slot);
				double Area = 0.0;
				TArray<FVector2f> Needs;
				if (!Material || !SlotSurface(Gathering, Sight, *Component, Slot, Area, Needs))
				{
					Held.Add(Material);
					continue;
				}
				const int32 MaterialAt = MaterialOf(Gathering, Problem, *Material);
				Problem.Materials[MaterialAt].SeenM2 += Area;
				int32& GroupIndex = GroupAt.FindOrAdd(MakeTuple(Mesh, Slot, MaterialAt), INDEX_NONE);
				if (GroupIndex == INDEX_NONE)
				{
					GroupIndex = Problem.Groups.AddDefaulted();
					Problem.Groups[GroupIndex].Mesh = Mesh;
					Problem.Groups[GroupIndex].Slot = Slot;
					Problem.Groups[GroupIndex].Candidates = {MaterialAt};
					Problem.Groups[GroupIndex].SwapLoss = {0.0};
				}
				FSlotGroup& Group = Problem.Groups[GroupIndex];
				Group.Components.Add(Component);
				Group.SeenM2 += Area;
				TArray<TWeakObjectPtr<UMaterialInterface>>& Overrides = Group.Overrides.AddDefaulted_GetRef();
				for (const auto& Override : Component->OverrideMaterials)
				{
					Overrides.Add(Override.Get());
				}
				AddUses(Problem, *Component, Slot, MaterialAt, Area, Needs, GroupIndex, 0);
			}
		}
	}
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		TInlineComponentArray<UPrimitiveComponent*> Others(*It);
		for (const UPrimitiveComponent* Other : Others)
		{
			TArray<UMaterialInterface*> Materials;
			if (!Judged.Contains(Other))
			{
				Other->GetUsedMaterials(Materials);
				for (const UMaterialInterface* Material : Materials)
				{
					Held.Add(Material);
				}
			}
		}
	}
	for (const UMaterialInterface* Material : Held)
	{
		for (UTexture* Used : Material ? McpPerception::UsedTexturesOf(Material) : TArray<UTexture*>())
		{
			if (const int32* At = Gathering.TextureAt.Find(Cast<UTexture2D>(Used)))
			{
				Problem.Textures[*At].bPinned = true;
			}
		}
	}
	OutNotBuilt = Gathering.Unbuilt.Num();
}
} // namespace McpBudgetAllocate

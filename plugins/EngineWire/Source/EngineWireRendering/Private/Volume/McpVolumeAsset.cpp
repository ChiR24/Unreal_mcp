// Copyright (c) 2025 EngineWire Contributors
//
// Sparse volume textures as the engine holds them. A frame is read from its built resources: the page topology (the
// occupied 16^3 tiles at each mip), its voxel bounds and formats; resident, each tile takes 18^3 voxels (a border of
// one) in the GPU tile pool. A volume is written as the OpenVDB importer and Niagara's baker write one: frames made
// from dense voxels, cropped to the pages they hold and shifted so the sequence's bounds start at the origin, appended
// between BeginInitialize and EndInitialize.

#include "Volume/McpVolume.h"

#if MCP_HAS_SPARSE_VOLUME
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Components/HeterogeneousVolumeComponent.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Engine/World.h"
#include "Factories/MaterialInstanceConstantFactoryNew.h"
#include "HAL/IConsoleManager.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "SparseVolumeTexture/SparseVolumeTextureData.h"

namespace McpVolume
{
namespace
{
constexpr double VoxelsPerPaddedTile = 18.0 * 18.0 * 18.0;

// The bounds [Min, Max) of the voxels a frame holds; Max is Min when it holds none.
void Bounds(const TArray<float>& Voxels, int32 Resolution, FIntVector& Min, FIntVector& Max)
{
	Min = FIntVector(Resolution);
	Max = FIntVector::ZeroValue;
	for (int32 Index = 0; Index < Voxels.Num(); ++Index)
	{
		if (Voxels[Index] > 0.f)
		{
			const FIntVector At(Index % Resolution, (Index / Resolution) % Resolution, Index / (Resolution * Resolution));
			Min = Lower(Min, At);
			Max = Upper(Max, At + FIntVector(1));
		}
	}
	Max = Upper(Max, Min);
}
} // namespace

bool ReadSequence(UStreamableSparseVolumeTexture& Texture, FSequence& Out)
{
	Out.Resolution = Texture.GetVolumeResolution();
	Out.Mips = Texture.GetNumMipLevels();
	const EPixelFormat FormatA = Texture.GetFormat(0), FormatB = Texture.GetFormat(1);
	Out.FormatA = FormatA == PF_Unknown ? FString() : GPixelFormats[FormatA].Name;
	Out.FormatB = FormatB == PF_Unknown ? FString() : GPixelFormats[FormatB].Name;
	Out.BytesPerVoxel = (FormatA == PF_Unknown ? 0 : GPixelFormats[FormatA].BlockBytes) + (FormatB == PF_Unknown ? 0 : GPixelFormats[FormatB].BlockBytes);
	Out.bFullPrecision = FormatA == PF_R32_FLOAT || FormatA == PF_G32R32F || FormatA == PF_A32B32G32R32F
		|| FormatB == PF_R32_FLOAT || FormatB == PF_G32R32F || FormatB == PF_A32B32G32R32F;
	Out.PoolFactor = Texture.StreamingPoolSizeFactor;
	Out.Frames.Reset();
	for (int32 Index = 0; Index < Texture.GetNumFrames(); ++Index)
	{
		USparseVolumeTextureFrame* Frame = Texture.GetFrame(Index);
		const UE::SVT::FResources* Resources = Frame ? Frame->GetResources() : nullptr;
		if (!Resources)
		{
			return false;
		}
		FFrame& Row = Out.Frames.AddDefaulted_GetRef();
		const UE::SVT::FHeader& Header = Resources->Header;
		Row.Min = Header.VirtualVolumeAABBMin;
		Row.Max = Upper(Header.VirtualVolumeAABBMax, Header.VirtualVolumeAABBMin);
		Row.Pages = Resources->Topology.MipInfo.IsEmpty() ? 0 : static_cast<int32>(Resources->Topology.MipInfo[0].PageCount);
		Row.AllPages = static_cast<int32>(Resources->Topology.NumPages());
		Row.Bytes = Row.AllPages * VoxelsPerPaddedTile * Out.BytesPerVoxel;
	}
	return true;
}

FPlayer ReadPlayer(AActor& Actor)
{
	FPlayer Out;
	Out.Actor = Actor.GetActorLabel();
	Out.Scale = Actor.GetActorScale3D();
	const IConsoleVariable* Renderer = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HeterogeneousVolumes"));
	Out.bRendererOn = !Renderer || Renderer->GetInt() != 0;
	const UHeterogeneousVolumeComponent* Player = Actor.FindComponentByClass<UHeterogeneousVolumeComponent>();
	if (!Player)
	{
		return Out;
	}
	Out.Resolution = Player->VolumeResolution;
	Out.StartFrame = Player->StartFrame;
	Out.EndFrame = Player->EndFrame;
	Out.FrameRate = Player->FrameRate;
	Out.StepFactor = Player->StepFactor;
	Out.bPlaying = Player->bPlaying;
	UMaterialInterface* Material = Player->GetMaterial(0);
	const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
	Out.bVolumeMaterial = Base && Base->MaterialDomain == MD_Volume;
	TArray<FMaterialParameterInfo> Infos;
	TArray<FGuid> Ids;
	if (Out.bVolumeMaterial)
	{
		Material->GetAllSparseVolumeTextureParameterInfo(Infos, Ids);
	}
	USparseVolumeTexture* Sampled = nullptr;
	if (!Infos.IsEmpty() && Material->GetSparseVolumeTextureParameterValue(Infos[0], Sampled) && Sampled)
	{
		// A material may hold one frame of a sequence; the sequence is its outer.
		UObject* Owner = Sampled->IsA<USparseVolumeTextureFrame>() ? Sampled->GetOuter() : Sampled;
		Out.MaterialVolume = Owner->GetPathName();
	}
	return Out;
}

UStreamableSparseVolumeTexture* WriteVolume(const FString& Package, EShape Shape, int32 Resolution, int32 Frames, int32 Seed, double Strength, FString& Error)
{
	TArray<FIntVector> Mins, Maxes;
	FIntVector Origin(Resolution);
	for (int32 Frame = 0; Frame < Frames; ++Frame)
	{
		Bounds(Density(Shape, Resolution, Frame, Frames, Seed, Strength), Resolution, Mins.AddDefaulted_GetRef(), Maxes.AddDefaulted_GetRef());
		Origin = Maxes.Last() == Mins.Last() ? Origin : Lower(Origin, Mins.Last());
	}
	Origin = Lower(Origin, FIntVector(Resolution - 1));
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	FString Unique, Name;
	Tools.CreateUniqueAssetName(Package, TEXT(""), Unique, Name);
	UPackage* Outer = CreatePackage(*Unique);
	UStreamableSparseVolumeTexture* Texture = Frames > 1
		? static_cast<UStreamableSparseVolumeTexture*>(NewObject<UAnimatedSparseVolumeTexture>(Outer, *Name, RF_Public | RF_Standalone | RF_Transactional))
		: NewObject<UStaticSparseVolumeTexture>(Outer, *Name, RF_Public | RF_Standalone | RF_Transactional);
	if (!Texture->BeginInitialize(Frames))
	{
		Error = TEXT("The sparse volume texture would not begin initializing.");
		return nullptr;
	}
	for (int32 Frame = 0; Frame < Frames; ++Frame)
	{
		const TArray<float> Voxels = Density(Shape, Resolution, Frame, Frames, Seed, Strength);
		// A frame's bounds start on a page (16 voxels): CreateFromDense reads its rows from the page start, before the
		// data when the bounds start inside a page. An empty frame keeps one page of zeros at the origin: a frame needs bounds.
		const bool bEmpty = Maxes[Frame] == Mins[Frame];
		const FIntVector Start = bEmpty ? FIntVector::ZeroValue : ((Mins[Frame] - Origin) / 16) * 16;
		const FIntVector Size = bEmpty ? FIntVector(16) : Maxes[Frame] - Origin - Start;
		TArray64<uint8> Dense;
		Dense.SetNumZeroed(static_cast<int64>(Size.X) * Size.Y * Size.Z * sizeof(FFloat16));
		FFloat16* Out = reinterpret_cast<FFloat16*>(Dense.GetData());
		for (int32 Z = 0; Z < Size.Z && !bEmpty; ++Z)
		{
			for (int32 Y = 0; Y < Size.Y; ++Y)
			{
				for (int32 X = 0; X < Size.X; ++X)
				{
					const FIntVector At = Origin + Start + FIntVector(X, Y, Z);
					const bool bInside = At.X < Resolution && At.Y < Resolution && At.Z < Resolution;
					Out[(static_cast<int64>(Z) * Size.Y + Y) * Size.X + X] = FFloat16(bInside ? Voxels[(At.Z * Resolution + At.Y) * Resolution + At.X] : 0.f);
				}
			}
		}
		UE::SVT::FTextureDataCreateInfo Info;
		Info.VirtualVolumeAABBMin = Start;
		Info.VirtualVolumeAABBMax = Start + Size;
		Info.AttributesFormats[0] = PF_R16F;
		UE::SVT::FTextureData Data;
		if (!Data.CreateFromDense(Info, TArrayView64<uint8>(Dense.GetData(), Dense.Num()), TArrayView64<uint8>()) || !Texture->AppendFrame(Data, FTransform::Identity))
		{
			Error = FString::Printf(TEXT("Frame %d of the volume could not be built."), Frame);
			return nullptr;
		}
	}
	if (!Texture->EndInitialize())
	{
		Error = TEXT("The sparse volume texture would not finish initializing.");
		return nullptr;
	}
	// A change notice recaches every frame: builds its pages (into the DDC) and its render resources.
	Texture->PostEditChange();
	FAssetRegistryModule::AssetCreated(Texture);
	Texture->MarkPackageDirty();
	return Texture;
}

AActor* PlaceVolume(UStreamableSparseVolumeTexture& Texture, const FVector& Location, double VoxelSize, double FrameRate, FString& Error)
{
	UMaterialInterface* Parent = Cast<UMaterialInterface>(UEditorAssetLibrary::LoadAsset(TEXT("/Engine/EngineMaterials/SparseVolumeMaterial")));
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	TArray<FMaterialParameterInfo> Infos;
	TArray<FGuid> Ids;
	if (Parent)
	{
		Parent->GetAllSparseVolumeTextureParameterInfo(Infos, Ids);
	}
	if (!World || Infos.IsEmpty())
	{
		Error = World ? TEXT("The engine's SparseVolumeMaterial (/Engine/EngineMaterials) has no sparse volume parameter to set.") : TEXT("No editor world to place the volume in.");
		return nullptr;
	}
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	FString Unique, Name;
	Tools.CreateUniqueAssetName(Texture.GetPackage()->GetName() + TEXT("_MI"), TEXT(""), Unique, Name);
	UMaterialInstanceConstantFactoryNew* Factory = NewObject<UMaterialInstanceConstantFactoryNew>();
	Factory->InitialParent = Parent;
	UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Tools.CreateAsset(Name, FPackageName::GetLongPackagePath(Unique), UMaterialInstanceConstant::StaticClass(), Factory));
	if (!Instance)
	{
		Error = TEXT("The volume's material instance could not be made.");
		return nullptr;
	}
	Instance->SetSparseVolumeTextureParameterValueEditorOnly(Infos[0], &Texture);
	Instance->PostEditChange();
	UEditorAssetLibrary::SaveLoadedAsset(Instance, false);
	AActor* Actor = World->SpawnActor<AActor>(AHeterogeneousVolume::StaticClass(), FTransform(FRotator::ZeroRotator, Location, FVector(VoxelSize)));
	UHeterogeneousVolumeComponent* Player = Actor ? Actor->FindComponentByClass<UHeterogeneousVolumeComponent>() : nullptr;
	if (!Player)
	{
		Error = TEXT("The Heterogeneous Volume could not be placed.");
		return nullptr;
	}
	Actor->SetActorLabel(Texture.GetName());
	Player->SetMaterial(0, Instance);
	Player->SetFrameRate(static_cast<float>(FrameRate));
	Player->SetLooping(true);
	Player->SetPlaying(Texture.GetNumFrames() > 1);
	Actor->MarkPackageDirty();
	return Actor;
}
} // namespace McpVolume
#endif // MCP_HAS_SPARSE_VOLUME

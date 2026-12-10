// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBakeRequest.h"

#include "Engine/Texture2D.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/Package.h"

namespace McpBake
{
namespace
{
enum class EEncoding : uint8 { Vector, Signed16, Unit8, Signed8, Srgb };

struct FMap
{
	const TCHAR* Name;
	FBakeImage FTileMaps::*Image;
	EEncoding Encoding;
};

constexpr FMap MapTable[] = {
	{TEXT("Normal"), &FTileMaps::Normal, EEncoding::Vector}, {TEXT("AO"), &FTileMaps::Ao, EEncoding::Unit8}, {TEXT("Curvature"), &FTileMaps::Curvature, EEncoding::Signed8},
	{TEXT("BentNormal"), &FTileMaps::Bent, EEncoding::Vector}, {TEXT("Height"), &FTileMaps::Height, EEncoding::Signed16}, {TEXT("ID"), &FTileMaps::Id, EEncoding::Srgb},
	{TEXT("BaseColor"), &FTileMaps::Color, EEncoding::Srgb},
};

ETextureSourceFormat FormatOf(EEncoding E)
{
	return E == EEncoding::Signed16 ? TSF_G16 : (E == EEncoding::Unit8 || E == EEncoding::Signed8) ? TSF_G8 : TSF_BGRA8;
}

uint8 Byte(double V01) { return uint8(FMath::Clamp(FMath::RoundToInt32(V01 * 255.0), 0, 255)); }

/** The tile's texels as the source format's bytes; Range scales signed maps (value Range maps to 1). */
TArray<uint8> Encode(const FBakeImage& Image, EEncoding E, double Range)
{
	TArray<uint8> Out;
	const int32 N = Image.W * Image.H;
	for (int32 I = 0; I < N; ++I)
	{
		const float* V = &Image.Data[I * Image.C];
		if (E == EEncoding::Vector) Out.Append({Byte(V[2] * 0.5 + 0.5), Byte(V[1] * 0.5 + 0.5), Byte(V[0] * 0.5 + 0.5), 255});
		else if (E == EEncoding::Srgb)
		{
			const FColor C = FLinearColor(V[0], V[1], V[2]).ToFColorSRGB();
			Out.Append({C.B, C.G, C.R, 255});
		}
		else if (E == EEncoding::Unit8) Out.Add(Byte(V[0]));
		else if (E == EEncoding::Signed8) Out.Add(Byte(0.5 + 0.5 * V[0] / Range));
		else
		{
			const uint16 H = uint16(FMath::Clamp(FMath::RoundToInt32((0.5 + 0.5 * V[0] / Range) * 65535.0), 0, 65535));
			Out.Append({uint8(H & 0xff), uint8(H >> 8)});
		}
	}
	return Out;
}

/** The bytes back to linear values, inverting Encode. */
FBakeImage Decode(const TArray64<uint8>& Bytes, int32 R, int32 C, EEncoding E, double Range)
{
	FBakeImage Out;
	Out.Init(R, R, C);
	for (int32 I = 0; I < R * R; ++I)
	{
		float* V = &Out.Data[I * C];
		if (E == EEncoding::Vector)
			for (int32 K = 0; K < 3; ++K) V[K] = float(Bytes[I * 4 + 2 - K] / 255.0 * 2.0 - 1.0);
		else if (E == EEncoding::Srgb)
		{
			const FLinearColor L = FLinearColor::FromSRGBColor(FColor(Bytes[I * 4 + 2], Bytes[I * 4 + 1], Bytes[I * 4], 255));
			V[0] = L.R, V[1] = L.G, V[2] = L.B;
		}
		else if (E == EEncoding::Unit8) V[0] = float(Bytes[I] / 255.0);
		else if (E == EEncoding::Signed8) V[0] = float((Bytes[I] / 255.0 - 0.5) * 2.0 * Range);
		else V[0] = float(((Bytes[I * 2] | (Bytes[I * 2 + 1] << 8)) / 65535.0 - 0.5) * 2.0 * Range);
	}
	return Out;
}
} // namespace

bool CheckTexturePaths(const FString& Folder, const FString& Base, bool bBaseColor, FString& Why, FString& Code)
{
	for (const FMap& Map : MapTable)
	{
		if (Map.Image == &FTileMaps::Color && !bBaseColor) continue;
		UObject* Existing = nullptr;
		if (!McpCheckOwnOutputPath(Folder / FString::Printf(TEXT("T_%s_%s"), *Base, Map.Name), UTexture2D::StaticClass(), nullptr, Existing, Why, Code)) return false;
	}
	return true;
}

bool WriteTextures(const TArray<FTileMaps>& Tiles, const FString& Folder, const FString& Base, double HeightRange, double CurvatureScale, TArray<UTexture2D*>& OutTextures,
	TArray<TArray<FBakeImage>>& OutStored, FString& Why)
{
	const int32 R = Tiles[0].Normal.W;
	for (const FMap& Map : MapTable)
	{
		if ((Tiles[0].*Map.Image).W == 0) continue; // a map this bake was not asked for (BaseColor without slot colours)
		const FString Name = FString::Printf(TEXT("T_%s_%s"), *Base, Map.Name), Path = Folder / Name;
		const double Range = Map.Encoding == EEncoding::Signed16 ? HeightRange : CurvatureScale;
		UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Texture && FPackageName::DoesPackageExist(Path))
		{
			Why = FString::Printf(TEXT("%s holds an asset that is not a texture; it is not replaced"), *Path);
			return false;
		}
		FString Code;
		UPackage* Package = Texture ? Texture->GetOutermost() : McpCreatePackageForNewAsset(Path, Why, Code);
		if (!Package) return false;
		if (!Texture) Texture = NewObject<UTexture2D>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
		Texture->PreEditChange(nullptr);
		const ETextureSourceFormat Format = FormatOf(Map.Encoding);
		TArray<TArray<uint8>> Data;
		TArray<const uint8*> Pointers;
		TArray<FTextureSourceBlock> Blocks;
		for (int32 T = 0; T < Tiles.Num(); ++T)
		{
			Data.Add(Encode(Tiles[T].*Map.Image, Map.Encoding, Range));
			FTextureSourceBlock& Block = Blocks.AddDefaulted_GetRef();
			Block.BlockX = T;
			Block.BlockY = 0;
			Block.SizeX = Block.SizeY = R;
			Block.NumSlices = Block.NumMips = 1;
		}
		for (const TArray<uint8>& D : Data) Pointers.Add(D.GetData());
		// One block per UDIM tile (1001 at block 0, 1002 at block 1, ...); several blocks stream as a virtual texture.
		if (Tiles.Num() == 1) Texture->Source.Init(R, R, 1, 1, Format, Pointers[0]);
		else Texture->Source.InitBlocked(&Format, Blocks.GetData(), 1, Blocks.Num(), Pointers.GetData());
		Texture->VirtualTextureStreaming = Tiles.Num() > 1;
		const bool bVector = Map.Encoding == EEncoding::Vector;
		Texture->CompressionSettings = bVector ? TC_Normalmap : Map.Encoding == EEncoding::Srgb ? TC_Default : TC_Grayscale;
		Texture->SRGB = Map.Encoding == EEncoding::Srgb;
		Texture->LODGroup = bVector ? TEXTUREGROUP_WorldNormalMap : TEXTUREGROUP_World;
		Texture->PostEditChange();
		Texture->MarkPackageDirty();
		if (!McpSafeOperations::McpSafeAssetSave(Texture))
		{
			Why = FString::Printf(TEXT("%s could not be saved"), *Path);
			return false;
		}
		OutTextures.Add(Texture);
		// The stored source read back, block by block.
		TArray<FBakeImage>& Stored = OutStored.AddDefaulted_GetRef();
		for (int32 T = 0; T < Texture->Source.GetNumBlocks(); ++T)
		{
			TArray64<uint8> Bytes;
			if (!Texture->Source.GetMipData(Bytes, T, 0, 0) || Bytes.Num() < int64(R) * R * (Format == TSF_BGRA8 ? 4 : Format == TSF_G16 ? 2 : 1))
			{
				Why = FString::Printf(TEXT("%s block %d could not be read back"), *Path, T);
				return false;
			}
			Stored.Add(Decode(Bytes, R, (Tiles[0].*Map.Image).C, Map.Encoding, Range));
		}
	}
	return true;
}
} // namespace McpBake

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

int32 BytesPerTexel(EEncoding E) { return E == EEncoding::Signed16 ? 2 : (E == EEncoding::Unit8 || E == EEncoding::Signed8) ? 1 : 4; }

const FMap& MapOf(EBakeMap Map) { return MapTable[int32(Map)]; }
} // namespace

const FBakeImage& MapImage(const FTileMaps& M, EBakeMap Map) { return M.*MapOf(Map).Image; }

TArray<uint8> EncodeMap(EBakeMap Map, const FBakeImage& Image, double Range, const std::atomic<bool>* Stop)
{
	const EEncoding E = MapOf(Map).Encoding;
	TArray<uint8> Out;
	const int32 N = Image.W * Image.H;
	Out.Reserve(N * BytesPerTexel(E));
	for (int32 I = 0; I < N; ++I)
	{
		if (I % 65536 == 0 && Stop && Stop->load(std::memory_order_relaxed)) return TArray<uint8>();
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

void DecodeTexel(EBakeMap Map, const uint8* Bytes, double Range, float* V)
{
	const EEncoding E = MapOf(Map).Encoding;
	if (E == EEncoding::Vector)
		for (int32 K = 0; K < 3; ++K) V[K] = float(Bytes[2 - K] / 255.0 * 2.0 - 1.0);
	else if (E == EEncoding::Srgb)
	{
		const FLinearColor L = FLinearColor::FromSRGBColor(FColor(Bytes[2], Bytes[1], Bytes[0], 255));
		V[0] = L.R, V[1] = L.G, V[2] = L.B;
	}
	else if (E == EEncoding::Unit8) V[0] = float(Bytes[0] / 255.0);
	else if (E == EEncoding::Signed8) V[0] = float((Bytes[0] / 255.0 - 0.5) * 2.0 * Range);
	else V[0] = float(((Bytes[0] | (Bytes[1] << 8)) / 65535.0 - 0.5) * 2.0 * Range);
}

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

FString TextureAt(const FString& Folder, const FString& Base, bool bBaseColor, const FString& Package)
{
	for (const FMap& Map : MapTable)
		if ((Map.Image != &FTileMaps::Color || bBaseColor) && (Folder / FString::Printf(TEXT("T_%s_%s"), *Base, Map.Name)).Equals(Package, ESearchCase::IgnoreCase)) return Map.Name;
	return FString();
}

bool WriteTextures(FBakeStream& Stream, const FString& Folder, const FString& Base, TArray<UTexture2D*>& OutTextures, int32& OutBad, FString& Why)
{
	const int32 R = Stream.Resolution;
	OutBad = 0;
	for (int32 Index = 0; Index < BakeMapCount; ++Index)
	{
		const FMap& Map = MapTable[Index];
		TArray<TArray<uint8>>& Encoded = Stream.Blocks[Index];
		if (Encoded.Num() == 0) continue; // a map this bake was not asked for (BaseColor without slot colours)
		const FString Name = FString::Printf(TEXT("T_%s_%s"), *Base, Map.Name), Path = Folder / Name;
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
		TArray<const uint8*> Pointers;
		TArray<FTextureSourceBlock> Blocks;
		for (int32 T = 0; T < Encoded.Num(); ++T)
		{
			Pointers.Add(Encoded[T].GetData());
			FTextureSourceBlock& Block = Blocks.AddDefaulted_GetRef();
			Block.BlockX = T;
			Block.BlockY = 0;
			Block.SizeX = Block.SizeY = R;
			Block.NumSlices = Block.NumMips = 1;
		}
		// One block per UDIM tile (1001 at block 0, 1002 at block 1, ...); several blocks stream as a virtual texture.
		if (Encoded.Num() == 1) Texture->Source.Init(R, R, 1, 1, Format, Pointers[0]);
		else Texture->Source.InitBlocked(&Format, Blocks.GetData(), 1, Blocks.Num(), Pointers.GetData());
		Texture->VirtualTextureStreaming = Encoded.Num() > 1;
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
		// The stored source read back block by block: every block there, holding the bytes encoded (the decode of
		// those bytes was proved as each tile was baked). A missing block, or one read back with other bytes, counts
		// against the stored rule; a block there that cannot be read back whole stops the write, also after an earlier
		// block of the map read back with other bytes. The map's blocks are freed once compared.
		const int32 Stored = Texture->Source.GetNumBlocks();
		bool bSame = Stored == Encoded.Num();
		const int64 Needed = int64(R) * R * BytesPerTexel(Map.Encoding);
		for (int32 T = 0; T < FMath::Min(Stored, Encoded.Num()); ++T)
		{
			TArray64<uint8> Bytes;
			if (!Texture->Source.GetMipData(Bytes, T, 0, 0) || Bytes.Num() < Needed)
			{
				Why = FString::Printf(TEXT("%s was saved, but its block %d (UDIM %d) could not be read back whole (%lld of %lld bytes); the maps before it were written and saved, the ones after it were not"),
					*Path, T, 1001 + T, int64(Bytes.Num()), Needed);
				return false;
			}
			bSame = bSame && FMemory::Memcmp(Bytes.GetData(), Encoded[T].GetData(), Encoded[T].Num()) == 0;
		}
		OutBad += bSame ? 0 : 1;
		Encoded.Empty();
	}
	return true;
}
} // namespace McpBake

// Copyright (c) 2025 EngineWire Contributors
// A glass's own assets written as one, before the level is changed, and put back as they were on a later refusal
// (McpGlass.h, FGlassAssets).
#include "Domains/Glass/McpGlass.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"

namespace McpGlass {
template <typename T> T *FGlassAssets::Take(const FString &Dir, const FString &AssetName, FString &OutWhy) {
  const FString PackageName = Dir / AssetName;
  if (T *Found = LoadObject<T>(nullptr, *(PackageName + TEXT(".") + AssetName), nullptr, LOAD_NoWarn | LOAD_Quiet)) {
    if (McpSafeOperations::McpPackageHasBackingFile(PackageName)) {
      HadFile.Add(Found);
    }
    // What it holds now, put back by Restore: an instance's parent and parameters, a texture's source and settings. Read
    // through UObject: T is one of the two kinds, and a cast between unrelated kinds does not compile cleanly.
    UObject *Object = Found;
    if (UMaterialInstanceConstant *Mi = Cast<UMaterialInstanceConstant>(Object)) {
      PutBack.Add([Mi, Parent = Mi->Parent, Scalars = Mi->ScalarParameterValues, Vectors = Mi->VectorParameterValues, Textures = Mi->TextureParameterValues] {
        Mi->Modify();
        Mi->SetParentEditorOnly(Parent);
        Mi->ScalarParameterValues = Scalars;
        Mi->VectorParameterValues = Vectors;
        Mi->TextureParameterValues = Textures;
        Mi->PostEditChange();
      });
    } else if (UTexture2D *Tex = Cast<UTexture2D>(Object)) {
      TArray64<uint8> Mips, Mip;
      int32 Read = 0; // the mips read, from the first: the source is put back with those
      for (; Read < Tex->Source.GetNumMips() && Tex->Source.GetMipData(Mip, Read); ++Read) {
        Mips.Append(Mip);
      }
      PutBack.Add([Tex, Mips, X = Tex->Source.GetSizeX(), Y = Tex->Source.GetSizeY(), N = Read, Format = Tex->Source.GetFormat(), bSrgb = bool(Tex->SRGB),
                   Compression = Tex->CompressionSettings, MipGen = Tex->MipGenSettings, AddressX = Tex->AddressX, AddressY = Tex->AddressY, Filter = Tex->Filter,
                   Group = Tex->LODGroup] {
        Tex->Modify();
        if (N > 0) {
          Tex->Source.Init(X, Y, 1, N, Format, Mips.GetData());
        }
        Tex->SRGB = bSrgb;
        Tex->CompressionSettings = Compression;
        Tex->MipGenSettings = MipGen;
        Tex->AddressX = AddressX;
        Tex->AddressY = AddressY;
        Tex->Filter = Filter;
        Tex->LODGroup = Group;
        Tex->PostEditChange();
        FTextureCompilingManager::Get().FinishCompilation({Tex});
      });
    }
    return Found;
  }
  FString Code;
  UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
  T *Fresh = Package ? NewObject<T>(Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
  if (Fresh) {
    FAssetRegistryModule::AssetCreated(Fresh);
    Made.Add(Fresh->GetPathName());
  }
  return Fresh;
}

bool FGlassAssets::Write(const FString &Dir, const FString &Name, UMaterial &GlassMaterial, UMaterial &Function, const FCaustic &Caustic, const FLinearColor &Transmittance,
                         FString &OutWhy) {
  const auto Instance = [&](const FString &AssetName, UMaterial &Parent) {
    UMaterialInstanceConstant *Mi = Take<UMaterialInstanceConstant>(Dir, AssetName, OutWhy);
    if (Mi) {
      Mi->Modify();
      if (Mi->Parent != &Parent) {
        Mi->SetParentEditorOnly(&Parent);
      }
    }
    return Mi;
  };
  Glass = Instance(TEXT("MI_Glass_") + Name, GlassMaterial);
  Texture = Glass ? Take<UTexture2D>(Dir, TEXT("T_Caustic_") + Name, OutWhy) : nullptr;
  for (const TCHAR *C : {TEXT("R"), TEXT("G"), TEXT("B")}) {
    Functions.Add(Texture ? Instance(FString::Printf(TEXT("MI_GlassCaustic_%s_%s"), *Name, C), Function) : nullptr);
  }
  if (!Glass || !Texture || Functions.Contains(nullptr)) {
    OutWhy = OutWhy.IsEmpty() ? FString::Printf(TEXT("the assets of glass %s could not be made in %s"), *Name, *Dir) : OutWhy;
    return false;
  }
  TArray<FFloat16Color> Texels;
  Texels.Reserve(Caustic.Share.Num());
  for (const FLinearColor &S : Caustic.Share) {
    Texels.Add(FFloat16Color(FLinearColor(S.R, S.G, S.B, 0)));
  }
  FTextureCompilingManager::Get().FinishCompilation({Texture}); // one just loaded may still be building
  Texture->Modify();
  Texture->Source.Init(Caustic.Texels, Caustic.Texels, 1, 1, TSF_RGBA16F, reinterpret_cast<const uint8 *>(Texels.GetData()));
  Texture->SRGB = false;
  Texture->CompressionSettings = TC_HDR;
  Texture->MipGenSettings = TMGS_NoMipmaps;
  Texture->AddressX = TA_Clamp;
  Texture->AddressY = TA_Clamp;
  Texture->Filter = TF_Bilinear;
  Texture->LODGroup = TEXTUREGROUP_Pixels2D; // never streamed or biased down: the light function reads every texel
  Texture->PostEditChange();
  FTextureCompilingManager::Get().FinishCompilation({Texture});
  WriteGlassParams(*Glass, Caustic.Index, Transmittance);
  Glass->PostEditChange();
  for (int32 C = 0; C < 3; ++C) {
    WriteCausticParams(*Functions[C], Caustic, *Texture, C);
    Functions[C]->PostEditChange();
  }
  return true;
}

bool FGlassAssets::Save(FString &OutWhy) {
  for (UObject *Asset : TArray<UObject *>{Texture, Glass, Functions[0], Functions[1], Functions[2]}) {
    if (!McpSafeOperations::McpSafeAssetSave(Asset)) {
      OutWhy = FString::Printf(TEXT("%s could not be saved"), *Asset->GetPathName());
      return false;
    }
  }
  return true;
}

TArray<FString> FGlassAssets::Restore() {
  TArray<FString> NotBack;
  for (const TFunction<void()> &Put : PutBack) {
    Put();
  }
  for (UObject *Asset : HadFile) {
    if (!McpSafeOperations::McpSafeAssetSave(Asset)) {
      NotBack.Add(FString::Printf(TEXT("%s (not saved again as it was)"), *Asset->GetOutermost()->GetName()));
    }
  }
  for (const FString &Path : Made) {
    if (!McpSafeOperations::McpDeleteAssetAndFile(Path)) {
      NotBack.Add(FString::Printf(TEXT("%s (made by this call, not deleted)"), *FPackageName::ObjectPathToPackageName(Path)));
    }
  }
  PutBack.Reset();
  HadFile.Reset();
  Made.Reset();
  return NotBack;
}
} // namespace McpGlass

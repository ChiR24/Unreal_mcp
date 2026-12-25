// Copyright (c) 2025 EngineWire Contributors
// The glass's two shared materials (thin translucent glass, the caustic light function), their kept instances and the
// caustic texture (McpGlass.h).
#include "Domains/Glass/McpGlass.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDotProduct.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialInstanceConstant.h"
#include "RenderUtils.h"
#include "ShaderCompiler.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

using McpSafeOperations::McpSafeAssetSave;

namespace McpGlass {
namespace {
// Bumped whenever a graph below changes: a parent saved by another build is rebuilt whole.
constexpr float GraphVersion = 6;
// The light function's default texture: outside the T_Caustic_<name> names a glass's own texture takes.
const TCHAR *const DarkName = TEXT("T_GlassNoCaustic");

template <typename T> T *Add(UMaterial &M, int32 X, int32 Y) {
  T *E = NewObject<T>(&M, NAME_None, RF_Transactional);
  E->MaterialExpressionEditorX = X;
  E->MaterialExpressionEditorY = Y;
  MCP_GET_MATERIAL_EXPRESSIONS(&M).Add(E);
  return E;
}
UMaterialExpressionScalarParameter *Scalar(UMaterial &M, const TCHAR *Name, float Default, int32 Y) {
  UMaterialExpressionScalarParameter *P = Add<UMaterialExpressionScalarParameter>(M, -600, Y);
  P->ParameterName = Name;
  P->DefaultValue = Default;
  return P;
}
UMaterialExpressionVectorParameter *Vector(UMaterial &M, const TCHAR *Name, const FLinearColor &Default, int32 Y) {
  UMaterialExpressionVectorParameter *P = Add<UMaterialExpressionVectorParameter>(M, -600, Y);
  P->ParameterName = Name;
  P->DefaultValue = Default;
  return P;
}

// 1 in the shadow pass and 0 elsewhere. The switch's class is not exported from the engine module: made by its path,
// its two inputs set by reflection.
UMaterialExpression *ShadowOnly(UMaterial &M, UMaterialExpression &Zero) {
  UClass *Switch = FSoftClassPath(TEXT("/Script/Engine.MaterialExpressionShadowReplace")).ResolveClass();
  UMaterialExpressionConstant *One = Add<UMaterialExpressionConstant>(M, -300, -400);
  One->R = 1;
  UMaterialExpression *E = Switch ? NewObject<UMaterialExpression>(&M, Switch, NAME_None, RF_Transactional) : nullptr;
  FStructProperty *Default = Switch ? FindFProperty<FStructProperty>(Switch, TEXT("Default")) : nullptr;
  FStructProperty *Shadow = Switch ? FindFProperty<FStructProperty>(Switch, TEXT("Shadow")) : nullptr;
  // FExpressionInput is reflected by a mirror (MaterialExpression.h): its struct is named ExpressionInput.
  const FName Input(TEXT("ExpressionInput"));
  if (!E || !Default || !Shadow || Default->Struct->GetFName() != Input || Shadow->Struct->GetFName() != Input) {
    return &Zero; // no shadow from the glass, which the audit's shadow check reports
  }
  E->MaterialExpressionEditorX = -150;
  E->MaterialExpressionEditorY = -350;
  MCP_GET_MATERIAL_EXPRESSIONS(&M).Add(E);
  Default->ContainerPtrToValuePtr<FExpressionInput>(E)->Connect(0, &Zero);
  Shadow->ContainerPtrToValuePtr<FExpressionInput>(E)->Connect(0, One);
  return E;
}

// Glass: no diffuse, specular from F0, refraction by the index, the transmittance colour through the thin-translucent
// output, its shadow cast as masked. Opacity is 0 when drawn: for thin translucency it is the coverage of an opaque layer
// laid over the glass (Substrate's conversion and the legacy blend both fade the transmittance to black as it rises), so
// at 1 the ball drew black wherever it stood. In the shadow pass it is 1 (ShadowPassSwitch): a masked shadow clips on
// opacity, and the sun is to be stopped whole by the glass, the light through it coming as the caustic lights alone.
// The glass's own coverage goes to the output's SurfaceCoverage where the engine has it, and is whole otherwise.
void BuildGlass(UMaterial &M) {
  M.MaterialDomain = MD_Surface;
  M.BlendMode = BLEND_Translucent;
#if MCP_HAS_SUBSTRATE_COLORED_TRANSMITTANCE
  // Under Substrate the plain translucent blend lets through a grey transmittance (the colour's average): only the
  // coloured one tints the background as the glass does (the engine's dual-source blending follows this blend there).
  if (Substrate::IsSubstrateEnabled()) {
    M.BlendMode = BLEND_TranslucentColoredTransmittance;
  }
#endif
  M.SetShadingModel(MSM_ThinTranslucent);
  M.TranslucencyLightingMode = TLM_SurfacePerPixelLighting;
  M.bCastDynamicShadowAsMasked = true;
  M.TwoSided = false;
  UMaterialExpressionConstant *Black = Add<UMaterialExpressionConstant>(M, -300, -300);
  Black->R = 0;
  MCP_GET_MATERIAL_INPUT(&M, BaseColor).Connect(0, Black);
  MCP_GET_MATERIAL_INPUT(&M, Metallic).Connect(0, Black);
  MCP_GET_MATERIAL_INPUT(&M, Specular).Connect(0, Scalar(M, TEXT("Specular"), 0.5f, -200));
  MCP_GET_MATERIAL_INPUT(&M, Roughness).Connect(0, Scalar(M, TEXT("Roughness"), 0.02f, -100));
  MCP_GET_MATERIAL_INPUT(&M, Opacity).Connect(0, ShadowOnly(M, *Black));
  MCP_GET_MATERIAL_INPUT(&M, Refraction).Connect(0, Scalar(M, TEXT("IOR"), 1.5f, 100));
  UMaterialExpressionThinTranslucentMaterialOutput *Thin = Add<UMaterialExpressionThinTranslucentMaterialOutput>(M, 0, 300);
  Thin->TransmittanceColor.Connect(0, Vector(M, TEXT("Transmittance"), FLinearColor::White, 300));
#if MCP_HAS_THIN_TRANSLUCENT_SURFACE_COVERAGE
  Thin->SurfaceCoverage.Connect(0, Scalar(M, TEXT("Coverage"), 1.f, 0));
#endif
}

// The light function: the world point projected along the sun onto the caustic plane, read from the caustic texture,
// one channel of it (Mask). The texture's edge texels are zero and it is clamped, so outside the grid there is none.
void BuildCaustic(UMaterial &M) {
  M.MaterialDomain = MD_LightFunction;
  UMaterialExpressionCustom *Uv = Add<UMaterialExpressionCustom>(M, -300, 0);
  Uv->OutputType = CMOT_Float2;
  Uv->Description = TEXT("EngineWire caustic plane");
  Uv->Code = TEXT("float3 D = P - Origin.rgb;\nreturn float2((dot(D, Ux.rgb) - Box.r) / Box.b, (dot(D, Vx.rgb) - Box.g) / Box.b);");
  Uv->Inputs.Empty();
  const auto In = [Uv](const TCHAR *Name, UMaterialExpression *From) {
    FCustomInput I;
    I.InputName = FName(Name);
    I.Input.Connect(0, From);
    Uv->Inputs.Add(I);
  };
  In(TEXT("P"), Add<UMaterialExpressionWorldPosition>(M, -600, -100));
  In(TEXT("Origin"), Vector(M, TEXT("Origin"), FLinearColor::Black, 0));
  In(TEXT("Ux"), Vector(M, TEXT("Ux"), FLinearColor(1, 0, 0), 100));
  In(TEXT("Vx"), Vector(M, TEXT("Vx"), FLinearColor(0, 1, 0), 200));
  In(TEXT("Box"), Vector(M, TEXT("Box"), FLinearColor(0, 0, 1), 300));
  UMaterialExpressionTextureSampleParameter2D *Tex = Add<UMaterialExpressionTextureSampleParameter2D>(M, -50, 0);
  Tex->ParameterName = TEXT("Caustic");
  Tex->Texture = LoadObject<UTexture2D>(nullptr, *(FString(Folder) / DarkName + TEXT(".") + DarkName));
  Tex->SamplerType = SAMPLERTYPE_LinearColor;
  Tex->Coordinates.Connect(0, Uv);
  UMaterialExpressionDotProduct *Pick = Add<UMaterialExpressionDotProduct>(M, 150, 0);
  Pick->A.Connect(0, Tex); // RGB
  Pick->B.Connect(0, Vector(M, TEXT("Mask"), FLinearColor(1, 0, 0), 400));
  MCP_GET_MATERIAL_INPUT(&M, EmissiveColor).Connect(0, Pick);
}

UMaterial *Parent(const TCHAR *Name, void (*Build)(UMaterial &), FString &OutWhy) {
  const FString PackageName = FString(Folder) / Name;
  UMaterial *M = LoadObject<UMaterial>(nullptr, *(PackageName + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
  float Version = -1;
  if (M) {
    if (M->GetOutermost()->IsDirty()) { OutWhy = TEXT("The existing material has unsaved changes."); return nullptr; }
    for (UMaterialExpression *E : MCP_GET_MATERIAL_EXPRESSIONS(M)) {
      const UMaterialExpressionScalarParameter *P = Cast<UMaterialExpressionScalarParameter>(E);
      Version = P && P->ParameterName == TEXT("GraphVersion") ? P->DefaultValue : Version;
    }
  } else {
    FString Code;
    UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
    if (!Package) {
      return nullptr;
    }
    M = NewObject<UMaterial>(Package, FName(Name), RF_Public | RF_Standalone | RF_Transactional);
    FAssetRegistryModule::AssetCreated(M);
  }
  if (Version < 0 && FPackageName::DoesPackageExist(PackageName)) { OutWhy = TEXT("Existing material has no generator version."); return nullptr; }
  if (Version != GraphVersion) {
    M->Modify();
    MCP_GET_MATERIAL_EXPRESSIONS(M).Empty();
    Build(*M);
    Scalar(*M, TEXT("GraphVersion"), GraphVersion, 900); // read back above from the graph, drawn into nothing
    M->PreEditChange(nullptr);
    M->PostEditChange();
  }
  // A rebuild whose save failed is current in memory alone: it is saved on the next call, before an instance of it is.
  if (GShaderCompilingManager) {
    GShaderCompilingManager->FinishAllCompilation();
  }
  const FMaterialResource *Resource = MCP_GET_MATERIAL_RESOURCE(M);
  if (!Resource || !Resource->IsCompilationFinished() || !Resource->GetGameThreadShaderMap()) {
    OutWhy = FString::Printf(TEXT("%s has no completed shader map; not saved."), *PackageName); return nullptr;
  }
  if (Resource->GetCompileErrors().Num() > 0) {
    OutWhy = FString::Printf(TEXT("%s did not compile: %s"), *PackageName, *Resource->GetCompileErrors()[0]);
    return nullptr;
  }
  if (M->GetOutermost()->IsDirty()) {
    if (!McpSafeAssetSave(M)) {
      OutWhy = FString::Printf(TEXT("%s could not be saved"), *PackageName);
      return nullptr;
    }
  }
  return M;
}

// Whether Tex is the dark default as written below: 4 x 4 linear half-float zeros, one mip, read linear.
bool IsDark(UTexture2D &Tex) {
  TArray64<uint8> Data;
  if (Tex.Source.GetSizeX() != 4 || Tex.Source.GetSizeY() != 4 || Tex.Source.GetNumMips() != 1 || Tex.Source.GetFormat() != TSF_RGBA16F || Tex.SRGB ||
      Tex.CompressionSettings != TC_HDR || !Tex.Source.GetMipData(Data, 0) || Data.Num() != 16 * int64(sizeof(FFloat16Color))) {
    return false;
  }
  for (const uint8 Byte : Data) {
    if (Byte != 0) {
      return false;
    }
  }
  return true;
}

// The light function's default texture, made when missing and written only when it is not the dark default (or its
// write is not saved yet): a glass's own textures are never touched here. The parameter's default must be a linear float
// texture as the instances' are (the sampler type follows it): a dark one, so a light function without its own texture
// draws no caustic.
UTexture2D *DarkTexture(FString &OutWhy) {
  const FString PackageName = FString(Folder) / DarkName;
  UTexture2D *Tex = LoadObject<UTexture2D>(nullptr, *(PackageName + TEXT(".") + DarkName), nullptr, LOAD_NoWarn | LOAD_Quiet);
  const bool bMade = !Tex;
  if (bMade) {
    FString Code;
    UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
    Tex = Package ? NewObject<UTexture2D>(Package, FName(DarkName), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
    if (!Tex) {
      return nullptr;
    }
  }
  if (bMade || !IsDark(*Tex)) {
    TArray<FFloat16Color> Zero;
    Zero.Init(FFloat16Color(FLinearColor(0, 0, 0, 0)), 16);
    Tex->Modify();
    Tex->Source.Init(4, 4, 1, 1, TSF_RGBA16F, reinterpret_cast<const uint8 *>(Zero.GetData()));
    Tex->SRGB = false;
    Tex->CompressionSettings = TC_HDR;
    Tex->MipGenSettings = TMGS_NoMipmaps;
    Tex->PostEditChange();
    if (bMade) {
      FAssetRegistryModule::AssetCreated(Tex);
    }
    FTextureCompilingManager::Get().FinishCompilation({Tex});
  }
  if (Tex->GetOutermost()->IsDirty() && !McpSafeAssetSave(Tex)) {
    OutWhy = FString::Printf(TEXT("%s could not be saved"), *PackageName);
    return nullptr;
  }
  return Tex;
}
} // namespace

FString GlassFolder(const UWorld &World) {
  FString Map = World.GetOutermost()->GetName(); // /Game/Maps/Arena, /MyPlugin/Arena, /Temp/Untitled_1
  Map.RemoveFromStart(TEXT("/"));
  return FString(Folder) / Map;
}

TArray<FString> AssetPackages(const FString &Dir, const FString &Name) {
  TArray<FString> Out = {FString(Folder) / TEXT("M_Glass"), FString(Folder) / TEXT("M_GlassCaustic"), FString(Folder) / DarkName};
  for (const FString &Asset : {TEXT("MI_Glass_") + Name, TEXT("T_Caustic_") + Name, TEXT("MI_GlassCaustic_") + Name + TEXT("_R"), TEXT("MI_GlassCaustic_") + Name + TEXT("_G"),
                               TEXT("MI_GlassCaustic_") + Name + TEXT("_B")}) {
    Out.Add(Dir / Asset);
  }
  return Out;
}

bool CheckOwnAssets(const FString &Dir, const FString &Name, FString &OutWhy, FString &OutCode) {
  const TArray<FString> Packages = AssetPackages(Dir, Name);
  for (int32 I = 3; I < Packages.Num(); ++I) {
    UObject *Existing = nullptr;
    const UClass *Kind = I == 4 ? UTexture2D::StaticClass() : UMaterialInstanceConstant::StaticClass();
    if (!McpCheckOwnOutputPath(Packages[I], Kind, nullptr, Existing, OutWhy, OutCode)) {
      return false;
    }
    if (Existing && Existing->GetOutermost()->IsDirty()) {
      OutWhy = FString::Printf(TEXT("%s has unsaved changes, which saving the compile's would save too: save or revert it first. Nothing was changed."), *Packages[I]);
      OutCode = TEXT("UNSAVED_CHANGES");
      return false;
    }
  }
  return true;
}

UMaterial *GlassParent(FString &OutWhy) { return Parent(TEXT("M_Glass"), &BuildGlass, OutWhy); }
UMaterial *CausticParent(FString &OutWhy) { return DarkTexture(OutWhy) ? Parent(TEXT("M_GlassCaustic"), &BuildCaustic, OutWhy) : nullptr; }

void WriteGlassParams(UMaterialInstanceConstant &Mi, const FVector3d &Index, const FLinearColor &Transmittance) {
  // The engine's refraction is one index for all three channels: green's (532 nm), the middle of the visible.
  Mi.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("IOR")), float(Index.Y));
  Mi.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Specular")), float(FMath::Clamp(McpGlassOptics::F0(Index.Y) / 0.08, 0.0, 1.0)));
  Mi.SetVectorParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Transmittance")), Transmittance);
}

void WriteCausticParams(UMaterialInstanceConstant &Mi, const FCaustic &C, UTexture2D &Texture, int32 Channel) {
  const auto Vec = [&Mi](const TCHAR *Name, const FVector3d &V, double W = 0) {
    Mi.SetVectorParameterValueEditorOnly(FMaterialParameterInfo(Name), FLinearColor(float(V.X), float(V.Y), float(V.Z), float(W)));
  };
  Vec(TEXT("Origin"), C.Origin);
  Vec(TEXT("Ux"), C.U);
  Vec(TEXT("Vx"), C.V);
  Vec(TEXT("Box"), FVector3d(C.U0, C.V0, C.Size), C.Texels);
  Vec(TEXT("Mask"), FVector3d(Channel == 0, Channel == 1, Channel == 2), C.Max[Channel]);
  Mi.SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Caustic")), &Texture);
}
} // namespace McpGlass

// Copyright (c) 2025 EngineWire Contributors
// The look-dev materials (McpLookDev.h): one shared parent, a Substrate slab whose diffuse albedo, F0, F90, roughness
// and haze (second roughness and its weight) are parameters, and the kept instance per measured material.
#include "Domains/LookDev/McpLookDev.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "RenderUtils.h"
#include "RHI.h"
#include "ShaderCompiler.h"
#include "UObject/Package.h"
#if MCP_HAS_SUBSTRATE_SLAB_HAZE
#include "Materials/MaterialExpressionSubstrate.h"
#endif

using McpSafeOperations::McpSafeAssetSave;

namespace McpLookDev {
namespace LookDevMaterial {
// Bumped whenever the graph changes: a parent saved by another build is rebuilt whole.
constexpr float GraphVersion = 1;
const TCHAR *const ParentName = TEXT("M_LookDevSlab");

template <typename T> T *Add(UMaterial &M, int32 X, int32 Y) {
  T *E = NewObject<T>(&M, NAME_None, RF_Transactional);
  E->MaterialExpressionEditorX = X;
  E->MaterialExpressionEditorY = Y;
  MCP_GET_MATERIAL_EXPRESSIONS(&M).Add(E);
  return E;
}
UMaterialExpressionScalarParameter *Scalar(UMaterial &M, const TCHAR *Name, float Default, int32 Y) {
  UMaterialExpressionScalarParameter *P = Add<UMaterialExpressionScalarParameter>(M, -500, Y);
  P->ParameterName = Name;
  P->DefaultValue = Default;
  return P;
}
UMaterialExpressionVectorParameter *Vector(UMaterial &M, const TCHAR *Name, const FVector3d &Default, int32 Y) {
  UMaterialExpressionVectorParameter *P = Add<UMaterialExpressionVectorParameter>(M, -500, Y);
  P->ParameterName = Name;
  P->DefaultValue = FLinearColor(float(Default.X), float(Default.Y), float(Default.Z));
  return P;
}

#if MCP_HAS_SUBSTRATE_SLAB_HAZE
void Build(UMaterial &M) {
  const FSlab D;
  M.MaterialDomain = MD_Surface;
  M.BlendMode = BLEND_Opaque;
  M.TwoSided = false;
  UMaterialExpressionSubstrateSlabBSDF *Slab = Add<UMaterialExpressionSubstrateSlabBSDF>(M, -150, 0);
  Slab->DiffuseAlbedo.Connect(0, Vector(M, TEXT("DiffuseAlbedo"), D.Diffuse, -300)); // output 0: RGB
  Slab->F0.Connect(0, Vector(M, TEXT("F0"), D.F0, -200));
  Slab->F90.Connect(0, Vector(M, TEXT("F90"), D.F90, -100));
  Slab->Roughness.Connect(0, Scalar(M, TEXT("Roughness"), float(D.Roughness), 0));
  Slab->SecondRoughness.Connect(0, Scalar(M, TEXT("SecondRoughness"), float(D.HazeRoughness), 100));
  Slab->SecondRoughnessWeight.Connect(0, Scalar(M, TEXT("SecondRoughnessWeight"), float(D.HazeWeight), 200));
  MCP_GET_MATERIAL_INPUT(&M, FrontMaterial).Connect(0, Slab);
  Scalar(M, TEXT("GraphVersion"), GraphVersion, 600); // read back from the graph, drawn into nothing
}
#endif
} // namespace LookDevMaterial

bool SlabAvailable(FString &OutWhy) {
#if !MCP_HAS_SUBSTRATE_SLAB_HAZE
  OutWhy = TEXT("this engine's Substrate slab has no second roughness lobe (haze), the BSDF the fit is made to");
  return false;
#else
  if (!Substrate::IsSubstrateEnabled()) {
    OutWhy = TEXT("Substrate is off in this project (r.Substrate=1 in the project's DefaultEngine.ini, then restart the editor)");
    return false;
  }
  return true;
#endif
}

// As ShaderCompiler.cpp sets SUBSTRATE_GBUFFER_FORMAT, LEGACY_MATERIAL_ENERGYCONSERVATION, SUBSTRATE_SHADING_QUALITY and MATERIAL_ROUGHDIFFUSE
// for the editor's shader platform (both settings read-only project settings, so the running values are its own).
FShading PlatformShading() {
  const auto Int = [](const TCHAR *Name, int32 Default) {
    const IConsoleVariable *Var = IConsoleManager::Get().FindConsoleVariable(Name);
    return Var ? Var->GetInt() : Default;
  };
  FShading Out;
#if MCP_HAS_SUBSTRATE_BLENDABLE_GBUFFER
  Out.GBuffer = Substrate::IsSubstrateBlendableGBufferEnabled(GMaxRHIShaderPlatform) ? EGBuffer::Blendable : EGBuffer::Adaptive;
#elif MCP_HAS_SUBSTRATE_COLORED_TRANSMITTANCE
  Out.GBuffer = Substrate::IsSubstrateEnabled() ? EGBuffer::Adaptive : EGBuffer::Blendable; // before the blendable GBuffer existed, substrate always took the adaptive path
#else
  Out.GBuffer = EGBuffer::Blendable;
#endif
  Out.bEnergyConservation = Out.GBuffer == EGBuffer::Adaptive || Int(TEXT("r.Material.EnergyConservation"), 0) != 0;
  Out.bApproximate = Int(TEXT("r.Substrate.ShadingQuality"), 1) == 0;
  Out.bRoughDiffuse = Int(TEXT("r.Substrate.RoughDiffuse"), 0) > 0; // MATERIAL_ROUGHDIFFUSE and the lights' bRoughDiffuse
  return Out;
}

UMaterial *SlabParent(FString &OutWhy) {
  using namespace LookDevMaterial;
#if !MCP_HAS_SUBSTRATE_SLAB_HAZE
  SlabAvailable(OutWhy);
  return nullptr;
#else
  if (!SlabAvailable(OutWhy)) {
    return nullptr;
  }
  const FString PackageName = FString(Folder) / ParentName;
  UMaterial *M = LoadObject<UMaterial>(nullptr, *(PackageName + TEXT(".") + ParentName), nullptr, LOAD_NoWarn | LOAD_Quiet);
  float Version = -1;
  if (M) {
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
    M = NewObject<UMaterial>(Package, FName(ParentName), RF_Public | RF_Standalone | RF_Transactional);
    FAssetRegistryModule::AssetCreated(M);
  }
  if (Version != GraphVersion) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(M)) {
      OutWhy = FString::Printf(TEXT("%s is outside your allowed paths"), *PackageName);
      return nullptr;
    }
    M->Modify();
    MCP_GET_MATERIAL_EXPRESSIONS(M).Empty();
    Build(*M);
    M->PreEditChange(nullptr);
    M->PostEditChange();
    if (!McpSafeAssetSave(M)) {
      OutWhy = FString::Printf(TEXT("%s could not be saved"), *PackageName);
      return nullptr;
    }
  }
  if (GShaderCompilingManager) {
    GShaderCompilingManager->FinishAllCompilation();
  }
  const FMaterialResource *Resource = MCP_GET_MATERIAL_RESOURCE(M);
  if (Resource && Resource->GetCompileErrors().Num() > 0) {
    OutWhy = FString::Printf(TEXT("%s did not compile: %s"), *PackageName, *Resource->GetCompileErrors()[0]);
    return nullptr;
  }
  return M;
#endif
}

UMaterialInstanceConstant *SlabInstance(const FString &Name, FString &OutWhy) {
  UMaterial *Parent = SlabParent(OutWhy);
  if (!Parent) {
    return nullptr;
  }
  const FString AssetName = TEXT("MI_Measured_") + Name, PackageName = FString(Folder) / AssetName;
  UMaterialInstanceConstant *Mi = LoadObject<UMaterialInstanceConstant>(nullptr, *(PackageName + TEXT(".") + AssetName), nullptr, LOAD_NoWarn | LOAD_Quiet);
  bool bMade = false;
  if (!Mi) {
    FString Code;
    UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
    Mi = Package ? NewObject<UMaterialInstanceConstant>(Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
    bMade = Mi != nullptr;
  }
  if (Mi && (bMade || Mi->Parent != Parent)) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Mi)) {
      OutWhy = FString::Printf(TEXT("%s is outside your allowed paths"), *PackageName);
      return nullptr;
    }
    Mi->SetParentEditorOnly(Parent);
  }
  if (bMade) {
    FAssetRegistryModule::AssetCreated(Mi);
  }
  return Mi;
}

void WriteSlab(UMaterialInstanceConstant &Mi, const FSlab &Slab) {
  const auto Vec = [&Mi](const TCHAR *Name, const FVector3d &V) {
    Mi.SetVectorParameterValueEditorOnly(FMaterialParameterInfo(Name), FLinearColor(float(V.X), float(V.Y), float(V.Z)));
  };
  const auto Num = [&Mi](const TCHAR *Name, double V) { Mi.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(Name), float(V)); };
  Mi.Modify();
  Vec(TEXT("DiffuseAlbedo"), Slab.Diffuse);
  Vec(TEXT("F0"), Slab.F0);
  Vec(TEXT("F90"), Slab.F90);
  Num(TEXT("Roughness"), Slab.Roughness);
  Num(TEXT("SecondRoughness"), Slab.HazeRoughness);
  Num(TEXT("SecondRoughnessWeight"), Slab.HazeWeight);
  Mi.PostEditChange();
}

bool ReadSlab(const UMaterialInstanceConstant &Mi, FSlab &Out) {
  bool bAll = true;
  const auto Vec = [&](const TCHAR *Name, FVector3d &V) {
    FLinearColor C;
    bAll &= Mi.GetVectorParameterValue(FMaterialParameterInfo(Name), C);
    V = FVector3d(C.R, C.G, C.B);
  };
  const auto Num = [&](const TCHAR *Name, double &V) {
    float F = 0;
    bAll &= Mi.GetScalarParameterValue(FMaterialParameterInfo(Name), F);
    V = F;
  };
  Vec(TEXT("DiffuseAlbedo"), Out.Diffuse);
  Vec(TEXT("F0"), Out.F0);
  Vec(TEXT("F90"), Out.F90);
  Num(TEXT("Roughness"), Out.Roughness);
  Num(TEXT("SecondRoughness"), Out.HazeRoughness);
  Num(TEXT("SecondRoughnessWeight"), Out.HazeWeight);
  return bAll;
}
} // namespace McpLookDev

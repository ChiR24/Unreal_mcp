// Copyright (c) 2025 EngineWire Contributors
// The toon look's two shared materials, the instance a look is kept as, and the volume that draws it (McpToonLook.h).
#include "Domains/Toon/McpToonLook.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/Material.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionEyeAdaptation.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "ShaderCompiler.h"
#include "UObject/Package.h"

using McpSafeOperations::McpSafeAssetSave;

namespace McpToonLook {
namespace {
constexpr const TCHAR *Folder = TEXT("/Game/EngineWire/Toon");
// The scalar inputs, each a parameter of the same name (the look's numbers live in its instance).
const TCHAR *const Scalars[] = {TEXT("Bands"), TEXT("Softness"), TEXT("Width"), TEXT("DepthT"), TEXT("NormalT"), TEXT("Outline"), TEXT("DepthEdges"),
                                TEXT("NormalEdges"), TEXT("T0"), TEXT("T1"), TEXT("T2"), TEXT("T3"), TEXT("T4"), TEXT("L0"), TEXT("L1"), TEXT("L2"),
                                TEXT("L3"), TEXT("L4"), TEXT("L5"), TEXT("InkR"), TEXT("InkG"), TEXT("InkB")};

UMaterialExpressionCustom *FindCustom(UMaterial &Material) {
  for (UMaterialExpression *E : MCP_GET_MATERIAL_EXPRESSIONS(&Material)) {
    if (UMaterialExpressionCustom *C = Cast<UMaterialExpressionCustom>(E)) {
      return C;
    }
  }
  return nullptr;
}

template <typename T> T *Add(UMaterial &Material, int32 X, int32 Y) {
  T *E = NewObject<T>(&Material, NAME_None, RF_Transactional);
  E->MaterialExpressionEditorX = X;
  E->MaterialExpressionEditorY = Y;
  MCP_GET_MATERIAL_EXPRESSIONS(&Material).Add(E);
  return E;
}

void Input(UMaterialExpressionCustom &Custom, const TCHAR *Name, UMaterialExpression *From) {
  FCustomInput In;
  In.InputName = FName(Name);
  In.Input.Connect(0, From);
  Custom.Inputs.Add(In);
}

UMaterialExpression *AddByClass(UMaterial &Material, const TCHAR *ClassPath, int32 X, int32 Y) {
  UClass *Class = StaticLoadClass(UMaterialExpression::StaticClass(), nullptr, ClassPath);
  if (!Class) {
    return nullptr;
  }
  UMaterialExpression *E = NewObject<UMaterialExpression>(&Material, Class, NAME_None, RF_Transactional);
  E->MaterialExpressionEditorX = X;
  E->MaterialExpressionEditorY = Y;
  MCP_GET_MATERIAL_EXPRESSIONS(&Material).Add(E);
  return E;
}

UMaterialExpressionSceneTexture *Scene(UMaterial &Material, ESceneTextureId Id, int32 Y) {
  // UE 5.0 and 5.1 compile this expression into Engine without an export macro, so a direct NewObject<T> cannot link there.
  UMaterialExpressionSceneTexture *S = static_cast<UMaterialExpressionSceneTexture *>(AddByClass(Material, TEXT("/Script/Engine.MaterialExpressionSceneTexture"), -700, Y));
  if (S) {
    S->SceneTextureId = Id;
  }
  return S;
}

// The graph: scene colour, base colour and normals in, every parameter in, the Custom expression to Emissive Color.
void Build(UMaterial &Material, bool bProbe) {
  UMaterialExpressionCustom *Custom = Add<UMaterialExpressionCustom>(Material, -250, 0);
  Custom->OutputType = CMOT_Float3;
  Custom->Description = bProbe ? TEXT("EngineWire toon probe") : TEXT("EngineWire toon look");
  Custom->Code = ShaderCode(bProbe);
  Custom->Inputs.Empty();
  Input(*Custom, TEXT("Color"), Scene(Material, PPI_PostProcessInput0, -300));
  Input(*Custom, TEXT("Base"), Scene(Material, PPI_BaseColor, -200));
  Input(*Custom, TEXT("Dummy"), Scene(Material, PPI_WorldNormal, -100));
  Input(*Custom, TEXT("Exposure"), AddByClass(Material, TEXT("/Script/Engine.MaterialExpressionEyeAdaptation"), -700, -400));
  int32 Y = 0;
  for (const TCHAR *Name : Scalars) {
    UMaterialExpressionScalarParameter *P = Add<UMaterialExpressionScalarParameter>(Material, -700, Y += 60);
    P->ParameterName = FName(Name);
    Input(*Custom, Name, P);
  }
  for (int32 I = 0; I < MaxBands; ++I) {
    UMaterialExpressionVectorParameter *Tint = Add<UMaterialExpressionVectorParameter>(Material, -700, Y += 60);
    Tint->ParameterName = FName(*FString::Printf(TEXT("C%d"), I));
    Tint->DefaultValue = FLinearColor::White;
    Input(*Custom, *FString::Printf(TEXT("C%d"), I), Tint);
  }
  if (bProbe) {
    UMaterialExpressionScalarParameter *Channel = Add<UMaterialExpressionScalarParameter>(Material, -700, Y += 60);
    Channel->ParameterName = TEXT("Channel");
    Input(*Custom, TEXT("Channel"), Channel);
  }
  MCP_GET_MATERIAL_INPUT(&Material, EmissiveColor).Connect(0, Custom);
}

// The material at Folder/Name, made when missing; its Custom code brought up to this build's when it differs. The
// shaders are compiled before it is returned, so the first frame drawn with it is the look, not the default material.
// Without bBuild (the audit, which writes nothing) a missing or out-of-date material is not made or rebuilt: null, why.
UMaterial *Shared(const TCHAR *Name, bool bProbe, bool bBuild, FString &OutWhy) {
  const FString PackageName = FString(Folder) / Name;
  UMaterial *Material = LoadObject<UMaterial>(nullptr, *(PackageName + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
  const UMaterialExpressionCustom *Installed = Material ? FindCustom(*Material) : nullptr;
  if (!bBuild && (!Installed || Installed->Code != ShaderCode(bProbe))) {
    OutWhy = Material ? FString::Printf(TEXT("%s is from another EngineWire build: compile_toon_look again rebuilds it"), *PackageName)
                      : FString::Printf(TEXT("%s is missing: compile_toon_look makes it"), *PackageName);
    return nullptr;
  }
  bool bChanged = false;
  if (!Material) {
    FString Code;
    UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
    if (!Package) {
      return nullptr;
    }
    Material = NewObject<UMaterial>(Package, FName(Name), RF_Public | RF_Standalone | RF_Transactional);
    Material->MaterialDomain = MD_PostProcess;
    // 1 is "after depth of field, before the tone mapper" and 3 "replacing the tone mapper" on every 5.x (5.4 renamed
    // the enumerators, not the values).
    Material->BlendableLocation = static_cast<EBlendableLocation>(bProbe ? 3 : 1);
    Build(*Material, bProbe);
    FAssetRegistryModule::AssetCreated(Material);
    bChanged = true;
  } else if (UMaterialExpressionCustom *Custom = FindCustom(*Material); !Custom || Custom->Code != ShaderCode(bProbe)) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Material)) {
      OutWhy = FString::Printf(TEXT("%s is outside your allowed paths"), *PackageName);
      return nullptr;
    }
    // A material from another build: its graph rebuilt whole, since the inputs may have changed with the code.
    Material->Modify();
    MCP_GET_MATERIAL_EXPRESSIONS(Material).Empty();
    Build(*Material, bProbe);
    bChanged = true;
  }
  // A retry after a failed save finds the rebuilt graph already in memory (bChanged stays false) but still unsaved:
  // the dirty package is what says the disk copy is not this graph, so saving must not be skipped then.
  if (bChanged || (Material->GetOutermost() && Material->GetOutermost()->IsDirty())) {
    Material->PreEditChange(nullptr);
    Material->PostEditChange();
    if (!McpSafeAssetSave(Material)) {
      OutWhy = FString::Printf(TEXT("%s could not be saved"), *PackageName);
      return nullptr;
    }
  }
  if (GShaderCompilingManager) {
    GShaderCompilingManager->FinishAllCompilation();
  }
  const FMaterialResource *Resource = MCP_GET_MATERIAL_RESOURCE(Material);
  if (Resource && Resource->GetCompileErrors().Num() > 0) {
    OutWhy = FString::Printf(TEXT("%s did not compile: %s"), *PackageName, *Resource->GetCompileErrors()[0]);
    return nullptr;
  }
  return Material;
}
} // namespace

UMaterial *LookMaterial(FString &OutWhy) { return Shared(TEXT("M_ToonLook"), false, true, OutWhy); }
UMaterial *ProbeMaterial(FString &OutWhy) { return Shared(TEXT("M_ToonProbe"), true, true, OutWhy); }
UMaterial *InstalledMaterial(bool bProbe, FString &OutWhy) {
  return Shared(bProbe ? TEXT("M_ToonProbe") : TEXT("M_ToonLook"), bProbe, false, OutWhy);
}

void WriteParams(UMaterialInstanceConstant &Instance, const FParams &P) {
  const auto Set = [&](const TCHAR *Name, double V) { Instance.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(Name), float(V)); };
  const int32 Bands = P.Bands.Levels.Num();
  Set(TEXT("Bands"), Bands);
  Set(TEXT("Softness"), P.Softness);
  Set(TEXT("Width"), P.Width);
  Set(TEXT("DepthT"), P.DepthThreshold);
  Set(TEXT("NormalT"), P.NormalThreshold);
  Set(TEXT("Outline"), P.bOutline && P.Width > 0 ? 1 : 0);
  Set(TEXT("DepthEdges"), P.DepthThreshold < 1e9 ? 1 : 0);
  Set(TEXT("NormalEdges"), P.NormalThreshold < 1e9 ? 1 : 0);
  for (int32 I = 0; I < MaxBands - 1; ++I) {
    Set(*FString::Printf(TEXT("T%d"), I), P.Bands.Thresholds.IsValidIndex(I) ? P.Bands.Thresholds[I] : 1e9);
  }
  for (int32 I = 0; I < MaxBands; ++I) {
    Set(*FString::Printf(TEXT("L%d"), I), P.Bands.Levels.IsValidIndex(I) ? P.Bands.Levels[I] : (Bands > 0 ? P.Bands.Levels.Last() : 0));
  }
  for (int32 I = 0; I < MaxBands; ++I) {
    const FLinearColor Tint = P.Tints.IsValidIndex(I) ? P.Tints[I] : (P.Tints.Num() ? P.Tints.Last() : FLinearColor::White);
    Instance.SetVectorParameterValueEditorOnly(FMaterialParameterInfo(*FString::Printf(TEXT("C%d"), I)), Tint);
  }
  Set(TEXT("InkR"), P.OutlineColor.R);
  Set(TEXT("InkG"), P.OutlineColor.G);
  Set(TEXT("InkB"), P.OutlineColor.B);
}

bool ReadParams(const UMaterialInstanceConstant &Instance, FParams &Out) {
  const auto Get = [&](const TCHAR *Name, double Default) {
    float V = 0;
    return Instance.GetScalarParameterValue(FHashedMaterialParameterInfo(Name), V) ? double(V) : Default;
  };
  const int32 Bands = FMath::Clamp(FMath::RoundToInt(Get(TEXT("Bands"), 0)), 0, MaxBands);
  if (Bands < 1) {
    return false;
  }
  Out.Bands = FQuantizer();
  for (int32 I = 0; I < Bands; ++I) {
    Out.Bands.Levels.Add(Get(*FString::Printf(TEXT("L%d"), I), 0));
    if (I + 1 < Bands) {
      Out.Bands.Thresholds.Add(Get(*FString::Printf(TEXT("T%d"), I), 0));
    }
  }
  Out.Softness = Get(TEXT("Softness"), 0.08);
  Out.Width = Get(TEXT("Width"), 0);
  Out.DepthThreshold = Get(TEXT("DepthEdges"), 0) > 0.5 ? Get(TEXT("DepthT"), 1) : 1e10;
  Out.NormalThreshold = Get(TEXT("NormalEdges"), 0) > 0.5 ? Get(TEXT("NormalT"), 1) : 1e10;
  Out.bOutline = Get(TEXT("Outline"), 0) > 0.5;
  Out.OutlineColor = FLinearColor(float(Get(TEXT("InkR"), 0)), float(Get(TEXT("InkG"), 0)), float(Get(TEXT("InkB"), 0)));
  Out.Tints.Reset();
  for (int32 I = 0; I < Bands; ++I) {
    FLinearColor Tint = FLinearColor::White;
    Instance.GetVectorParameterValue(FHashedMaterialParameterInfo(*FString::Printf(TEXT("C%d"), I)), Tint);
    Out.Tints.Add(Tint);
  }
  return true;
}

UMaterialInstanceConstant *ToonInstance(UObject *Object) {
  UMaterialInstanceConstant *I = Cast<UMaterialInstanceConstant>(Object);
  return I && I->GetMaterial() && I->GetMaterial()->GetName() == TEXT("M_ToonLook") ? I : nullptr;
}

APostProcessVolume *FindVolume(UWorld &World, bool bCreate, bool &bOutMade) {
  bOutMade = false;
  APostProcessVolume *Unbound = nullptr;
  for (TActorIterator<APostProcessVolume> It(&World); It; ++It) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      continue; // a volume in another team's level is absent to this caller, never read or reused
    }
    if (It->Tags.Contains(VolumeTag)) {
      return *It;
    }
    Unbound = Unbound ? Unbound : (It->bUnbound ? *It : nullptr);
  }
  if (Unbound || !bCreate) {
    return Unbound;
  }
  FActorSpawnParameters Params;
  Params.ObjectFlags |= RF_Transactional;
  Params.OverrideLevel = World.PersistentLevel; // the world itself is held to the caller; a current sublevel may not be
  if (World.PersistentLevel) {
    World.PersistentLevel->Modify();
  }
  APostProcessVolume *Made = World.SpawnActor<APostProcessVolume>(Params);
  if (Made) {
    Made->bUnbound = true;
    Made->SetActorLabel(TEXT("ToonLook"));
    bOutMade = true;
  }
  return Made;
}

UMaterialInstanceConstant *InstanceOn(const APostProcessVolume &Volume) {
  for (const FWeightedBlendable &B : Volume.Settings.WeightedBlendables.Array) {
    if (UMaterialInstanceConstant *I = ToonInstance(B.Object)) {
      return I;
    }
  }
  return nullptr;
}

void SetLookWeight(APostProcessVolume &Volume, UMaterialInstanceConstant *Instance, float Weight, bool bReplaceOtherLooks) {
  if (bReplaceOtherLooks) {
    for (int32 I = Volume.Settings.WeightedBlendables.Array.Num() - 1; I >= 0; --I) {
      UObject *Object = Volume.Settings.WeightedBlendables.Array[I].Object;
      if (Object != Instance && ToonInstance(Object)) {
        Volume.Settings.WeightedBlendables.Array.RemoveAt(I);
      }
    }
  }
  for (FWeightedBlendable &B : Volume.Settings.WeightedBlendables.Array) {
    if (B.Object == Instance) {
      B.Weight = Weight;
      return;
    }
  }
  Volume.Settings.WeightedBlendables.Array.Add(FWeightedBlendable(Weight, Instance));
}
} // namespace McpToonLook

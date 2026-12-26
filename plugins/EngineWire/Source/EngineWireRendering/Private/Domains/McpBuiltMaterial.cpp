// Copyright (c) 2025 EngineWire Contributors
#include "Domains/McpBuiltMaterial.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Misc/App.h"
#include "RHI.h"
#include "UObject/Package.h"

namespace McpBuiltMaterial {
UMaterial *Get(const FString &Folder, const TCHAR *Name, float GraphVersion, TFunctionRef<void(UMaterial &)> Build, FString &OutWhy) {
  // Built here and not saved, since its shaders or its save failed: what is unsaved in one of these is no edit of the user's, and
  // the next call takes it up again.
  static TSet<FString> Unsaved;
  const FString PackageName = Folder / Name;
  UMaterial *M = LoadObject<UMaterial>(nullptr, *(PackageName + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
  TOptional<float> Version;
  if (M) {
    for (UMaterialExpression *E : MCP_GET_MATERIAL_EXPRESSIONS(M)) {
      const UMaterialExpressionScalarParameter *P = Cast<UMaterialExpressionScalarParameter>(E);
      if (P && P->ParameterName == TEXT("GraphVersion")) {
        Version = P->DefaultValue;
      }
    }
    if (!Version) {
      OutWhy = FString::Printf(TEXT("%s is a material of your own (it has no GraphVersion parameter): move or rename it, and the one this needs is made there"), *PackageName);
      return nullptr;
    }
    if (M->GetOutermost()->IsDirty() && !Unsaved.Contains(PackageName)) {
      OutWhy = FString::Printf(TEXT("%s has unsaved changes: save them or take them back first"), *PackageName);
      return nullptr;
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
  if (!Version || Version.GetValue() != GraphVersion) {
    M->Modify();
    MCP_GET_MATERIAL_EXPRESSIONS(M).Empty();
    Build(*M);
    M->PreEditChange(nullptr);
    M->PostEditChange();
    Unsaved.Add(PackageName);
  }
  // An editor without rendering (-nullrhi) compiles no shaders, so there is nothing to judge the material by.
  FMaterialResource *Resource = MCP_GET_MATERIAL_RESOURCE(M);
  if (Resource) {
    Resource->FinishCompilation(); // its own shaders alone: after an import thousands of others may wait to compile
  }
  const TArray<FString> Errors = Resource ? Resource->GetCompileErrors() : TArray<FString>();
  if (Errors.Num() > 0 || (FApp::CanEverRender() && !(Resource && Resource->GetGameThreadShaderMap()))) {
    OutWhy = FString::Printf(TEXT("%s did not compile and is not saved: %s"), *PackageName,
                             Errors.Num() > 0 ? *Errors[0] : TEXT("no shaders came out (LogShaderCompilers in the editor log names the failing one)"));
    return nullptr;
  }
  if (M->GetOutermost()->IsDirty() && !McpSafeOperations::McpSafeAssetSave(M)) {
    OutWhy = FString::Printf(TEXT("%s could not be saved"), *PackageName);
    return nullptr;
  }
  Unsaved.Remove(PackageName);
  return M;
}
} // namespace McpBuiltMaterial

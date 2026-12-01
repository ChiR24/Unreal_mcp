// Copyright (c) 2025 EngineWire Contributors
// clean_import: the audit, each fixable finding of the rules asked for fixed on its own asset (geometry and settings in
// place, names by rename with references followed, duplicates replaced by their first copy and deleted), saved, and the
// audit again as the proof, with the meshes' surface checked unchanged but for the scale applied.
#include "Domains/AssetWorkflow/ImportCleanup/McpImportCleanup.h"
#include "Domains/AssetWorkflow/Rename/McpAssetRenameGuard.h"
#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "ObjectTools.h"
#include "Safety/McpSafeOperationsDeleteCompilation.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "UObject/Package.h"

namespace McpImportCleanup {
namespace {
double AreaOf(UObject *Mesh) {
  TArray<FVector3f> Positions;
  TArray<int32> Corners;
  return McpMeshCheck::ReadSourceTriangles(Mesh, Positions, Corners) ? McpMeshCheck::Analyze(Positions, Corners).SurfaceArea : 0.0;
}

// The rules to fix: those asked, else every fixable one but duplicate (which deletes assets).
TSet<FString> RulesAsked(const TSharedPtr<FJsonObject> &Payload) {
  TSet<FString> Rules;
  const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
  if (Payload->TryGetArrayField(TEXT("fix"), Values)) {
    for (const TSharedPtr<FJsonValue> &Value : *Values) {
      Rules.Add(Value.IsValid() ? Value->AsString() : FString());
    }
    return Rules;
  }
  return {TEXT("orientation"), TEXT("degenerate"), TEXT("units"), TEXT("pivot"), TEXT("uvs"), TEXT("lightmap"),
          TEXT("collision"), TEXT("nanite"), TEXT("texture_settings"), TEXT("texture_size"), TEXT("naming")};
}

// Points every reference to Duplicate at Original, saves what referred to it and deletes it.
bool Replace(UObject *Original, UObject *Duplicate) {
  IAssetRegistry &Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
  TArray<FName> Referencers;
  Registry.GetReferencers(Duplicate->GetOutermost()->GetFName(), Referencers);
  TArray<UObject *> Replaced{Duplicate};
  ObjectTools::ForceReplaceReferences(Original, Replaced);
  for (const FName &Package : Referencers) {
    if (UPackage *Loaded = FindPackage(nullptr, *Package.ToString())) {
      if (UObject *Main = Loaded->FindAssetInPackage()) {
        SaveLoadedAssetThrottled(Main, true);
      }
    }
  }
  TArray<UObject *> Gone{Duplicate};
  McpSafeOperations::McpReleaseLoaderPins();
  return ObjectTools::ForceDeleteObjects(Gone, false) == 1;
}
} // namespace

bool HandleCleanImport(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket) {
  TArray<UObject *> Assets;
  FString Error, Code;
  if (!Gather(Payload, Assets, Error, Code)) {
    Bridge->SendAutomationError(Socket, RequestId, Error, Code);
    return true;
  }
  for (const UObject *Asset : Assets) {
    if (McpSafeOperations::IsEngineContentPackage(Asset->GetOutermost()->GetName())) {
      Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is engine content, which is not changed"),
                                  *Asset->GetOutermost()->GetName()), TEXT("ENGINE_CONTENT"));
      return true;
    }
  }
  const FSpec Spec = SpecOf(Payload);
  const TSet<FString> Asked = RulesAsked(Payload);
  const bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);
  const TArray<FFinding> Before = JudgeAll(Assets, Spec);

  // Each asset's own fixable findings among the rules asked.
  TMap<FString, TSet<FString>> ToFix;
  TMap<FString, FString> DuplicateOf;
  for (const FFinding &Finding : Before) {
    if (Finding.bFixable && Asked.Contains(Finding.Rule)) {
      ToFix.FindOrAdd(Finding.Asset).Add(Finding.Rule);
      if (Finding.Rule == TEXT("duplicate")) {
        DuplicateOf.Add(Finding.Asset, Finding.Detail.RightChop(FString(TEXT("the same picture as ")).Len()));
      }
    }
  }
  TArray<TSharedPtr<FJsonValue>> Changed, Renamed, Removed;
  int32 Checked = 0, Kept = 0;
  // Duplicates first, while every asset still has the name the findings give it.
  TArray<UObject *> Remaining;
  for (UObject *Asset : Assets) {
    const FString Package = Asset->GetOutermost()->GetName();
    const FString *Original = DuplicateOf.Find(Package);
    UObject *const *First = Original ? Assets.FindByPredicate([&](UObject *Each) { return Each->GetOutermost()->GetName() == *Original; }) : nullptr;
    if (First && Replace(*First, Asset)) {
      Removed.Add(MakeShared<FJsonValueString>(Package));
    } else {
      Remaining.Add(Asset);
    }
  }
  TArray<UObject *> After;
  for (UObject *Asset : Remaining) {
    const FString Package = Asset->GetOutermost()->GetName();
    const TSet<FString> *Rules = ToFix.Find(Package);
    if (!Rules) {
      After.Add(Asset);
      continue;
    }
    TArray<FString> Lines, Fixed;
    if (UStaticMesh *Mesh = Cast<UStaticMesh>(Asset)) {
      const double AreaBefore = AreaOf(Mesh);
      const double Scale = Rules->Contains(TEXT("units")) ? FMath::Max(UnitScale(Mesh->GetBoundingBox().GetSize().GetMax(), Spec), 0.0) : 1.0;
      Fixed = FixMesh(Mesh, *Rules, Spec, Lines);
      const double Expected = AreaBefore * (Scale > 0.0 ? Scale * Scale : 1.0), AreaAfter = AreaOf(Mesh);
      ++Checked;
      Kept += FMath::Abs(AreaAfter - Expected) <= 0.01 * FMath::Max(Expected, 1e-6) ? 1 : 0;
    } else if (UTexture2D *Texture = Cast<UTexture2D>(Asset)) {
      Fixed = FixTexture(Texture, *Rules, Spec, Lines);
    }
    if (Rules->Contains(TEXT("naming"))) {
      const FString NewName = ConventionalName(Asset->GetName(), PrefixFor(Asset->GetClass()->GetName()));
      const FString Folder = FPackageName::GetLongPackagePath(Package);
      FString Target = NewName;
      for (int32 Suffix = 2; FPackageName::DoesPackageExist(Folder / Target) || FindPackage(nullptr, *(Folder / Target)); ++Suffix) {
        Target = FString::Printf(TEXT("%s_%d"), *NewName, Suffix);
      }
      FString Failure;
      if (McpAssetRename::RenameWithSettingsFollow({FAssetRenameData(Asset, Folder, Target)}, MakeShared<FJsonObject>(), Failure)) {
        const TSharedPtr<FJsonObject> Pair = MakeShared<FJsonObject>();
        Pair->SetStringField(TEXT("from"), Package);
        Pair->SetStringField(TEXT("to"), Folder / Target);
        Renamed.Add(MakeShared<FJsonValueObject>(Pair));
        Lines.Add(FString::Printf(TEXT("renamed %s"), *Target));
        Fixed.Add(TEXT("naming"));
      }
    }
    if (bSave && Fixed.Num() > 0) {
      SaveLoadedAssetThrottled(Asset, true);
    }
    const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("asset"), Asset->GetOutermost()->GetName());
    TArray<TSharedPtr<FJsonValue>> FixedValues, LineValues;
    for (const FString &Each : Fixed) {
      FixedValues.Add(MakeShared<FJsonValueString>(Each));
    }
    for (const FString &Each : Lines) {
      LineValues.Add(MakeShared<FJsonValueString>(Each));
    }
    Entry->SetArrayField(TEXT("fixed"), FixedValues);
    Entry->SetArrayField(TEXT("changes"), LineValues);
    Changed.Add(MakeShared<FJsonValueObject>(Entry));
    After.Add(Asset);
  }
  if (Renamed.Num() > 0 && After.Num() > 0) {
    int32 Found = 0, FixedUp = 0;
    McpAssetRename::FixupRedirectorsIn(FPackageName::GetLongPackagePath(After[0]->GetOutermost()->GetName()), Found, FixedUp);
  }

  // The proof: the audit again, and every mesh's surface what it was but for the scale.
  const TSharedPtr<FJsonObject> Proof = ReportOf(JudgeAll(After, Spec), After.Num(), FMath::Clamp(GetJsonIntField(Payload, TEXT("maxFindings"), 200), 1, 2000));
  const TSharedPtr<FJsonObject> Preserved = MakeShared<FJsonObject>();
  Preserved->SetNumberField(TEXT("checked"), Checked);
  Preserved->SetNumberField(TEXT("failed"), Checked - Kept);
  Proof->SetObjectField(TEXT("preserved"), Preserved);
  const bool bPass = GetJsonStringField(Proof, TEXT("verdict")) == TEXT("pass") && Checked == Kept;
  const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
  Result->SetStringField(TEXT("verdict"), bPass ? TEXT("pass") : TEXT("fail"));
  Result->SetObjectField(TEXT("before"), ReportOf(Before, Assets.Num(), 0));
  Result->SetObjectField(TEXT("proof"), Proof);
  Result->SetArrayField(TEXT("changed"), Changed);
  Result->SetArrayField(TEXT("renamed"), Renamed);
  Result->SetArrayField(TEXT("removed"), Removed);
  Result->SetBoolField(TEXT("saved"), bSave);
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("Import cleaned: %d assets changed, %d renamed, %d duplicates removed; "
                                                      "%d errors before, %d after"), Changed.Num(), Renamed.Num(), Removed.Num(),
                                                 static_cast<int32>(GetJsonNumberField(Result->GetObjectField(TEXT("before")), TEXT("errors"))),
                                                 static_cast<int32>(GetJsonNumberField(Proof, TEXT("errors")))),
                                 Result);
  return true;
}
} // namespace McpImportCleanup

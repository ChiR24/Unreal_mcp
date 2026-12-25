// Copyright (c) 2025 EngineWire Contributors
// clean_import: the audit, each fixable finding of the rules asked for fixed on its own asset (geometry and settings in
// place, names by rename with references followed, clean, unreferenced duplicate textures removed), saved, and the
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
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "ObjectTools.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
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

// Consolidation cannot guarantee that every unloaded or dirty referencer can be rewritten and saved.
// Only unreferenced, clean duplicates of a persisted original are safe to remove automatically.
bool Replace(UObject *Original, UObject *Duplicate) {
  if (!IsValid(Original) || !IsValid(Duplicate) || Original == Duplicate || Original->GetOutermost()->IsDirty() ||
      Duplicate->GetOutermost()->IsDirty() || !FPackageName::DoesPackageExist(Original->GetOutermost()->GetName())) return false;
  UTexture2D* First = Cast<UTexture2D>(Original);
  UTexture2D* Second = Cast<UTexture2D>(Duplicate);
  if (!First || !Second || First->GetOutermost() == Second->GetOutermost()) return false;
  TArray<FFinding> Verified;
  JudgeDuplicates({First, Second}, Verified);
  if (Verified.Num() != 1) return false;
  const FString Pkg = Duplicate->GetOutermost()->GetName();
  if (!McpOutsideReferencers(Pkg, {Pkg}).IsEmpty()) return false;
  return McpSafeOperations::McpDeleteAssetAndFile(Pkg);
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
  // A duplicate is fixed by deleting it from disk: Destructive scope as well as the record's Write, judged before anything
  // changes.
  if (Asked.Contains(TEXT("duplicate")) && !McpCapabilityPrincipal::ActiveRequestHoldsScope(EMcpCapabilityScope::Destructive)) {
    Bridge->SendAutomationError(Socket, RequestId, TEXT("Fixing duplicates deletes them, which needs Destructive scope; this "
                                "caller does not hold it. Nothing was changed: leave duplicate out of fix."), TEXT("SCOPE_NOT_GRANTED"));
    return true;
  }
  // It also saves what referred to it, so it cannot be done unsaved.
  if (!bSave && Asked.Contains(TEXT("duplicate"))) {
    Bridge->SendAutomationError(Socket, RequestId, TEXT("Removing unreferenced duplicates changes files, "
                                "which save false forbids: pass save true, or leave duplicate out of fix."), TEXT("INVALID_ARGUMENT"));
    return true;
  }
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
  TArray<FString> Incomplete;
  TMap<FString, TWeakObjectPtr<UObject>> ByPackage;
  TArray<TWeakObjectPtr<UObject>> Pending;
  for (UObject* Asset : Assets) {
    ByPackage.Add(Asset->GetOutermost()->GetName(), Asset);
    Pending.Add(Asset);
  }
  TArray<TWeakObjectPtr<UObject>> Remaining;
  for (const auto& Weak : Pending) {
    UObject* Asset = Weak.Get();
    if (!Asset) { Incomplete.Add(TEXT("Asset no longer available")); continue; }
    const FString Package = Asset->GetOutermost()->GetName();
    const FString *Original = DuplicateOf.Find(Package);
    UObject* First = Original ? ByPackage.FindRef(*Original).Get() : nullptr;
    if (First && Replace(First, Asset)) {
      Removed.Add(MakeShared<FJsonValueString>(Package));
    } else {
      if (Original) Incomplete.Add(Package);
      Remaining.Add(Asset);
    }
  }
  TArray<UObject *> After;
  for (const auto& Weak : Remaining) {
    UObject* Asset = Weak.Get();
    if (!Asset) { Incomplete.Add(TEXT("Asset no longer available")); continue; }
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
      } else Incomplete.Add(Package);
    }
    if (bSave && Fixed.Num() > 0) {
      if (!SaveLoadedAssetThrottled(Asset, true)) Incomplete.Add(Package);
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
  // Every folder a rename left a redirector in, not only the first asset's.
  TSet<FString> RenamedFolders;
  for (const TSharedPtr<FJsonValue> &Pair : Renamed) {
    RenamedFolders.Add(FPackageName::GetLongPackagePath(Pair->AsObject()->GetStringField(TEXT("from"))));
  }
  for (const FString &Folder : RenamedFolders) {
    int32 Found = 0, FixedUp = 0;
    McpAssetRename::FixupRedirectorsIn(Folder, Found, FixedUp);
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
  Result->SetBoolField(TEXT("saved"), bSave && Incomplete.IsEmpty());
  if (!Incomplete.IsEmpty()) {
    Result->SetArrayField(TEXT("incomplete"), McpHandlerUtils::ToJsonStringArray(Incomplete));
    Bridge->SendAutomationResponse(Socket, RequestId, false, TEXT("Some changes could not be saved or duplicates could not be removed safely; see incomplete."), Result, TEXT("CLEANUP_INCOMPLETE"));
    return true;
  }
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("Import cleaned: %d assets changed, %d renamed, %d duplicates removed; "
                                                      "%d errors before, %d after"), Changed.Num(), Renamed.Num(), Removed.Num(),
                                                 static_cast<int32>(GetJsonNumberField(Result->GetObjectField(TEXT("before")), TEXT("errors"))),
                                                 static_cast<int32>(GetJsonNumberField(Proof, TEXT("errors")))),
                                 Result);
  return true;
}
} // namespace McpImportCleanup

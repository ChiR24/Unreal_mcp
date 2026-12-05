// Copyright (c) 2025 EngineWire Contributors
// audit_import: the assets asked for, judged, as a report.
#include "Domains/AssetWorkflow/ImportCleanup/McpImportCleanup.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Texture2D.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPathsRefusal.h"
#include "HAL/IConsoleManager.h"
#include "UObject/ObjectRedirector.h"

namespace McpImportCleanup {
FSpec SpecOf(const TSharedPtr<FJsonObject> &Payload) {
  FSpec Spec;
  Spec.MinSizeCm = GetJsonNumberField(Payload, TEXT("minSizeCm"), Spec.MinSizeCm);
  Spec.MaxSizeCm = GetJsonNumberField(Payload, TEXT("maxSizeCm"), Spec.MaxSizeCm);
  Spec.MaxTextureSize = GetJsonIntField(Payload, TEXT("maxTextureSize"), Spec.MaxTextureSize);
  Spec.NaniteTriangles = GetJsonIntField(Payload, TEXT("naniteTriangles"), Spec.NaniteTriangles);
  // Lightmap UVs matter only where static lighting is allowed: the project's own setting unless asked.
  const IConsoleVariable *Static = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AllowStaticLighting"));
  Spec.bStaticLighting = GetJsonBoolField(Payload, TEXT("staticLighting"), !Static || Static->GetInt() != 0);
  Spec.bNaming = GetJsonBoolField(Payload, TEXT("naming"), true);
  return Spec;
}

bool Gather(const TSharedPtr<FJsonObject> &Payload, TArray<UObject *> &Out, FString &OutError, FString &OutCode) {
  const int32 Max = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxAssets"), 500), 1, 5000);
  TArray<FString> Paths;
  const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
  if (Payload->TryGetArrayField(TEXT("paths"), Values)) {
    for (const TSharedPtr<FJsonValue> &Value : *Values) {
      Paths.Add(Value.IsValid() ? Value->AsString() : FString());
    }
  }
  const FString Folder = GetJsonStringField(Payload, TEXT("folder"));
  OutCode = TEXT("INVALID_ARGUMENT");
  if (Paths.Num() == 0 && Folder.IsEmpty()) {
    OutError = TEXT("Name the imported assets: paths, folder, or both");
    return false;
  }
  if (!Folder.IsEmpty()) {
    const FString Safe = SanitizeProjectRelativePath(Folder);
    if (Safe.IsEmpty()) {
      OutError = McpPathRefusalMessage(TEXT("folder"), Folder);
      OutCode = TEXT("SECURITY_VIOLATION");
      return false;
    }
    IAssetRegistry &Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Found;
    Registry.GetAssetsByPath(FName(*Safe), Found, true);
    Found.Sort([](const FAssetData &A, const FAssetData &B) { return A.PackageName.LexicalLess(B.PackageName); });
    for (const FAssetData &Data : Found) {
      if (!Data.IsRedirector()) {
        Paths.Add(MCP_ASSET_DATA_GET_OBJECT_PATH(Data));
      }
    }
  }
  // Counted before anything loads: a folder of thousands was loaded whole and only then refused.
  TArray<FString> Unique;
  for (const FString &Path : Paths) {
    Unique.AddUnique(Path);
  }
  if (Unique.Num() > Max) {
    OutError = FString::Printf(TEXT("%d assets, more than maxAssets %d: narrow the folder or raise maxAssets"), Unique.Num(), Max);
    return false;
  }
  for (const FString &Path : Unique) {
    const FString Safe = SanitizeProjectRelativePath(Path);
    UObject *Asset = Safe.IsEmpty() ? nullptr : McpLoadAsset(Safe);
    if (!Asset || Asset->IsA<UObjectRedirector>()) {
      OutError = FString::Printf(TEXT("No asset at %s"), *Path);
      OutCode = Safe.IsEmpty() ? TEXT("SECURITY_VIOLATION") : TEXT("ASSET_NOT_FOUND");
      return false;
    }
    Out.AddUnique(Asset);
  }
  if (Out.Num() == 0) {
    OutError = FString::Printf(TEXT("No assets under %s"), *Folder);
    OutCode = TEXT("NO_ASSETS");
    return false;
  }
  return true;
}

TArray<FFinding> JudgeAll(const TArray<UObject *> &Assets, const FSpec &Spec) {
  TArray<FFinding> Findings;
  TArray<UTexture2D *> Textures;
  for (UObject *Asset : Assets) {
    Judge(Asset, Spec, Findings);
    if (UTexture2D *Texture = Cast<UTexture2D>(Asset)) {
      Textures.Add(Texture);
    }
  }
  JudgeDuplicates(Textures, Findings);
  return Findings;
}

TSharedPtr<FJsonObject> ReportOf(const TArray<FFinding> &Findings, int32 Assets, int32 Max) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  const TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
  int32 Errors = 0, Warnings = 0, Fixable = 0;
  TArray<TSharedPtr<FJsonValue>> List;
  for (const FFinding &Finding : Findings) {
    Errors += Finding.bError ? 1 : 0;
    Warnings += Finding.bError ? 0 : 1;
    Fixable += Finding.bFixable ? 1 : 0;
    const TSharedPtr<FJsonObject> *Known = nullptr;
    TSharedPtr<FJsonObject> Rule = Rules->TryGetObjectField(Finding.Rule, Known) ? *Known : MakeShared<FJsonObject>();
    for (const TCHAR *Field : {TEXT("errors"), TEXT("warnings"), TEXT("fixable")}) {
      const bool bCounts = FCString::Strcmp(Field, TEXT("errors")) == 0 ? Finding.bError
                           : FCString::Strcmp(Field, TEXT("warnings")) == 0 ? !Finding.bError : Finding.bFixable;
      Rule->SetNumberField(Field, GetJsonNumberField(Rule, Field) + (bCounts ? 1 : 0));
    }
    Rules->SetObjectField(Finding.Rule, Rule);
    if (List.Num() < Max) {
      const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
      Each->SetStringField(TEXT("asset"), Finding.Asset);
      Each->SetStringField(TEXT("rule"), Finding.Rule);
      Each->SetStringField(TEXT("severity"), Finding.bError ? TEXT("error") : TEXT("warning"));
      Each->SetBoolField(TEXT("fixable"), Finding.bFixable);
      Each->SetStringField(TEXT("detail"), Finding.Detail);
      List.Add(MakeShared<FJsonValueObject>(Each));
    }
  }
  Out->SetStringField(TEXT("verdict"), Errors > 0 ? TEXT("fail") : TEXT("pass"));
  Out->SetNumberField(TEXT("assets"), Assets);
  Out->SetNumberField(TEXT("errors"), Errors);
  Out->SetNumberField(TEXT("warnings"), Warnings);
  Out->SetNumberField(TEXT("fixable"), Fixable);
  Out->SetObjectField(TEXT("rules"), Rules);
  Out->SetArrayField(TEXT("findings"), List);
  return Out;
}

bool HandleAuditImport(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket) {
  TArray<UObject *> Assets;
  FString Error, Code;
  if (!Gather(Payload, Assets, Error, Code)) {
    Bridge->SendAutomationError(Socket, RequestId, Error, *Code);
    return true;
  }
  const TArray<FFinding> Findings = JudgeAll(Assets, SpecOf(Payload));
  const TSharedPtr<FJsonObject> Report = ReportOf(Findings, Assets.Num(), FMath::Clamp(GetJsonIntField(Payload, TEXT("maxFindings"), 200), 1, 2000));
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("Import audited: %s, %d errors and %d warnings over %d assets"),
                                                 *GetJsonStringField(Report, TEXT("verdict")),
                                                 static_cast<int32>(GetJsonNumberField(Report, TEXT("errors"))),
                                                 static_cast<int32>(GetJsonNumberField(Report, TEXT("warnings"))), Assets.Num()),
                                 Report);
  return true;
}
} // namespace McpImportCleanup

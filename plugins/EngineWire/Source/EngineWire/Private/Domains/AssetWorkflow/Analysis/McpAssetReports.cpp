// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Analysis/McpAssetConfigRefs.h"
#include "Core/Security/McpReplyJudge.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/World.h"

namespace
{
/** One report row: the asset's name, object path and class. */
TSharedPtr<FJsonObject> ReportAssetRow(const FAssetData &Asset) {
  TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
  Row->SetStringField(TEXT("name"), Asset.AssetName.ToString());
  Row->SetStringField(TEXT("path"), MCP_ASSET_DATA_GET_SOFT_PATH(Asset));
  Row->SetStringField(TEXT("class"), MCP_ASSET_DATA_GET_CLASS_PATH(Asset));
  return Row;
}
} // namespace

bool UEngineWireSubsystem::HandleGenerateReport(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Directory;
  Payload->TryGetStringField(TEXT("directory"), Directory);
  if (Directory.IsEmpty()) {
    Directory = TEXT("/Game");
  }

  McpAssetPathCanonical::MapContentRootInline(Directory);

  FString ReportType;
  Payload->TryGetStringField(TEXT("reportType"), ReportType);
  if (ReportType.IsEmpty()) {
    ReportType = TEXT("Summary");
  }

  FString OutputPath;
  Payload->TryGetStringField(TEXT("outputPath"), OutputPath);

  FAssetRegistryModule &AssetRegistryModule =
      FModuleManager::LoadModuleChecked<FAssetRegistryModule>(
          TEXT("AssetRegistry"));
  FARFilter Filter;
  Filter.bRecursivePaths = true;
  if (!Directory.IsEmpty()) {
    Filter.PackagePaths.Add(FName(*Directory));
  }

  // NOTE: ScanPathsSynchronous() was removed to prevent GameThread blocking.
  // Asset listing uses cached AssetRegistry data exclusively.
  // LIMITATION: Assets not yet indexed by the editor's background scanner
  // will NOT appear. Use Content Browser "Rescan".
  // Only what the caller may see (with no directory a report reads all of /Game), so the rows, assetCount, scanned and
  // the report file hold nothing else.
  TArray<FAssetData> AssetList;
  McpHandlerUtils::GetHeldAssets(AssetRegistryModule.Get(), Filter, AssetList);
  const int32 Scanned = AssetList.Num();
  const bool bUnreferenced = ReportType.Equals(TEXT("unreferenced"), ESearchCase::IgnoreCase);
  TArray<TSharedPtr<FJsonValue>> ConfigRows;
  // unreferenced: only the assets no other package uses, hard or soft, as the packages on disk record it. A level is
  // where play starts and a redirector stands in for a moved asset, so neither is listed. A caller held to paths counts
  // only the referencers it may be told of (an actor's own file beside a level by that level's map), as audit_project
  // does: whether another team's package uses its asset is not its to learn, so its list never moves when that team
  // adds, saves or deletes such a use. Its delete refuses an asset that content outside its paths still uses, force or
  // not, so a listed asset another team uses is never taken from them.
  if (bUnreferenced) {
    IAssetRegistry &Registry = AssetRegistryModule.Get();
    AssetList.RemoveAll([&Registry](const FAssetData &Asset) {
      if (Asset.IsRedirector() || Asset.GetClass() == UWorld::StaticClass()) {
        return true;
      }
      TArray<FName> Referencers;
      Registry.GetReferencers(Asset.PackageName, Referencers);
      return Referencers.ContainsByPredicate([&Asset](const FName &Referencer) {
        return Referencer != Asset.PackageName && McpHandlerUtils::HeldPackage(McpReplyJudge::AnswersTo(Referencer.ToString()));
      });
    });
    // Nor one a config file names (a default map or game mode, the parent materials an importer copies from): the
    // registry never sees that reference, and deleting such an asset breaks the setting. It is listed apart, with the
    // files that name it, so a cleanup never takes it for unused.
    const TMap<FString, TArray<FString>> Named = McpConfigNamedPackages();
    AssetList.RemoveAll([&Named, &ConfigRows](const FAssetData &Asset) {
      const TArray<FString> *Files = Named.Find(Asset.PackageName.ToString());
      if (Files != nullptr) {
        TArray<TSharedPtr<FJsonValue>> FileValues = McpHandlerUtils::ToJsonStringArray(*Files);
        TSharedPtr<FJsonObject> Row = ReportAssetRow(Asset);
        Row->SetArrayField(TEXT("configFiles"), FileValues);
        ConfigRows.Add(MakeShared<FJsonValueObject>(Row));
      }
      return Files != nullptr;
    });
  }

  TArray<TSharedPtr<FJsonValue>> AssetsArray;
  for (const FAssetData &Asset : AssetList) {
    AssetsArray.Add(MakeShared<FJsonValueObject>(ReportAssetRow(Asset)));
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("directory"), Directory);
  Resp->SetStringField(TEXT("reportType"), ReportType);
  Resp->SetNumberField(TEXT("assetCount"), AssetList.Num());
  Resp->SetNumberField(TEXT("scanned"), Scanned);
  Resp->SetArrayField(TEXT("assets"), AssetsArray);
  if (bUnreferenced) {
    Resp->SetArrayField(TEXT("configReferenced"), ConfigRows);
  }

  bool bFileWritten = false;
  if (!OutputPath.IsEmpty()) {
    // The shared project-file resolver: traversal, device names, containment, and no link on the way (a checked
    // spelling alone let a symbolic link under the project carry the report outside it).
    FString AbsoluteOutput;
    FString PathError;
    if (!McpResolveProjectFilePath(OutputPath, AbsoluteOutput, PathError)) {
      SendAutomationError(Socket, RequestId, PathError, TEXT("SECURITY_VIOLATION"));
      return true;
    }

    FString FileContents;
    FJsonSerializer::Serialize(Resp.ToSharedRef(), TJsonWriterFactory<>::Create(&FileContents));
    FString WriteError;
    bFileWritten = McpWriteProjectText(AbsoluteOutput, FileContents, WriteError);
    if (!bFileWritten) {
      UE_LOG(LogEngineWireSubsystem, Warning, TEXT("%s"), *WriteError); // the reply's warnings say why
    }
  }

  if (!OutputPath.IsEmpty()) {
    Resp->SetStringField(TEXT("outputPath"), OutputPath);
    Resp->SetBoolField(TEXT("fileWritten"), bFileWritten);
  }

  const bool bHeld = McpCapabilityPrincipal::ActiveRequestIsPathRestricted();
  const FString Message = !bUnreferenced ? FString(TEXT("Asset report generated"))
      : FString::Printf(TEXT("%d of %d asset(s) under %s are unreferenced: no saved package%s refers to them and no project config "
                             "file names them. %d more are named only in config files (configReferenced, with the files that name "
                             "them): not candidates to delete. A primary asset the asset manager cooks, or one code loads by path, "
                             "can still be in use.%s"), AssetList.Num(), Scanned, *Directory,
                        bHeld ? TEXT(" in the paths this caller may use") : TEXT(""), ConfigRows.Num(),
                        bHeld ? TEXT(" Content outside those paths is not read, and a delete keeps an asset it still uses.") : TEXT(""));
  SendAutomationResponse(Socket, RequestId, true, Message, Resp, FString());
  return true;
}

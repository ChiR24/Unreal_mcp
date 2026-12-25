// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Domains/AssetWorkflow/Operations/McpAssetContentSourceRoots.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Domains/AssetWorkflow/Operations/Delete/McpMigrateGroup.h"
#include "Misc/Paths.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Modules/ModuleManager.h"

namespace
{
/** Package files and their editor-side sidecars, relative to Dir. */
void FindPackageFiles(const FString& Dir, TArray<FString>& OutRelative)
{
	static const TCHAR* Patterns[] = {TEXT("*.uasset"), TEXT("*.umap"), TEXT("*.uexp"), TEXT("*.ubulk")};
	for (const TCHAR* Pattern : Patterns)
	{
		TArray<FString> Found;
		IFileManager::Get().FindFilesRecursive(Found, *Dir, Pattern, true, false, false);
		for (const FString& Abs : Found)
		{
			FString Relative = Abs;
			FPaths::MakePathRelativeTo(Relative, *(Dir / TEXT("")));
			OutRelative.Add(Relative);
		}
	}
	OutRelative.Sort();
}
} // namespace

bool UEngineWireSubsystem::HandleMigrateAssets(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString SourceRoot;
  if (!Payload->TryGetStringField(TEXT("sourceRoot"), SourceRoot) || SourceRoot.IsEmpty()) {
    SendAutomationError(
        Socket, RequestId,
        FString::Printf(TEXT("sourceRoot required. Allowed: %s. Use list_content_sources to discover ids."),
                        *FString::Join(McpContentSources::AllRootTokens(), TEXT(", "))),
        TEXT("INVALID_ARGUMENT"));
    return true;
  }
  FString SourceId;
  Payload->TryGetStringField(TEXT("sourceId"), SourceId);

  FString SourceDir, ResolveError;
  if (!McpContentSources::ResolveSourceDir(SourceRoot, SourceId, SourceDir, ResolveError)) {
    SendAutomationResponse(Socket, RequestId, false, ResolveError, nullptr,
                           ResolveError.StartsWith(TEXT("SECURITY_VIOLATION"))
                               ? TEXT("SECURITY_VIOLATION")
                               : TEXT("INVALID_ARGUMENT"));
    return true;
  }
  if (!IFileManager::Get().DirectoryExists(*SourceDir)) {
    SendAutomationError(
        Socket, RequestId,
        FString::Printf(TEXT("Source directory does not exist: %s"), *SourceDir),
        TEXT("NOT_FOUND"));
    return true;
  }

  FString ContentDir = McpContentSources::ContentDirFor(SourceDir);
  FString SubPath;
  if (Payload->TryGetStringField(TEXT("subPath"), SubPath) && !SubPath.IsEmpty()) {
    FString ScopedDir, SubError;
    if (!McpContentSources::ResolveSourceDir(SourceRoot,
                                             SourceId.IsEmpty() ? SubPath : SourceId / SubPath,
                                             ScopedDir, SubError)) {
      SendAutomationResponse(Socket, RequestId, false, SubError, nullptr, TEXT("SECURITY_VIOLATION"));
      return true;
    }
    const FString Scoped = FPaths::Combine(ContentDir, SubPath);
    ContentDir = IFileManager::Get().DirectoryExists(*Scoped) ? Scoped : ScopedDir;
  }

  // The project's own content is read here as files, past the packages the gate checks: a path-restricted caller
  // copies from it only inside its prefixes, and from the project's plugins not at all.
  const FMcpCapabilityPrincipal *Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
  if (Caller && Caller->IsPathRestricted() && (SourceRoot == TEXT("projectPlugins") || SourceRoot == TEXT("projectContent"))) {
    FString SourcePackage = TEXT("/Game");
    for (const FString *Part : {&SourceId, &SubPath}) {
      SourcePackage = Part->IsEmpty() ? SourcePackage : SourcePackage / *Part;
    }
    if (SourceRoot == TEXT("projectPlugins") || !McpCapabilityPrincipal::ActiveRequestPermitsPath(SourcePackage)) {
      SendAutomationResponse(Socket, RequestId, false,
                             TEXT("This project's own content outside the allowed paths is not a migration source for a path-restricted principal."),
                             nullptr, TEXT("PATH_NOT_PERMITTED"));
      return true;
    }
  }

  TArray<FString> RelativeFiles;
  FindPackageFiles(ContentDir, RelativeFiles);
  if (RelativeFiles.Num() == 0) {
    SendAutomationError(
        Socket, RequestId,
        FString::Printf(TEXT("No .uasset/.umap packages found under %s"), *ContentDir),
        TEXT("NOT_FOUND"));
    return true;
  }

  // /Game subfolder the source tree lands in. Default "/Game" reproduces the
  // source's own layout, which is the only arrangement that keeps the
  // /Game/... references stored INSIDE the copied packages resolvable — a raw
  // package copy cannot rewrite them.
  FString DestinationPath = TEXT("/Game");
  Payload->TryGetStringField(TEXT("destinationPath"), DestinationPath);
  // Not a bare prefix test: "/GameFoo" passed it and landed in Content/Foo while the reply named /GameFoo.
  if (DestinationPath != TEXT("/Game") && !DestinationPath.StartsWith(TEXT("/Game/"))) {
    SendAutomationError(Socket, RequestId,
                        TEXT("destinationPath must be under /Game."),
                        TEXT("INVALID_PATH"));
    return true;
  }
  if (DestinationPath.Contains(TEXT(".."))) {
    SendAutomationResponse(Socket, RequestId, false,
                           TEXT("SECURITY_VIOLATION: destinationPath must not contain '..'"),
                           nullptr, TEXT("SECURITY_VIOLATION"));
    return true;
  }
  FString DestRelative = DestinationPath;
  DestRelative.RemoveFromStart(TEXT("/Game"));
  DestRelative.RemoveFromStart(TEXT("/"));
  const bool bStructurePreserved = DestRelative.IsEmpty();

  const int32 MaxPackages = GetJsonIntField(Payload, TEXT("maxPackages"), 4000);
  if (RelativeFiles.Num() > MaxPackages) {
    SendAutomationError(
        Socket, RequestId,
        FString::Printf(TEXT("Source holds %d files, above maxPackages %d. Narrow with subPath or raise maxPackages."),
                        RelativeFiles.Num(), MaxPackages),
        TEXT("LIMIT_EXCEEDED"));
    return true;
  }

  bool bOverwrite = false;
  Payload->TryGetBoolField(TEXT("overwrite"), bOverwrite);
  bool bDryRun = false;
  Payload->TryGetBoolField(TEXT("dryRun"), bDryRun);

  const FString DestContentDir =
      FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), DestRelative));

  int32 Copied = 0, Skipped = 0, Failed = 0;
  TArray<TSharedPtr<FJsonValue>> Sample;
  TArray<TSharedPtr<FJsonValue>> Failures;
  TMap<FString, TArray<FString>> Groups;
  for (const FString& Relative : RelativeFiles) Groups.FindOrAdd(FPaths::GetBaseFilename(Relative, false)).Add(Relative);
  for (const auto& Group : Groups) {
    FString Why;
    bool bSkipped = false;
    const FString TargetPackage = DestinationPath / Group.Key;
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(TargetPackage) || (bOverwrite && FindPackage(nullptr, *TargetPackage))) {
      Failed += Group.Value.Num();
      if (Failures.Num() < 20) Failures.Add(MakeShared<FJsonValueString>(TEXT("Destination is loaded or outside the permitted paths.")));
      continue;
    }
    if (!McpMigrate::CopyGroup(ContentDir, DestContentDir, Group.Value, bOverwrite, bDryRun, bSkipped, Why)) {
      Failed += Group.Value.Num();
      if (Failures.Num() < 20) Failures.Add(MakeShared<FJsonValueString>(Group.Key + TEXT(": ") + Why));
      continue;
    }
    if (bSkipped) { Skipped += Group.Value.Num(); continue; }
    Copied += Group.Value.Num();
    if (Sample.Num() < 40) Sample.Add(MakeShared<FJsonValueString>(DestinationPath / Group.Key));
  }

  if (!bDryRun && Copied > 0) {
    FAssetRegistryModule &Registry =
        FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
    Registry.Get().ScanPathsSynchronous({DestinationPath}, /*bForceRescan*/ true);
  }

  TArray<TSharedPtr<FJsonValue>> Warnings;
  if (!bStructurePreserved) {
    Warnings.Add(MakeShared<FJsonValueString>(FString::Printf(
        TEXT("destinationPath '%s' relocates the tree. References stored inside the copied packages still point at their original /Game paths and will resolve only if those paths also exist. Use the default '/Game' to keep them intact."),
        *DestinationPath)));
  }
  if (Failed > 0) {
    Warnings.Add(MakeShared<FJsonValueString>(
        TEXT("Some files failed to copy; they may be read-only or locked by the editor.")));
  }

  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetStringField(TEXT("sourceDirectory"), ContentDir);
  Result->SetStringField(TEXT("destinationPath"), DestinationPath);
  Result->SetNumberField(TEXT("copiedCount"), Copied);
  Result->SetNumberField(TEXT("skippedCount"), Skipped);
  Result->SetNumberField(TEXT("failedCount"), Failed);
  Result->SetNumberField(TEXT("totalFiles"), RelativeFiles.Num());
  Result->SetBoolField(TEXT("dryRun"), bDryRun);
  Result->SetStringField(TEXT("referenceIntegrity"),
                         bStructurePreserved ? TEXT("preserved") : TEXT("at-risk"));
  Result->SetArrayField(TEXT("packagePaths"), Sample);
  Result->SetArrayField(TEXT("failedFiles"), Failures);
  Result->SetArrayField(TEXT("warnings"), Warnings);
  SendAutomationResponse(
      Socket, RequestId, Failed == 0,
      FString::Printf(TEXT("%s %d file(s) into %s (%d skipped, %d failed)."),
                      bDryRun ? TEXT("Would migrate") : TEXT("Migrated"), Copied,
                      *DestinationPath, Skipped, Failed),
      Result, Failed == 0 ? TEXT("") : TEXT("PARTIAL_FAILURE"));
  return true;
}

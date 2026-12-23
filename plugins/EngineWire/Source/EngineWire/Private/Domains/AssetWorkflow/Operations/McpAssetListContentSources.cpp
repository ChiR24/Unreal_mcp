// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Domains/AssetWorkflow/Operations/McpAssetContentSourceRoots.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "McpFabProvider.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Interfaces/IPluginManager.h"

namespace
{
/** One candidate source, resolved cheaply. Package counting happens per page. */
struct FContentSourceEntry
{
	FString Root;
	FString Id;
	FString Kind;
	FString Dir;
	bool bIsFeaturePack = false;
};

int32 CountPackages(const FString& Dir)
{
	TArray<FString> Found;
	IFileManager::Get().FindFilesRecursive(Found, *Dir, TEXT("*.uasset"), true, false, false);
	const int32 Assets = Found.Num();
	Found.Reset();
	IFileManager::Get().FindFilesRecursive(Found, *Dir, TEXT("*.umap"), true, false, false);
	return Assets + Found.Num();
}

TSharedPtr<FJsonObject> DescribeEntry(const FContentSourceEntry& Entry, bool bIncludeCounts)
{
	TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("sourceRoot"), Entry.Root);
	Json->SetStringField(TEXT("sourceId"), Entry.Id);
	Json->SetStringField(TEXT("kind"), Entry.Kind);
	if (Entry.bIsFeaturePack)
	{
		Json->SetBoolField(TEXT("hasContentFolder"), false);
		// .upack is a packed archive, not a loose content tree, so the
		// copy-based migrate path cannot consume it.
		Json->SetBoolField(TEXT("migratable"), false);
		Json->SetStringField(TEXT("note"), TEXT("Packed archive; add via the editor's Add Feature Pack, not migrate_assets."));
		return Json;
	}
	const FString ContentDir = McpContentSources::ContentDirFor(Entry.Dir);
	Json->SetBoolField(TEXT("hasContentFolder"), ContentDir != Entry.Dir);
	// A pack is migratable when it actually holds packages; empty scaffolding
	// directories are listed but flagged, so a caller does not burn a migrate
	// call discovering there was nothing to copy.
	const int32 PackageCount = CountPackages(ContentDir);
	Json->SetBoolField(TEXT("migratable"), PackageCount > 0);
	if (bIncludeCounts)
	{
		Json->SetNumberField(TEXT("packageCount"), PackageCount);
	}
	return Json;
}

/**
 * Where the store plugin that holds Module stands in this editor. The provider only says whether EngineWire can call
 * the module now, which is false for a plugin that is absent, installed but not enabled, or enabled but out of the
 * reach of this EngineWire build; the plugin list tells those apart.
 */
FString StorePluginState(const TCHAR* Store, const FName Module)
{
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		if (!Plugin->GetDescriptor().Modules.ContainsByPredicate([Module](const FModuleDescriptor& M) { return M.Name == Module; }))
		{
			continue;
		}
		return Plugin->IsEnabled()
			? FString::Printf(TEXT("The %s plugin is enabled, but this EngineWire build cannot reach it (EngineWireFab was built without it or is not loaded)"), Store)
			: FString::Printf(TEXT("The %s plugin (%s) is installed but not enabled in this editor"), Store, *Plugin->GetName());
	}
	return FString::Printf(TEXT("This editor has no %s plugin"), Store);
}

/**
 * Why a root's directory is not on this machine, from what this editor can check: an override that names nothing,
 * a store plugin that is absent, not enabled or out of reach, or an install that leaves the folder out. A caller
 * that cannot look at the disk otherwise cannot tell a wrong path from content that was never there.
 */
FString MissingRootReason(const FString& Root, const FString& Dir)
{
	const TCHAR* Override = Root == TEXT("fabLibrary") ? TEXT("MCP_FAB_LIBRARY_DIR")
		: Root == TEXT("megascansLibrary") ? TEXT("MCP_MEGASCANS_LIBRARY_DIR") : nullptr;
	if (Override && !FPlatformMisc::GetEnvironmentVariable(Override).IsEmpty())
	{
		return FString::Printf(TEXT("%s names %s, which does not exist."), Override, *Dir);
	}
	const IMcpFabProvider* Provider = GetMcpFabProvider();
	if (Root == TEXT("fabLibrary"))
	{
		return Provider && Provider->IsFabAvailable()
			? FString::Printf(TEXT("Fab has downloaded nothing to this machine yet: its cache folder %s does not exist."), *Dir)
			: FString::Printf(TEXT("%s, so EngineWire downloads no Fab content here, and there is no Fab cache folder at %s. Set MCP_FAB_LIBRARY_DIR to a folder of Fab packs downloaded elsewhere to use them here."),
				*StorePluginState(TEXT("Fab"), TEXT("Fab")), *Dir);
	}
	if (Root == TEXT("megascansLibrary"))
	{
		const FString Lead = Provider && Provider->IsMegascansAvailable()
			? FString(TEXT("Nothing has been downloaded with Quixel Bridge here:"))
			: StorePluginState(TEXT("Quixel Bridge"), TEXT("MegascansPlugin")) + TEXT(", and there is");
		return FString::Printf(TEXT("%s no Quixel Bridge library at %s. Set MCP_MEGASCANS_LIBRARY_DIR when one is elsewhere."), *Lead, *Dir);
	}
	if (Root == TEXT("engineTemplates") || Root == TEXT("engineFeaturePacks"))
	{
		const FString Leaf = Root == TEXT("engineTemplates") ? TEXT("Templates") : TEXT("FeaturePacks");
		return FString::Printf(TEXT("This engine install has no %s folder (looked in %s and %s): engines built from source or for containers often leave it out."),
			*Leaf, *FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineDir(), Leaf)), *Dir);
	}
	return Root == TEXT("projectPlugins") ? FString(TEXT("This project has no Plugins folder."))
		: FString::Printf(TEXT("%s does not exist."), *Dir);
}

void CollectSubdirectories(const FString& RootDir, TArray<FString>& OutNames)
{
	IFileManager::Get().FindFiles(OutNames, *(RootDir / TEXT("*")), false, true);
	OutNames.Sort();
}

/** Plugin roots nest one level (Runtime/, Editor/, ...); recurse a single step. */
void CollectPluginEntries(const FString& Root, const FString& RootDir, const FString& Name,
                          const FString& NameFilter, TArray<FContentSourceEntry>& Out)
{
	const FString Dir = RootDir / Name;
	TArray<FString> UPlugins;
	IFileManager::Get().FindFiles(UPlugins, *(Dir / TEXT("*.uplugin")), true, false);
	if (UPlugins.Num() > 0)
	{
		// The filter was read for nested plugins only, so every plugin of the project answered any filter.
		if (NameFilter.IsEmpty() || Name.Contains(NameFilter))
		{
			Out.Add({Root, Name, TEXT("plugin"), Dir, false});
		}
		return;
	}
	TArray<FString> Nested;
	CollectSubdirectories(Dir, Nested);
	for (const FString& Inner : Nested)
	{
		TArray<FString> InnerPlugins;
		IFileManager::Get().FindFiles(InnerPlugins, *(Dir / Inner / TEXT("*.uplugin")), true, false);
		const FString Id = Name / Inner;
		if (InnerPlugins.Num() > 0 && (NameFilter.IsEmpty() || Id.Contains(NameFilter)))
		{
			Out.Add({Root, Id, TEXT("plugin"), Dir / Inner, false});
		}
	}
}
} // namespace

bool UEngineWireSubsystem::HandleListContentSources(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString RootFilter;
  Payload->TryGetStringField(TEXT("sourceRoot"), RootFilter);
  bool bIncludeCounts = false;
  Payload->TryGetBoolField(TEXT("includePackageCounts"), bIncludeCounts);
  FString NameFilter;
  Payload->TryGetStringField(TEXT("filter"), NameFilter);

  TArray<FString> Roots;
  if (RootFilter.IsEmpty()) {
    Roots = McpContentSources::AllRootTokens();
  } else if (McpContentSources::ResolveRootDir(RootFilter).IsEmpty()) {
    SendAutomationError(
        Socket, RequestId,
        FString::Printf(TEXT("Unknown sourceRoot '%s'. Allowed: %s"), *RootFilter,
                        *FString::Join(McpContentSources::AllRootTokens(), TEXT(", "))),
        TEXT("INVALID_ARGUMENT"));
    return true;
  } else {
    Roots.Add(RootFilter);
  }

  TArray<FContentSourceEntry> Entries;
  TSharedPtr<FJsonObject> RootDirs = MakeShared<FJsonObject>();
  TArray<TSharedPtr<FJsonValue>> MissingRoots;
  TSharedPtr<FJsonObject> MissingReasons = MakeShared<FJsonObject>();

  for (const FString &Root : Roots) {
    const FString RootDir = McpContentSources::ResolveRootDir(Root);
    RootDirs->SetStringField(Root, RootDir);
    if (!IFileManager::Get().DirectoryExists(*RootDir)) {
      MissingRoots.Add(MakeShared<FJsonValueString>(Root));
      MissingReasons->SetStringField(Root, MissingRootReason(Root, RootDir));
      continue;
    }

    if (Root == TEXT("engineFeaturePacks")) {
      TArray<FString> Packs;
      IFileManager::Get().FindFiles(Packs, *(RootDir / TEXT("*.upack")), true, false);
      Packs.Sort();
      for (const FString &Pack : Packs) {
        if (NameFilter.IsEmpty() || Pack.Contains(NameFilter)) {
          Entries.Add({Root, Pack, TEXT("featurePack"), RootDir / Pack, true});
        }
      }
      continue;
    }

    const bool bIsPluginRoot =
        Root == TEXT("enginePlugins") || Root == TEXT("projectPlugins");
    const FString Kind = Root == TEXT("engineTemplates")    ? TEXT("template")
                         : Root == TEXT("megascansLibrary") ? TEXT("megascansPack")
                         : Root == TEXT("fabLibrary")       ? TEXT("fabPack")
                                                            : TEXT("contentFolder");

    TArray<FString> Names;
    CollectSubdirectories(RootDir, Names);
    for (const FString &Name : Names) {
      if (bIsPluginRoot) {
        CollectPluginEntries(Root, RootDir, Name, NameFilter, Entries);
        continue;
      }
      if (NameFilter.IsEmpty() || Name.Contains(NameFilter)) {
        Entries.Add({Root, Name, Kind, RootDir / Name, false});
      }
    }
  }

  // Bounded page. An unfiltered sweep of enginePlugins alone finds ~650
  // entries, and describing all of them recursively counts packages under every
  // one — a default call has to stay cheap in both bytes and disk work, so only
  // the page that is returned is described.
  const int32 PageSize = FMath::Clamp(GetJsonIntField(Payload, TEXT("limit"), 50), 1, 500);
  const int32 Start = FMath::Clamp(GetJsonIntField(Payload, TEXT("offset"), 0), 0, Entries.Num());
  const int32 End = FMath::Min(Start + PageSize, Entries.Num());

  TArray<TSharedPtr<FJsonValue>> Sources;
  for (int32 Index = Start; Index < End; ++Index) {
    Sources.Add(MakeShared<FJsonValueObject>(DescribeEntry(Entries[Index], bIncludeCounts)));
  }

  const bool bHasMore = End < Entries.Num();
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetArrayField(TEXT("sources"), Sources);
  Result->SetNumberField(TEXT("sourceCount"), Sources.Num());
  Result->SetNumberField(TEXT("totalCount"), Entries.Num());
  Result->SetNumberField(TEXT("limit"), PageSize);
  Result->SetNumberField(TEXT("offset"), Start);
  Result->SetBoolField(TEXT("hasMore"), bHasMore);
  Result->SetNumberField(TEXT("nextOffset"), bHasMore ? End : -1);
  Result->SetObjectField(TEXT("rootDirectories"), RootDirs);
  Result->SetArrayField(TEXT("missingRoots"), MissingRoots);
  FString Message = FString::Printf(TEXT("Returned %d of %d content source(s) across %d root(s)."),
                                    Sources.Num(), Entries.Num(), Roots.Num());
  if (MissingRoots.Num() > 0) {
    Result->SetObjectField(TEXT("missingRootReasons"), MissingReasons);
    Message += FString::Printf(TEXT(" %d root(s) are not on this machine: missingRootReasons says why."), MissingRoots.Num());
  }
  SendAutomationResponse(Socket, RequestId, true, Message, Result);
  return true;
}

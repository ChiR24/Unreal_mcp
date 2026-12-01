// Copyright (c) 2025 EngineWire Contributors
#pragma once

// UGC packs: a mod or DLC pack is a content plugin of the project (the Content Only or Game Feature template) cooked on
// its own against a release of the game (BuildCookRun -DLCName=<pack> -BasedOnReleaseVersion=<release>) and mounted by
// the shipped game. Such a pack ships only what the game can load from it: content, no code; every plugin its content
// uses named among its dependencies and shipped by the game; no editor-only content; and nothing in the game holding a
// hard reference to it, or the game would not load without it. Facts reads the engine; the judge is pure.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpUgc
{
// One thing found: its check and where (a package, a plugin).
struct FFinding
{
	FString Check, At;
};

struct FFacts
{
	FString Name, Folder, Mount, VersionName, Release;
	bool bFound = false, bGameFeature = false;
	int32 Packages = 0;
	TArray<FString> Declared;
	TArray<FString> Used;
	TArray<FFinding> Findings;
};

/** The plugin that owns a package: its content mount (/Name/...) or, for /Script/<Module>, the plugin with that module. Empty for the game and the engine. */
FString OwnerPlugin(const FString& PackageName);

/** The packages under a mount (/Name/), as the asset registry has them after a scan. */
TArray<FName> PackagesUnder(const FString& Mount);

/** The plugins (other than the pack) that the content of these packages uses in the game, by hard or soft reference. */
TArray<FString> PluginsUsed(const TArray<FName>& Packages, const FString& Pack);

FFacts ReadFacts(const FString& PluginName);

/** Whether a check is a problem (the pack does not ship or load as meant) rather than a note. */
bool IsProblem(const FString& Check);

/** Whether release A comes before release B: version names compared part by part, numbers as numbers. */
bool ReleaseBefore(const FString& A, const FString& B);

/** The package_project arguments that cook the pack against Release, or (bRelease) make that release of the game. */
TSharedPtr<FJsonObject> PackageWith(const FString& Pack, const FString& Release, bool bRelease);

TSharedPtr<FJsonObject> Verify(const FFacts& Facts);

bool HandleVerifyUgcPack(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeUgcPack(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpUgc

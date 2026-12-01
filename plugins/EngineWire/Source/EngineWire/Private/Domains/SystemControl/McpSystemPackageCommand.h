// The BuildCookRun command line package_project runs: the maps it cooks, a release or DLC it makes, and the line itself.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace McpPackageCommand
{
// A release (-createreleaseversion) is what a DLC is cooked against: the DLC's cook leaves out what the release holds.
struct FRelease
{
	FString Create, Dlc, BasedOn;
};

// A release or plugin name UAT takes as one argument: letters, digits, '_', '-' and '.', at most 64.
bool IsPlainName(const FString& Name);

// The payload's maps as UAT's '+'-joined package paths; false with OutError for one it cannot take.
bool CollectMaps(const TSharedPtr<FJsonObject>& Payload, FString& OutMaps, FString& OutError);

// cookOnly cooks the content for the platform and stops there: no stage, pak, package or archive.
FString BuildCommandLine(const FString& ProjectPath, const FString& Platform, const FString& Configuration,
                         const FString& ArchiveDir, const FString& Maps, const FString& Target, bool bPak, bool bBuild,
                         bool bCookOnly, const FRelease& Release);
}

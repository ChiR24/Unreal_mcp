#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class ULevel;
class UPackage;

namespace McpLevelHandlers {
/** unsavedPackages (the level and asset packages a level load would prompt for, first 100) and unsavedPackageCount, of those the caller is told of (McpToldBlockingDirtyPackages); returns those packages. A DIRTY_PACKAGES refusal names what is left with it. */
TArray<UPackage*> AddBlockingDirtyPackages(const TSharedPtr<FJsonObject>& Result);
/** The first package's name, or "none". */
FString FirstPackageName(const TArray<UPackage*>& Packages);
/** unsaved (the level's package or one of its external actor packages is dirty; left out for a level outside a held caller's paths), unsavedPackages (the level and asset packages a level load would prompt for, first 100) and unsavedPackageCount. */
void AddUnsavedState(const TSharedPtr<FJsonObject>& Result, const ULevel* Level);
/** Saves every package a level load would prompt for that the caller is told of, and counts only those; OutFailedNames, when given, gets each package that would not save (an unsaved template level under /Temp has nowhere to go). */
bool SaveBlockingDirtyPackagesForLevelLoad(int32& OutInitialWorldPackages, int32& OutInitialContentPackages, int32& OutRemainingWorldPackages, int32& OutRemainingContentPackages, int32& OutFailedPackages, TArray<FString>* OutFailedNames = nullptr);
} // namespace McpLevelHandlers

// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace McpPackageJobs
{
struct FJob;
}

// What a packaged game's smoke run (launch_build) looked like. A run that started, loaded its level and logged no error
// was answered as good though nobody had seen it, so a game that was black from end to end passed. The game takes its
// pictures itself, by switches every engine has: no plugin goes into the package for it. A Shipping build has none of
// them, and its run is told as one nobody saw.
namespace McpBuildRun
{
/** What the names of the pictures begin with. The game's log repeats every order for one, a line that is not the game's. */
constexpr const TCHAR* PicturePrefix = TEXT("McpRun_");

/** A moment of the run as files of this project: the world alone, and the screen with the menus and the HUD over it. One
 *  of the two may be missing (the game was ended while it wrote it). */
struct FMoment
{
	FString World;
	FString Screen;
	double AtSeconds = 0.0;
};

/** launch_build's look and lookThreshold into Job, with the size of its pictures and, where no map is asked for, the level
 *  the look was kept in. False with why when that look cannot be held against a run. */
bool ReadLook(const TSharedPtr<FJsonObject>& Payload, McpPackageJobs::FJob& Job, FString& OutCode, FString& OutError);

/** The switches by which the game run as JobId takes its pictures (any configuration but Shipping), drawn as Quality has it. */
FString PictureSwitches(const FString& JobId, const TArray<FString>& Quality);

/** Once the run has ended: its first and its last moment into this project's Saved/Screenshots, and out of the packaged
 *  game's own Saved folder everything else those switches had it write. */
void CollectPictures(const FString& JobId, McpPackageJobs::FJob& Job);

/** package_status of a run that has ended: its moments on one sheet, how much of each shows anything, the last one held
 *  against the run's look, and a warning for a run that ended black and for one nobody saw. */
void AppendPictures(const McpPackageJobs::FJob& Job, const TSharedPtr<FJsonObject>& Result);
}

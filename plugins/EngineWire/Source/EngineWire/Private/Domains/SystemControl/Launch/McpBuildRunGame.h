// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

namespace McpBuildRun
{
#if PLATFORM_WINDOWS || PLATFORM_LINUX
/** The packaged game of the editor's own platform: package_project archives it under <archive>/<Folder>, its binaries in
 *  <Folder>/<Project>/Binaries/<Bin>, named <Project><Ext> (Development) or <Project>-<Bin>-<Configuration><Ext>. */
struct FLayout
{
	const TCHAR* Folder;
	const TCHAR* Bin;
	const TCHAR* Ext;
};
#if PLATFORM_WINDOWS
constexpr FLayout HostLayout{TEXT("Windows"), TEXT("Win64"), TEXT(".exe")};
#else
constexpr FLayout HostLayout{TEXT("Linux"), TEXT("Linux"), TEXT("")};
#endif

/** The real game executable under ArchiveDir, not the bootstrap one at its root (the .exe or .sh there): killing the
 *  bootstrap would orphan the game it had started. Empty when none is there. OutProjectArg: what comes first on its command
 *  line where it is the engine's own program, which has to be told its project. */
FString FindGame(const FString& ArchiveDir, FString& OutProjectArg);
#endif
}

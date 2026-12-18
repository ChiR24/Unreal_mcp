#pragma once

// A file a replace moved aside and never put back (the editor stopped between moving it aside and putting the new file
// at its name), found beside the name and put back there by the next replace of that name, which then writes nothing
// and says so.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"

#if !PLATFORM_WINDOWS
#include <dirent.h>
#include <signal.h>

namespace McpProjectFileOpen
{
// The process that moved Name aside from Leaf (Name is ".<Leaf, cut to fit>.mcp-aside-<process>-<n>"); 0 when Name is
// not such a name.
inline uint32 AsideMaker(const FString& Name, const FString& Leaf)
{
	const int32 At = Name.Find(TEXT(".mcp-aside-"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	FString Process, Count;
	if (At < 1 || !Name.RightChop(At + 11).Split(TEXT("-"), &Process, &Count)) return 0;
	for (const FString& Part : {Process, Count})
	{
		if (Part.IsEmpty() || Part.Len() > 10) return 0;
		for (const TCHAR Each : Part) if (!FChar::IsDigit(Each)) return 0;
	}
	const int64 Maker = FCString::Atoi64(*Process);
	return Maker > 0 && Maker <= MAX_int32 && BesideWith(Leaf, Name.RightChop(At)).Equals(Name, ESearchCase::CaseSensitive) ? uint32(Maker) : 0;
}

// Before a replace of Leaf in Folder: when no file is at Leaf and one plain file beside it was moved aside from it by a
// process that is no longer running, that file is put back at Leaf (a move that never replaces a file) and the reply
// says so; with more than one, none is moved and they are named. Empty when there is none, or when a file is at Leaf.
// A file moved aside by this process or another one still running is its replace's own, and is left alone.
inline FString PutBackLeftAside(int Folder, const FString& Leaf)
{
	int Error = 0;
	if (StampIn(Folder, Leaf, Error).bValid || Error != ENOENT) return FString();
	const int Listed = openat(Folder, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	DIR* const List = Listed >= 0 ? fdopendir(Listed) : nullptr;
	if (!List && Listed >= 0) close(Listed);
	TArray<FString> Left;
	while (const dirent* Entry = List ? readdir(List) : nullptr)
	{
		const FString Name = UTF8_TO_TCHAR(Entry->d_name);
		const uint32 Maker = AsideMaker(Name, Leaf);
		if (Maker == 0 || Maker == uint32(FPlatformProcess::GetCurrentProcessId()) || kill(pid_t(Maker), 0) == 0 || errno != ESRCH) continue;
		if (StampIn(Folder, Name, Error).bValid) Left.Add(Name);
	}
	if (List) closedir(List);
	if (Left.Num() > 1) return FString::Printf(TEXT("no file is at the name, and replaces that did not finish left files beside it, kept there: %s"), *FString::Join(Left, TEXT(", ")));
	if (Left.Num() == 0) return FString();
	if (!MoveWhereNone(Folder, Left[0], Leaf)) return FString::Printf(TEXT("a replace that did not finish left the file that was there beside it as %s, and it could not be put back"), *Left[0]);
	return FString::Printf(TEXT("a replace that did not finish had left the file that was there beside it as %s, and it was put back at the name first"), *Left[0]);
}
} // namespace McpProjectFileOpen
#endif

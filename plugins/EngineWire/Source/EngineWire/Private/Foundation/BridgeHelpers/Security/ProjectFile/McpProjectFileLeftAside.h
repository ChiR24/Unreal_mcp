#pragma once

// A replace that stopped half way (the editor stopped after moving the file at a name aside, before putting its new
// file there), found beside the name and undone by the next replace of that name, which then writes nothing and says so.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileStage.h"

#if !PLATFORM_WINDOWS
#include <dirent.h>
#include <signal.h>

namespace McpProjectFileOpen
{
// The process that made Name beside Leaf as a name of Kind and the number it gave it (".<Leaf>.<Kind>-<process>-<n>",
// made by BesideName for this very Leaf: a cut leaf carries the hash of the whole), as one key (process << 32 | n); 0
// when Name is not such a name.
inline uint64 BesideMaker(const FString& Name, const FString& Leaf, const TCHAR* Kind)
{
	const FString Mark = FString::Printf(TEXT(".%s-"), Kind);
	const int32 At = Name.Find(Mark, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	FString Process, Count;
	if (At < 1 || !Name.RightChop(At + Mark.Len()).Split(TEXT("-"), &Process, &Count)) return 0;
	for (const FString& Part : {Process, Count})
	{
		if (Part.IsEmpty() || Part.Len() > 10) return 0;
		for (const TCHAR Each : Part) if (!FChar::IsDigit(Each)) return 0;
	}
	const int64 Maker = FCString::Atoi64(*Process), Number = FCString::Atoi64(*Count);
	const bool bOurs = Maker > 0 && Maker <= MAX_int32 && Number <= MAX_uint32 && BesideWith(Leaf, Name.RightChop(At)).Equals(Name, ESearchCase::CaseSensitive);
	return bOurs ? (uint64(Maker) << 32) | uint64(Number) : 0;
}

// Before a replace of Leaf in Folder, when no file is at Leaf: a replace that stopped between moving the file there
// aside and putting its new file at Leaf (its process no longer running, and the file it moved aside and the folder of
// the new file it never put there both still beside Leaf, numbered alike by that replace) is undone: the file is put
// back at Leaf (a move that never replaces a file), the new file and its folder go, and the reply says so. Nothing is
// moved while a running process (this one too) has a file aside from Leaf, nor when more than one stopped replace left
// one (they are named). A file aside with no new file of its replace beside it (one a finished replace could not
// remove; a remove's has a name of its own; a first file's new file has a number of its own) is no replace that stopped
// half way, and is left. Called with Folder locked (LockFolder), so no other replace or remove there moves a file at
// Leaf aside between the look and the put back (Step "found" between them); a file put at Leaf meanwhile by another
// program stays, and nothing is put back. Empty when nothing was put back or named.
inline FString PutBackLeftAside(int Folder, const FString& Leaf)
{
	int Error = 0;
	if (StampIn(Folder, Leaf, Error).bValid || Error != ENOENT) return FString();
	const int Listed = openat(Folder, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	DIR* const List = Listed >= 0 ? fdopendir(Listed) : nullptr;
	if (!List && Listed >= 0) close(Listed);
	TArray<TPair<uint64, FString>> Asides; // by process and number, as each new file
	TMap<uint64, FString> News;
	bool bRunning = false;
	while (const dirent* Entry = List ? readdir(List) : nullptr)
	{
		const FString Name = UTF8_TO_TCHAR(Entry->d_name);
		const uint64 Made = BesideMaker(Name, Leaf, TEXT("mcp-aside"));
		if (const uint64 Writer = BesideMaker(Name, Leaf, TEXT("mcp-new"))) News.Add(Writer, Name);
		const uint32 Maker = uint32(Made >> 32);
		if (Made == 0) continue;
		const bool bStopped = Maker != uint32(FPlatformProcess::GetCurrentProcessId()) && kill(pid_t(Maker), 0) != 0 && errno == ESRCH;
		bRunning = bRunning || !bStopped;
		if (bStopped && StampIn(Folder, Name, Error).bValid) Asides.Emplace(Made, Name);
	}
	if (List) closedir(List);
	TArray<TPair<FString, FString>> Left; // each file aside, with the new file its replace never put there
	FString Named;
	for (const TPair<uint64, FString>& Aside : Asides)
	{
		const FString* const New = News.Find(Aside.Key);
		if (New) Left.Emplace(Aside.Value, *New);
		if (New) Named += (Named.IsEmpty() ? TEXT("") : TEXT(", ")) + Aside.Value;
	}
	if (bRunning || Left.Num() == 0) return FString();
	if (Left.Num() > 1) return FString::Printf(TEXT("no file is at the name, and replaces that did not finish left files beside it, kept there: %s"), *Named);
	const FString& Aside = Left[0].Key;
	const FString& New = Left[0].Value;
	Step(TEXT("found"), Aside);
	if (!MoveWhereNone(Folder, Aside, Leaf)) return FString::Printf(TEXT("a replace that did not finish left the file that was there beside it as %s, and it could not be put back"), *Aside);
	const FString Spare = DropStagedFolder(Folder, New, Leaf) ? FString::Printf(TEXT("and the new file it never put there (%s) removed"), *New) : FString::Printf(TEXT("and the new file it never put there kept beside it in %s"), *New);
	return FString::Printf(TEXT("a replace that did not finish had left the file that was there beside it as %s; it was put back at the name first, %s"), *Aside, *Spare);
}
} // namespace McpProjectFileOpen
#endif

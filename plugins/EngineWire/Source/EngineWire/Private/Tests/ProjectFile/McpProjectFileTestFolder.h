#pragma once

// A folder of its own under Saved/ for each project-file writer test, and what the tests read back from it.

#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if !PLATFORM_WINDOWS
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace McpProjectFileTest
{
// Saved/EngineWire/Tests/ProjectFile/<Name>, made empty.
inline FString FreshFolder(const TCHAR* Name)
{
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests/ProjectFile") / Name);
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	IFileManager::Get().MakeDirectory(*Folder, true);
	return Folder;
}

inline bool Holds(const FString& Path, const TArray<uint8>& Bytes)
{
	TArray<uint8> Read;
	return FFileHelper::LoadFileToArray(Read, *Path, FILEREAD_Silent) && Read == Bytes;
}

inline TArray<uint8> BytesOf(const char* Text)
{
	return TArray<uint8>(reinterpret_cast<const uint8*>(Text), int32(FCStringAnsi::Strlen(Text)));
}

#if !PLATFORM_WINDOWS
// Every name in the folder but . and .., sorted.
inline TArray<FString> NamesIn(const FString& Folder)
{
	TArray<FString> Names;
	if (DIR* const Listing = opendir(TCHAR_TO_UTF8(*Folder)))
	{
		for (struct dirent* Item = readdir(Listing); Item; Item = readdir(Listing))
		{
			const FString Name = UTF8_TO_TCHAR(Item->d_name);
			if (Name != TEXT(".") && Name != TEXT("..")) Names.Add(Name);
		}
		closedir(Listing);
	}
	Names.Sort();
	return Names;
}

// The op folders a write left in the folder (none, once each is finished or put right).
inline int32 OpFoldersIn(const FString& Folder)
{
	int32 Count = 0;
	for (const FString& Name : NamesIn(Folder)) Count += Name.StartsWith(TEXT(".mcp-op-")) ? 1 : 0;
	return Count;
}

// The bytes of every plain file in the folder (kept files beside the name among them), by name.
inline TMap<FString, TArray<uint8>> FilesIn(const FString& Folder)
{
	TMap<FString, TArray<uint8>> Files;
	for (const FString& Name : NamesIn(Folder))
	{
		struct stat At;
		if (lstat(TCHAR_TO_UTF8(*(Folder / Name)), &At) == 0 && S_ISREG(At.st_mode))
			FFileHelper::LoadFileToArray(Files.Add(Name), *(Folder / Name), FILEREAD_Silent);
	}
	return Files;
}

inline bool AnyHolds(const TMap<FString, TArray<uint8>>& Files, const TArray<uint8>& Bytes)
{
	for (const TPair<FString, TArray<uint8>>& File : Files)
		if (File.Value == Bytes) return true;
	return false;
}

// Another program's whole file put at Leaf in the folder: written beside it, then renamed over whatever is there.
inline bool RenameOver(const FString& Folder, const TCHAR* Leaf, const TArray<uint8>& Bytes)
{
	const FString Beside = Folder / TEXT("other.tmp");
	return FFileHelper::SaveArrayToFile(Bytes, *Beside) && rename(TCHAR_TO_UTF8(*Beside), TCHAR_TO_UTF8(*(Folder / Leaf))) == 0;
}

// Another program's new file made at Leaf only where none is.
inline bool CreateAt(const FString& Folder, const TCHAR* Leaf, const TArray<uint8>& Bytes)
{
	const int File = open(TCHAR_TO_UTF8(*(Folder / Leaf)), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	const bool bWritten = File >= 0 && write(File, Bytes.GetData(), size_t(Bytes.Num())) == ssize_t(Bytes.Num());
	if (File >= 0) close(File);
	return bWritten;
}

inline int ModeOf(const FString& Path)
{
	struct stat At;
	return lstat(TCHAR_TO_UTF8(*Path), &At) == 0 ? int(At.st_mode & 07777) : -1;
}
#endif
} // namespace McpProjectFileTest

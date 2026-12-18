// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && !PLATFORM_WINDOWS
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if PLATFORM_LINUX
#include <sys/xattr.h>
#endif

// What the project-file tests share (POSIX): bytes from text, a file's bytes, the names a step left beside a file, the
// name the next one will take, and another program writing through an open it made before a step began.
namespace McpProjectFileTest
{
inline TArray<uint8> Bytes(const char* Text) { return TArray<uint8>(reinterpret_cast<const uint8*>(Text), int32(FCStringAnsi::Strlen(Text))); }

inline TArray<uint8> Load(const FString& File)
{
	TArray<uint8> Out;
	FFileHelper::LoadFileToArray(Out, *File, FILEREAD_Silent);
	return Out;
}

// The names beside Leaf in Folder that start with ".<Leaf>.<Kind>" (what a replace or remove left there: files, and
// the folders a replace's new file is made in).
inline TArray<FString> Beside(const FString& Folder, const FString& Leaf, const TCHAR* Kind)
{
	TArray<FString> Out;
	const FString Prefix = FString::Printf(TEXT(".%s.%s"), *Leaf, Kind);
	IFileManager::Get().IterateDirectory(*Folder, [&Out, &Prefix](const TCHAR* Path, bool)
	{
		if (FPaths::GetCleanFilename(Path).StartsWith(Prefix)) Out.Add(FPaths::GetCleanFilename(Path));
		return true;
	});
	return Out;
}

// Whether the new file Made (as a step names it, under Folder) is in a folder of its own that no other user can enter:
// mode 0700 or tighter, and no access list of its own or to pass down.
inline bool StagedShut(const FString& Folder, const FString& Made)
{
	struct stat Stat;
	const FString Staged = FPaths::GetPath(Made);
	const FTCHARToUTF8 Path(*(Folder / Staged));
	bool bShut = !Staged.IsEmpty() && stat(Path.Get(), &Stat) == 0 && S_ISDIR(Stat.st_mode) && (Stat.st_mode & 077) == 0;
#if PLATFORM_LINUX
	bShut = bShut && getxattr(Path.Get(), "system.posix_acl_access", nullptr, 0) < 0 && getxattr(Path.Get(), "system.posix_acl_default", nullptr, 0) < 0;
#endif
	return bShut;
}

// The name the next name of Kind beside Leaf will be (each name beside a file takes the next number).
inline FString NextBeside(const FString& Leaf, const TCHAR* Kind)
{
	FString Head, Count;
	McpProjectFileOpen::BesideName(Leaf, Kind).Split(TEXT("-"), &Head, &Count, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	return FString::Printf(TEXT("%s-%lld"), *Head, static_cast<long long>(FCString::Atoi64(*Count) + 1));
}

// Another program that opened the file before a step began, and appends to it when the step reaches When.
struct FEarlyWriter
{
	int File = -1;
	FEarlyWriter(const FString& Path, const TCHAR* When)
	{
		File = open(TCHAR_TO_UTF8(*Path), O_WRONLY | O_APPEND | O_CLOEXEC);
		McpProjectFileOpen::BetweenSteps = [this, When](const TCHAR* Step, const FString&)
		{
			if (File >= 0 && FCString::Strcmp(Step, When) == 0) (void)!write(File, "late", 4);
		};
	}
	~FEarlyWriter()
	{
		McpProjectFileOpen::BetweenSteps = nullptr;
		if (File >= 0) close(File);
	}
};
} // namespace McpProjectFileTest
#endif

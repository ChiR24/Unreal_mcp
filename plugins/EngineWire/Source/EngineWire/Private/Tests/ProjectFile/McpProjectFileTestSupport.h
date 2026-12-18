// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && !PLATFORM_WINDOWS
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileMove.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileOpen.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include <fcntl.h>
#include <unistd.h>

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

// The names beside Leaf in Folder that start with ".<Leaf>.<Kind>" (what a replace or remove left there).
inline TArray<FString> Beside(const FString& Folder, const FString& Leaf, const TCHAR* Kind)
{
	TArray<FString> Out;
	const FString Prefix = FString::Printf(TEXT(".%s.%s"), *Leaf, Kind);
	IFileManager::Get().IterateDirectory(*Folder, [&Out, &Prefix](const TCHAR* Path, bool bFolder)
	{
		if (!bFolder && FPaths::GetCleanFilename(Path).StartsWith(Prefix)) Out.Add(FPaths::GetCleanFilename(Path));
		return true;
	});
	return Out;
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

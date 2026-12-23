#pragma once

// The project-file writer's work at one path under the project root, per platform (McpProjectFileWrite.h is the API):
// POSIX in McpProjectFileWrite.cpp over McpFileProtocol, Windows in McpProjectFileWindows.cpp through one handle that no
// other writer shares. Each returns "" or why the path was left as it was.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

namespace McpProjectFilePlatform
{
inline const TCHAR* const LinkOnTheWay = TEXT("a link on the way leads somewhere else");
inline const TCHAR* const NotOpened = TEXT("it could not be opened for writing");
inline const TCHAR* const NotOwnFolder = TEXT("it is not a folder that only this user may write in");
inline const TCHAR* const NotRead = TEXT("it could not be opened for reading");

// SHA-1 for the protocol's stamps (FSHA1).
void HashBytes(const uint8_t* Data, size_t Size, uint8_t Out[20]);

FString Write(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes);
FString Read(const FString& Root, const FString& Relative, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp);
FString Replace(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected,
	FMcpProjectFileStamp& OutWritten, bool& bOutChanged, const FMcpProjectFileStaged& Staged);
FString Remove(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made);
FString MayChange(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Expected);
FString MakeOwnFolder(const FString& Root, const FString& Relative);
FString IsOwnFolder(const FString& Root, const FString& Relative);
// What writes the editor did not finish left, put right; returns how many folders were.
int32 Recover(const FString& Root);
} // namespace McpProjectFilePlatform

#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFilePlatform.h"
#include "Misc/SecureHash.h"

DEFINE_LOG_CATEGORY_STATIC(LogMcpProjectFile, Log, All);

namespace
{
// The part of AbsolutePath under the project, as the opened file's path spells it (ProjectDir() / "/Saved/x" doubles a
// slash); empty when it is not inside the project.
FString UnderProject(const FString& AbsolutePath, const FString& Root)
{
	FString File = FPaths::ConvertRelativePathToFull(AbsolutePath);
	FPaths::NormalizeFilename(File);
	FString Relative = File.StartsWith(Root, McpFileNameCase) ? File.RightChop(Root.Len()) : FString();
	while (Relative.ReplaceInline(TEXT("//"), TEXT("/")) > 0)
	{
	}
	Relative.RemoveFromStart(TEXT("/"));
	return Relative;
}

const TCHAR* const NotInProject = TEXT("it is not a file inside the project");

template <typename FWork>
bool Run(const FString& AbsolutePath, const TCHAR* Verb, FString& OutError, FWork&& Work)
{
	const FString Root = McpProjectRootDir();
	const FString Relative = UnderProject(AbsolutePath, Root);
	const FString Why = Relative.IsEmpty() ? FString(NotInProject) : Work(Root, Relative);
	if (!Why.IsEmpty())
	{
		OutError = FString::Printf(TEXT("'%s' was not %s: %s."), *AbsolutePath, Verb, *Why);
	}
	return Why.IsEmpty();
}
} // namespace

void McpProjectFilePlatform::HashBytes(const uint8_t* Data, size_t Size, uint8_t Out[20])
{
	FSHA1::HashBuffer(Data, static_cast<uint64>(Size), Out);
}

bool McpWriteProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, FString& OutError)
{
	return Run(AbsolutePath, TEXT("written"), OutError,
		[&](const FString& Root, const FString& Relative) { return McpProjectFilePlatform::Write(Root, Relative, Bytes); });
}

bool McpWriteProjectText(const FString& AbsolutePath, const FString& Text, FString& OutError)
{
	const FTCHARToUTF8 Utf8(*Text, Text.Len());
	return McpWriteProjectFile(AbsolutePath,
		TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), OutError);
}

bool McpReadProjectFile(const FString& AbsolutePath, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp, FString& OutError)
{
	OutBytes.Reset();
	OutStamp = FMcpProjectFileStamp();
	return Run(AbsolutePath, TEXT("read"), OutError,
		[&](const FString& Root, const FString& Relative) { return McpProjectFilePlatform::Read(Root, Relative, OutBytes, OutStamp); });
}

bool McpReplaceProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected,
	FMcpProjectFileStamp& OutWritten, FString& OutError, bool* bOutChanged, const FMcpProjectFileStaged& Staged)
{
	OutWritten = FMcpProjectFileStamp();
	bool bChanged = false;
	const bool bWritten = Run(AbsolutePath, TEXT("written"), OutError, [&](const FString& Root, const FString& Relative)
		{ return McpProjectFilePlatform::Replace(Root, Relative, Bytes, Expected, OutWritten, bChanged, Staged); });
	if (bOutChanged) *bOutChanged = bChanged && !bWritten;
	return bWritten;
}

bool McpRemoveProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Made, FString& OutError)
{
	return Run(AbsolutePath, TEXT("removed"), OutError,
		[&](const FString& Root, const FString& Relative) { return McpProjectFilePlatform::Remove(Root, Relative, Made); });
}

bool McpMayChangeProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Expected, FString& OutError)
{
	return Run(AbsolutePath, TEXT("open to a change"), OutError,
		[&](const FString& Root, const FString& Relative) { return McpProjectFilePlatform::MayChange(Root, Relative, Expected); });
}

bool McpMakeOwnProjectFolder(const FString& AbsolutePath, FString& OutError)
{
	return Run(AbsolutePath, TEXT("made"), OutError, [](const FString& Root, const FString& Relative)
		{ return McpProjectFilePlatform::MakeOwnFolder(Root, Relative); });
}

bool McpIsOwnProjectFolder(const FString& AbsolutePath, FString& OutError)
{
	return Run(AbsolutePath, TEXT("used"), OutError, [](const FString& Root, const FString& Relative)
		{ return McpProjectFilePlatform::IsOwnFolder(Root, Relative); });
}

void McpRecoverProjectWrites()
{
	const int32 Folders = McpProjectFilePlatform::Recover(McpProjectRootDir());
	if (Folders > 0)
	{
		UE_LOG(LogMcpProjectFile, Display, TEXT("Put right what %d unfinished project-file writes left."), Folders);
	}
}

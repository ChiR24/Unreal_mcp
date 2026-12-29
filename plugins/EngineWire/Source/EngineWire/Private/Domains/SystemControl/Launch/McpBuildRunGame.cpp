// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Launch/McpBuildRunGame.h"

#include "Dom/JsonObject.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpBuildRun
{
TSharedPtr<FJsonObject> LaunchCall(const FString& Platform, const FString& ArchiveDir)
{
#if PLATFORM_WINDOWS || PLATFORM_LINUX
	if (Platform == HostLayout.Bin)
	{
		const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->SetStringField(TEXT("archiveDirectory"), ArchiveDir);
		return McpHandlerUtils::MakeExecuteCall(TEXT("system_control"), TEXT("launch_build"), Params);
	}
#endif
	return nullptr;
}

#if PLATFORM_WINDOWS || PLATFORM_LINUX
namespace
{
// The archive folder is never cleared, so a program of an earlier package may lie beside this one's: what the packager lists
// is what it put there last. A folder without such a list is taken as it is.
struct FPackaged
{
	FString Root, List;

	explicit FPackaged(const FString& ArchiveDir) : Root(FPaths::Combine(ArchiveDir, HostLayout.Folder) / TEXT(""))
	{
		FFileHelper::LoadFileToString(List, *(Root + FString::Printf(TEXT("Manifest_NonUFSFiles_%s.txt"), HostLayout.Bin)));
	}
	bool Holds(const FString& File) const
	{
		return FPaths::FileExists(File) && (List.IsEmpty() || List.Contains(File.Mid(Root.Len()) + TEXT("\t")));
	}
};

// Name's program in BinDir, of any configuration; empty when none is there.
FString FindProgram(const FPackaged& Packaged, const FString& BinDir, const FString& Name)
{
	const FString Exact = FPaths::Combine(BinDir, Name + HostLayout.Ext);
	if (Packaged.Holds(Exact)) { return Exact; }
	TArray<FString> Found;
	IFileManager::Get().FindFiles(Found, *FPaths::Combine(BinDir, FString::Printf(TEXT("%s-%s-*%s"), *Name, HostLayout.Bin, HostLayout.Ext)), true, false);
	Found.RemoveAll([&](const FString& File) { return (File.Contains(TEXT(".")) && FString(HostLayout.Ext).IsEmpty()) || !Packaged.Holds(FPaths::Combine(BinDir, File)); }); // .debug, .sym
	return Found.Num() > 0 ? FPaths::Combine(BinDir, Found[0]) : FString();
}
}

FString FindGame(const FString& ArchiveDir, FString& OutProjectArg)
{
	const FString Project = FApp::GetProjectName();
	const FString BinDir = FPaths::Combine(ArchiveDir, HostLayout.Folder, Project, TEXT("Binaries"), HostLayout.Bin);
	const FPackaged Packaged(ArchiveDir);
	const FString Own = FindProgram(Packaged, BinDir, Project);
	if (!Own.IsEmpty()) { return Own; }
	// A build packaged under another name (package_project executableName) names its binary after that game target:
	// the newest executable there is the one just packaged.
	TArray<FString> Named;
	IFileManager::Get().FindFiles(Named, *FPaths::Combine(BinDir, FString(TEXT("*")) + HostLayout.Ext), true, false);
	FString Newest;
	FDateTime NewestTime = FDateTime::MinValue();
	for (const FString& File : Named)
	{
		const FString Path = FPaths::Combine(BinDir, File);
		const FDateTime Time = IFileManager::Get().GetTimeStamp(*Path);
		const bool bBinary = !FString(HostLayout.Ext).IsEmpty() || (!File.Contains(TEXT(".")) && !File.EndsWith(TEXT(".sh")));
		if (bBinary && Time > NewestTime && Packaged.Holds(Path)) { NewestTime = Time; Newest = Path; }
	}
	if (!Newest.IsEmpty()) { return Newest; }
	// A project without code, none of whose plugins puts any into the game, is staged with the engine's own program.
	OutProjectArg = FString::Printf(TEXT("\"../../../%s/%s.uproject\" "), *Project, *Project);
	return FindProgram(Packaged, FPaths::Combine(ArchiveDir, HostLayout.Folder, TEXT("Engine/Binaries"), HostLayout.Bin), TEXT("UnrealGame"));
}
#endif
}

// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Launch/McpBuildRunGame.h"

#include "Dom/JsonObject.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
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
// Name's program in BinDir, of any configuration; empty when none is there.
FString FindProgram(const FString& BinDir, const FString& Name)
{
	const FString Exact = FPaths::Combine(BinDir, Name + HostLayout.Ext);
	if (FPaths::FileExists(Exact)) { return Exact; }
	TArray<FString> Found;
	IFileManager::Get().FindFiles(Found, *FPaths::Combine(BinDir, FString::Printf(TEXT("%s-%s-*%s"), *Name, HostLayout.Bin, HostLayout.Ext)), true, false);
	Found.RemoveAll([](const FString& File) { return File.Contains(TEXT(".")) && FString(HostLayout.Ext).IsEmpty(); }); // .debug, .sym
	return Found.Num() > 0 ? FPaths::Combine(BinDir, Found[0]) : FString();
}
}

FString FindGame(const FString& ArchiveDir, FString& OutProjectArg)
{
	const FString Project = FApp::GetProjectName();
	const FString BinDir = FPaths::Combine(ArchiveDir, HostLayout.Folder, Project, TEXT("Binaries"), HostLayout.Bin);
	const FString Own = FindProgram(BinDir, Project);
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
		if (bBinary && Time > NewestTime) { NewestTime = Time; Newest = Path; }
	}
	if (!Newest.IsEmpty()) { return Newest; }
	// A project without code, none of whose plugins puts any into the game, is staged with the engine's own program.
	OutProjectArg = FString::Printf(TEXT("\"../../../%s/%s.uproject\" "), *Project, *Project);
	return FindProgram(FPaths::Combine(ArchiveDir, HostLayout.Folder, TEXT("Engine/Binaries"), HostLayout.Bin), TEXT("UnrealGame"));
}
#endif
}

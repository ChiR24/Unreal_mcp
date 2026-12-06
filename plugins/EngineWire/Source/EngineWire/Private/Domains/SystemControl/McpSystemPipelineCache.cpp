// Copyright (c) 2025 EngineWire Contributors
//
// The bundled pipeline cache, made the way the engine documents it: a packaged game run with -logPSO (launch_build
// logPso) records every pipeline state it creates in <Saved>/CollectedPSOs/*.rec.upipelinecache; the cook writes the
// stable keys of every shader it compiled (Metadata/PipelineCaches/*.shk). bundle_pipeline_cache expands the
// recordings against those keys with the engine's own ShaderPipelineCacheTools, one cache per shader format, into
// Build/<Platform>/PipelineCaches/<Project>_<Format>.spc, which the next package_project bundles and the game then
// compiles from at startup instead of hitching on first draw.

#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "Commandlets/Commandlet.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Misc/Paths.h"
#include "PipelineFileCache.h"
#include "UObject/Package.h"

namespace McpSystemControlHandlers
{
namespace
{
TArray<FString> FindUnder(const FString& Dir, const TCHAR* Wildcard)
{
	TArray<FString> Found;
	if (IFileManager::Get().DirectoryExists(*Dir))
	{
		IFileManager::Get().FindFilesRecursive(Found, *Dir, Wildcard, true, false);
	}
	Found.Sort();
	return Found;
}

// The shader format a recording or key file is for: <Project>_<Format>_<guid>.rec.upipelinecache,
// ShaderStableInfo-<Library>-<Format>.shk. Formats are SF_<...>.
FString FormatOf(const FString& File)
{
	const FString Name = FPaths::GetCleanFilename(File);
	const int32 At = Name.Find(TEXT("SF_"));
	if (At == INDEX_NONE) return FString();
	FString Format = Name.Mid(At);
	for (const TCHAR* End : {TEXT(".rec.upipelinecache"), TEXT(".upipelinecache"), TEXT(".shk")}) Format.RemoveFromEnd(End);
	int32 Guid = INDEX_NONE;
	// A recording's name ends _<32 hex guid>.
	if (Format.FindLastChar(TCHAR('_'), Guid) && Format.Len() - Guid - 1 == 32) Format.LeftInline(Guid);
	return Format;
}

FString Quoted(const FString& Path) { return FString::Printf(TEXT("\"%s\""), *Path); }
}

TArray<FString> FindPsoRecordings(const FString& ArchiveDir)
{
	// A packaged game keeps its Saved folder beside its binaries' project folder (<archive>/<platform>/<Project>/Saved).
	return FindUnder(ArchiveDir, TEXT("*.rec.upipelinecache"));
}

bool HandleBundlePipelineCache(UEngineWireSubsystem* Self, const FString& RequestId,
                               const TSharedPtr<FJsonObject>& Payload, FSystemControlSocket RequestingSocket)
{
	FString Platform = TEXT("Linux"), ArchiveDir;
#if PLATFORM_WINDOWS
	Platform = TEXT("Windows");
#endif
	Payload->TryGetStringField(TEXT("platform"), Platform);
	Platform = Platform.Equals(TEXT("Win64"), ESearchCase::IgnoreCase) ? TEXT("Windows") : Platform;
	Payload->TryGetStringField(TEXT("archiveDirectory"), ArchiveDir);
	// The platform names a folder below: only a platform this engine knows (a name like "../x" reached other folders).
	if (Platform.IsEmpty() || !FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos().Contains(FName(*Platform)) ||
		Platform.Contains(TEXT("/")) || Platform.Contains(TEXT("\\")) || Platform.Contains(TEXT(".")))
	{
		Self->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("'%s' is not a platform this engine knows (Windows, Linux, Mac, Android ...)."), *Platform), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	// A relative archiveDirectory is the project's (it was read from the editor's working directory).
	ArchiveDir = ArchiveDir.IsEmpty() ? FPaths::Combine(ProjectDir, TEXT("Packaged")) : FPaths::IsRelative(ArchiveDir) ? FPaths::Combine(ProjectDir, ArchiveDir) : ArchiveDir;
	ArchiveDir = FPaths::ConvertRelativePathToFull(ArchiveDir);
	FPaths::CollapseRelativeDirectories(ArchiveDir);
	if (!FPaths::IsUnderDirectory(ArchiveDir, ProjectDir))
	{
		Self->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("archiveDirectory must be inside the project (%s)."), *ProjectDir), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const FString Project = FApp::GetProjectName();
	const TArray<FString> Recordings = FindPsoRecordings(FPaths::Combine(ArchiveDir, Platform));
	// The cook's stable keys for this platform: the project's and the global shader library's.
	const FString CookedPlatform = Platform == TEXT("Windows") ? TEXT("Windows") : Platform;
	const TArray<FString> Keys = FindUnder(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Cooked"), CookedPlatform, Project, TEXT("Metadata")), TEXT("*.shk"));
	if (Recordings.Num() == 0 || Keys.Num() == 0)
	{
		Self->SendAutomationError(RequestingSocket, RequestId, Recordings.Num() == 0
			? FString::Printf(TEXT("No pipeline state recordings (*.rec.upipelinecache) under %s/%s: run the packaged game with launch_build logPso first."), *ArchiveDir, *Platform)
			: FString::Printf(TEXT("No stable shader keys (*.shk) from a %s cook: the cook writes them only when the project asks for them ([DevOptions.Shaders] NeedsShaderStableKeys=True in Engine settings, set_project_setting) with shared shader code on; then package_project for %s again."), *Platform, *Platform),
			TEXT("NOT_FOUND"));
		return true;
	}
	UClass* ToolClass = FindObject<UClass>(nullptr, TEXT("/Script/UnrealEd.ShaderPipelineCacheToolsCommandlet"));
	if (!ToolClass)
	{
		Self->SendAutomationError(RequestingSocket, RequestId, TEXT("This editor has no ShaderPipelineCacheTools."), TEXT("NOT_SUPPORTED"));
		return true;
	}
	const FString OutDir = FPaths::Combine(ProjectDir, TEXT("Build"), Platform, TEXT("PipelineCaches"));
	IFileManager::Get().MakeDirectory(*OutDir, true);
	TSet<FString> Formats;
	for (const FString& Recording : Recordings) Formats.Add(FormatOf(Recording));
	TArray<TSharedPtr<FJsonValue>> Caches;
	TArray<FString> Failed;
	for (const FString& Format : Formats)
	{
		FString Params = TEXT("Expand");
		int32 Recorded = 0, UsedKeys = 0;
		for (const FString& Recording : Recordings)
		{
			if (FormatOf(Recording) != Format) continue;
			TSet<FPipelineCacheFileFormatPSO> PSOs;
			MCP_PIPELINE_FILE_CACHE::LoadPipelineFileCacheInto(Recording, PSOs);
			Recorded += PSOs.Num();
			Params += TEXT(" ") + Quoted(Recording);
		}
		for (const FString& Key : Keys)
		{
			if (FormatOf(Key) != Format) continue;
			++UsedKeys;
			Params += TEXT(" ") + Quoted(Key);
		}
		const FString Out = FPaths::Combine(OutDir, FString::Printf(TEXT("%s_%s.spc"), *Project, *Format));
		IFileManager::Get().Delete(*Out, false, true, true);
		UCommandlet* Tool = NewObject<UCommandlet>(GetTransientPackage(), ToolClass);
		const int32 Code = UsedKeys > 0 ? Tool->Main(Params + TEXT(" ") + Quoted(Out)) : -1;
		const int64 Bytes = IFileManager::Get().FileSize(*Out);
		if (Code != 0 || Bytes <= 0)
		{
			Failed.Add(FString::Printf(TEXT("%s (%s)"), *Format, UsedKeys == 0 ? TEXT("no stable keys for it") : TEXT("ShaderPipelineCacheTools wrote nothing")));
			continue;
		}
		TSharedPtr<FJsonObject> Cache = McpHandlerUtils::CreateResultObject();
		Cache->SetStringField(TEXT("path"), Out);
		Cache->SetStringField(TEXT("shaderFormat"), Format);
		Cache->SetNumberField(TEXT("recordedPsos"), Recorded);
		Cache->SetNumberField(TEXT("bytes"), static_cast<double>(Bytes));
		Caches.Add(MakeShared<FJsonValueObject>(Cache));
	}
	TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetArrayField(TEXT("caches"), Caches);
	Result->SetArrayField(TEXT("recordings"), McpHandlerUtils::ToJsonStringArray(Recordings));
	Result->SetArrayField(TEXT("stableKeyFiles"), McpHandlerUtils::ToJsonStringArray(Keys));
	if (Caches.Num() == 0)
	{
		Self->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("No pipeline cache was written: %s."), *FString::Join(Failed, TEXT("; "))), TEXT("BUNDLE_FAILED"));
		return true;
	}
	if (Failed.Num() > 0) Result->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray(Failed));
	Self->SendAutomationResponse(RequestingSocket, RequestId, true, FString::Printf(TEXT("Bundled %d pipeline cache(s) under Build/%s/PipelineCaches; package_project again to ship them."), Caches.Num(), *Platform), Result);
	return true;
}
}

// system_control remove_build_output: deletes a folder of build output in the project (a package_project archive, the
// staged build and cooked content UAT leaves under Saved, a profiling capture folder), so packaging and cooking runs do
// not fill the disk. Only what is output is taken: a folder under the project's Saved folder (never Saved itself, nor
// the editor's own state in it: autosaves, config, save games, logs, crash reports, EngineWire's MCP folder) or under the
// project's Packaged folder (package_project's default archive). A folder a running packaging job or cook writes is
// refused, and so is a folder reached through, or holding, a symbolic link or junction: the delete would follow it out of
// the project.

#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Domains/SystemControl/McpSystemPackageJobs.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace McpSystemControlHandlers {
namespace {

// The Saved folders that hold the editor's own state, not output.
const TCHAR* const KeptSavedFolders[] = {TEXT("Autosaves"), TEXT("Config"), TEXT("SaveGames"), TEXT("Logs"), TEXT("Crashes"), TEXT("MCP"),
	TEXT("EngineWire"), TEXT("Collections"), TEXT("SourceControl")};

FString Normalized(const FString& Path)
{
	FString Out = FPaths::ConvertRelativePathToFull(Path);
	FPaths::NormalizeDirectoryName(Out);
	FPaths::CollapseRelativeDirectories(Out);
	return Out;
}

// True when Path is Root or inside it (both normalized).
bool IsAtOrUnder(const FString& Path, const FString& Root)
{
	return Path.Equals(Root, ESearchCase::IgnoreCase) || Path.StartsWith(Root + TEXT("/"), ESearchCase::IgnoreCase);
}

// Empty when Directory may be removed, else why not.
FString RefusalFor(const FString& Directory)
{
	const FString Saved = Normalized(FPaths::ProjectSavedDir());
	const FString Packaged = Normalized(FPaths::Combine(FPaths::ProjectDir(), TEXT("Packaged")));
	if (IsAtOrUnder(Directory, Packaged))
	{
		return FString();
	}
	if (!IsAtOrUnder(Directory, Saved) || Directory.Equals(Saved, ESearchCase::IgnoreCase))
	{
		return FString::Printf(TEXT("%s is not build output: only a folder inside the project's Saved or Packaged folder is removed."), *Directory);
	}
	for (const TCHAR* Kept : KeptSavedFolders)
	{
		if (IsAtOrUnder(Directory, Saved / Kept))
		{
			return FString::Printf(TEXT("%s holds the editor's own state (Saved/%s), not build output."), *Directory, Kept);
		}
	}
	return FString();
}

// The first link on the way down from the project folder to Directory, or inside Directory; empty when there is none.
// A string check on the path says nothing about where a link in it leads.
FString LinkOnTheWay(const FString& Directory)
{
	const FString Project = Normalized(FPaths::ProjectDir());
	TArray<FString> Segments;
	Directory.RightChop(Project.Len()).ParseIntoArray(Segments, TEXT("/"), true);
	FString At = Project;
	for (const FString& Segment : Segments)
	{
		At = At / Segment;
		if (McpIsLinkOnDisk(At))
		{
			return At;
		}
	}
	FString Inside;
	// The visitor sees each entry before the walk goes into it, so stopping at a link never follows it.
	IFileManager::Get().IterateDirectoryRecursively(*Directory, [&Inside](const TCHAR* Path, bool) {
		if (McpIsLinkOnDisk(Path))
		{
			Inside = Path;
			return false;
		}
		return true;
	});
	return Inside;
}

// The running packaging job writing into Directory (or into a folder inside it), if any.
const FString* RunningJobIn(const FString& Directory)
{
	for (const TPair<FString, McpPackageJobs::FJob>& Pair : McpPackageJobs::Registry())
	{
		if (McpPackageJobs::StatusOf(Pair.Value) != TEXT("running"))
		{
			continue;
		}
		// UAT writes the archive, and also stages and cooks under Saved whatever the archive folder is.
		TArray<FString> Written{Normalized(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("StagedBuilds"))), Normalized(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Cooked")))};
		if (!Pair.Value.ArchiveDirectory.IsEmpty())
		{
			Written.Add(Normalized(Pair.Value.ArchiveDirectory));
		}
		for (const FString& Each : Written)
		{
			if (IsAtOrUnder(Each, Directory) || IsAtOrUnder(Directory, Each))
			{
				return &Pair.Key;
			}
		}
	}
	return nullptr;
}
} // namespace

bool HandleRemoveBuildOutput(UEngineWireSubsystem* Self, const FString& RequestId,
                             const TSharedPtr<FJsonObject>& Payload, FSystemControlSocket RequestingSocket)
{
	FString Directory;
	Payload->TryGetStringField(TEXT("directory"), Directory);
	Directory.TrimStartAndEndInline();
	if (Directory.IsEmpty())
	{
		Self->SendAutomationError(RequestingSocket, RequestId, TEXT("directory is required: the build output folder to remove (such as Saved/StagedBuilds)."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	// A relative folder is the project's, as package_project's archiveDirectory is.
	Directory = Normalized(FPaths::IsRelative(Directory) ? FPaths::Combine(FPaths::ProjectDir(), Directory) : Directory);
	const FString Refusal = RefusalFor(Directory);
	if (!Refusal.IsEmpty())
	{
		Self->SendAutomationError(RequestingSocket, RequestId, Refusal, TEXT("NOT_BUILD_OUTPUT"));
		return true;
	}
	const FString Link = LinkOnTheWay(Directory);
	if (!Link.IsEmpty())
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			FString::Printf(TEXT("%s is a symbolic link or junction, which the delete would follow out of the build output: nothing was removed."), *Link), TEXT("SECURITY_VIOLATION"));
		return true;
	}
	if (const FString* Job = RunningJobIn(Directory))
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			FString::Printf(TEXT("Packaging job %s is still writing into %s; remove it once package_status says the job ended."), **Job, *Directory), TEXT("JOB_RUNNING"));
		return true;
	}

	IFileManager& Files = IFileManager::Get();
	TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetStringField(TEXT("directory"), Directory);
	if (!Files.DirectoryExists(*Directory))
	{
		Result->SetBoolField(TEXT("removed"), false);
		Result->SetNumberField(TEXT("files"), 0);
		Result->SetNumberField(TEXT("bytes"), 0);
		Self->SendAutomationResponse(RequestingSocket, RequestId, true, FString::Printf(TEXT("%s is not there; nothing to remove."), *Directory), Result);
		return true;
	}
	int64 Bytes = 0;
	int32 Count = 0;
	Files.IterateDirectoryStatRecursively(*Directory, [&Bytes, &Count](const TCHAR*, const FFileStatData& Stat) {
		if (!Stat.bIsDirectory)
		{
			Bytes += FMath::Max<int64>(Stat.FileSize, 0);
			++Count;
		}
		return true;
	});
	const bool bRemoved = Files.DeleteDirectory(*Directory, false, true);
	if (!bRemoved || Files.DirectoryExists(*Directory))
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			FString::Printf(TEXT("%s could not be removed whole (a file in it may be open or read-only); what could be deleted is gone."), *Directory), TEXT("DELETE_FAILED"));
		return true;
	}
	Result->SetBoolField(TEXT("removed"), true);
	Result->SetNumberField(TEXT("files"), Count);
	Result->SetNumberField(TEXT("bytes"), static_cast<double>(Bytes));
	Self->SendAutomationResponse(RequestingSocket, RequestId, true,
		FString::Printf(TEXT("Removed %s: %d file(s), %.1f MB."), *Directory, Count, Bytes / (1024.0 * 1024.0)), Result);
	return true;
}
} // namespace McpSystemControlHandlers

#include "Domains/SystemControl/McpSystemPackageJobs.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpPackageJobs
{
// Where UAT writes its own log (Log.txt) and the cook's: the project's Saved/Logs/AutomationTool, named to the UAT it
// starts through uebp_LogFolder (McpProcessRun::StartUat). Its own default differs by platform and by whether the engine
// is installed, and was guessed here.
FString UatLogDirectory()
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Logs/AutomationTool")));
}

void AppendOutputs(const FJob& Job, const FString& Status, const TSharedPtr<FJsonObject>& Result)
{
	const FString LogDirectory = UatLogDirectory();
	const FString Log = FPaths::Combine(LogDirectory, TEXT("Log.txt"));
	Result->SetStringField(TEXT("logDirectory"), LogDirectory);
	const bool bThisJob = IFileManager::Get().GetTimeStamp(*Log) >= Job.StartedUtc;
	if (bThisJob)
	{
		Result->SetStringField(TEXT("uatLog"), Log);
	}
	// A failed job: the first line that says why (UAT's exception, else the first error), so the caller need not read
	// thousands of log lines to learn the stage that failed.
	TArray<FString> Lines;
	if (Status == TEXT("failed") && bThisJob && FFileHelper::LoadFileToStringArray(Lines, *Log))
	{
		const FString* Why = Lines.FindByPredicate([](const FString& Line) { return Line.Contains(TEXT("AutomationException")) || Line.Contains(TEXT("CommandletException")); });
		Why = Why ? Why : Lines.FindByPredicate([](const FString& Line) { return Line.Contains(TEXT("Error:")) && !Line.Contains(TEXT("CDO Constructor")); });
		Why = Why ? Why : Lines.FindByPredicate([](const FString& Line) { return Line.Contains(TEXT("Exception: ")); }); // one of .NET's own, such as a file UAT did not find
		if (Why)
		{
			Result->SetStringField(TEXT("failure"), Why->TrimStartAndEnd().Left(600));
		}
	}
	// What a finished job made: the containers (pak, utoc, ucas) written under the archive directory by this job.
	TArray<TSharedPtr<FJsonValue>> Containers;
	if (Status == TEXT("succeeded"))
	{
		IFileManager::Get().IterateDirectoryStatRecursively(*Job.ArchiveDirectory, [&](const TCHAR* Path, const FFileStatData& Stat) {
			const FString Extension = FPaths::GetExtension(Path);
			if (!Stat.bIsDirectory && Stat.ModificationTime >= Job.StartedUtc && (Extension == TEXT("pak") || Extension == TEXT("utoc") || Extension == TEXT("ucas")))
			{
				FString Relative = Path;
				FPaths::MakePathRelativeTo(Relative, *(Job.ArchiveDirectory / TEXT("")));
				const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
				Row->SetStringField(TEXT("path"), Relative);
				Row->SetNumberField(TEXT("bytes"), static_cast<double>(Stat.FileSize));
				Containers.Add(MakeShared<FJsonValueObject>(Row));
			}
			return Containers.Num() < 200;
		});
		Result->SetArrayField(TEXT("containers"), Containers);
	}
}
} // namespace McpPackageJobs

#pragma once

#include "CoreMinimal.h"
#include "Domains/SystemControl/Launch/McpBuildRunPictures.h"
#include "HAL/PlatformProcess.h"
#include "Misc/DateTime.h"

class FJsonObject;

class FMonitoredProcess;

// Packaging runs for tens of minutes, far past any request timeout. package_project answers when UAT ends (as a task
// past the client's time limit); this registry keeps every job of the editor session for package_status, which lists
// them and reads one by jobId. Every handler runs on the game thread, so this registry needs no lock.
namespace McpPackageJobs
{
struct FJob
{
	FString CommandLine;
	FString ArchiveDirectory;
	FString Platform;
	FString Configuration;
	double StartedAtSeconds = 0.0;
	FDateTime StartedUtc = FDateTime::UtcNow();
	double DurationSeconds = 0.0;
	// Empty while the task is still running; UAT's own result word once it is
	// done ("Completed", "Failed", "Canceled", ...). A launch_build run ends
	// "Completed" when the game outlived its run, "ExitedEarly" when it did not.
	FString Result;
	// package_project: the UAT run while it is running (McpProcessRun), and its log.
	TSharedPtr<FMonitoredProcess> Uat;
	FString LogPath;

	// launch_build only: the packaged game this job runs, the level it was asked to open, and where it logs.
	bool bLaunch = false;
	FProcHandle Proc;
	FString Map;
	FString GameLogPath;
	FString GameSaved; // the packaged game's own Saved folder
	TArray<McpBuildRun::FMoment> Moments; // what the run looked like: its first and its last moment
	FIntPoint PictureSize = FIntPoint(1280, 720);
	FString Look; // the kept look the run's end is held against, empty for none
	double LookThreshold = 0.0;
	TArray<FString> Quality; // the commands that have the game drawn as that look was
	double RunSeconds = 0.0;
	int32 ExitCode = 0;
	bool bLogPso = false; // the run records the pipeline states it creates (launch_build logPso)
	bool bKilled = false; // the game did not quit when asked within the shutdown time and was killed
	double ClosingAtSeconds = 0.0; // when the game was asked to quit at its deadline; it is given time to shut down
};

inline TMap<FString, FJob>& Registry()
{
	static TMap<FString, FJob> Jobs;
	return Jobs;
}

inline FString StatusOf(const FJob& Job)
{
	if (Job.Result.IsEmpty()) { return TEXT("running"); }
	return Job.Result.Equals(TEXT("Completed"), ESearchCase::IgnoreCase) ? TEXT("succeeded") : TEXT("failed");
}

// The directory UAT logs to on this platform.
FString UatLogDirectory();

// package_status's logDirectory and uatLog; a failed job's failure line; a finished job's containers under the archive.
void AppendOutputs(const FJob& Job, const FString& Status, const TSharedPtr<FJsonObject>& Result);
}

#pragma once

#include "CoreMinimal.h"

class FMonitoredProcess;

// A child process the editor starts for a long call, owned here so the call can stop it. package_project went through
// IUATHelperModule::CreateUatTask, which keeps its process to itself: only the editor's toast could cancel it, so a
// package started by a call ran for tens of minutes with no way to stop it from the call. RunUAT, and the commandlets
// the editor runs as external processes (a World Partition HLOD build), are started here instead: their output is
// written to a log, the last lines kept for the reply, and Cancel stops them, children included.
namespace McpProcessRun
{
struct FEnded
{
	FString Result;       // "Completed", "Failed" or "Canceled", the words UAT's own task reports
	int32 ReturnCode = -1;
	double Seconds = 0.0;
	TArray<FString> Tail; // the last lines the process wrote
};

// Starts Executable with Params, its output written to LogPath (none when empty: a process that writes its own log).
// OnEnded runs on the game thread, on the core ticker between frames, once it has ended.
// Null with OutError when it could not start.
TSharedPtr<FMonitoredProcess> Start(const FString& Executable, const FString& Params, const FString& LogPath,
	TFunction<void(const FEnded&)> OnEnded, FString& OutError);

// Starts RunUAT with CommandLine, as Start does.
TSharedPtr<FMonitoredProcess> StartUat(const FString& CommandLine, const FString& LogPath,
	TFunction<void(const FEnded&)> OnEnded, FString& OutError);

// Stops the run and every process it started: they are asked to quit, and whatever still runs after a few seconds is
// killed. OnEnded then reports "Canceled", once they have gone.
void Cancel(const TSharedPtr<FMonitoredProcess>& Process);
}

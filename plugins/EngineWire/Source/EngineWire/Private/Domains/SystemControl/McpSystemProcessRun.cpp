#include "Domains/SystemControl/McpSystemProcessRun.h"

#include "Containers/Ticker.h"
#include "Domains/SystemControl/McpSystemPackageJobs.h"
#include "HAL/PlatformMisc.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/Archive.h"

#if PLATFORM_UNIX || PLATFORM_MAC
#include <signal.h>
#endif

namespace McpProcessRun
{
namespace
{
constexpr int32 TailLines = 40;
// How long a cancelled process has to quit when asked before it is killed.
constexpr double KillGraceSeconds = 5.0;

// What the monitor thread writes and the game thread reads once the run has ended.
struct FRunState
{
	FCriticalSection Mutex;
	TUniquePtr<FArchive> Log;
	TArray<FString> Tail;
	double StartSeconds = 0.0;
	bool bEnded = false;
	TSharedPtr<FMonitoredProcess> Process;  // kept alive until it has ended
	TFunction<void(const FEnded&)> OnEnded;
};

// Whether a cancelled run's processes have gone. On Linux and macOS the engine's cancel only asks them to quit (SIGTERM),
// which an Unreal commandlet still starting up does not do; and the cancel closes the read end of its output pipe in the
// editor while the child holds an inherited copy, so once that pipe fills the child blocks writing to it for good. What
// is left of the run's process group after the grace is killed. On Windows the cancel already terminates the tree.
bool Gone(FRunState& State, double SinceCancel)
{
	FProcHandle Handle = State.Process->GetProcessHandle();
	const bool bRunning = Handle.IsValid() && FPlatformProcess::IsProcRunning(Handle);
	if (bRunning && SinceCancel < KillGraceSeconds)
	{
		return false;
	}
#if PLATFORM_UNIX || PLATFORM_MAC
	// The engine starts each child as the leader of its own process group, so the group is the tree it started.
	if (Handle.IsValid() && Handle.Get() > 0)
	{
		kill(-Handle.Get(), SIGKILL);
	}
#endif
	return !bRunning;
}

void Finish(const TSharedRef<FRunState>& State, const TCHAR* Result, int32 ReturnCode)
{
	{
		FScopeLock Lock(&State->Mutex);
		if (State->bEnded)
		{
			return;
		}
		State->bEnded = true;
		State->Log.Reset();
	}
	const bool bCanceled = FCString::Strcmp(Result, TEXT("Canceled")) == 0;
	const double EndSeconds = FPlatformTime::Seconds();
	// On the core ticker, between frames: a task-graph task on the game thread can run inside the world's tick, where
	// what OnEnded does next (an HLOD build opens its level again) asserts in the tick manager. A cancelled run is
	// reported once its processes have gone, so nothing it started still writes when OnEnded runs.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[State, Result = FString(Result), ReturnCode, bCanceled, EndSeconds](float)
	{
		if (bCanceled && State->Process.IsValid() && !Gone(*State, FPlatformTime::Seconds() - EndSeconds))
		{
			return true;
		}
		FEnded Ended;
		Ended.Result = Result;
		Ended.ReturnCode = ReturnCode;
		Ended.Seconds = FPlatformTime::Seconds() - State->StartSeconds;
		{
			FScopeLock Lock(&State->Mutex);
			Ended.Tail = State->Tail;
		}
		TFunction<void(const FEnded&)> OnEnded = MoveTemp(State->OnEnded);
		State->Process.Reset(); // its thread has fired its last event
		if (OnEnded)
		{
			OnEnded(Ended);
		}
		return false;
	}), 0.25f);
}
}

TSharedPtr<FMonitoredProcess> Start(const FString& Executable, const FString& Params, const FString& LogPath,
	TFunction<void(const FEnded&)> OnEnded, FString& OutError)
{
	const TSharedRef<FRunState> State = MakeShared<FRunState>();
	State->OnEnded = MoveTemp(OnEnded);
	State->StartSeconds = FPlatformTime::Seconds();
	if (!LogPath.IsEmpty())
	{
		State->Log.Reset(IFileManager::Get().CreateFileWriter(*LogPath, FILEWRITE_AllowRead));
	}
	const TSharedPtr<FMonitoredProcess> Process = MakeShared<FMonitoredProcess>(Executable, Params, true, true);
	Process->OnOutput().BindLambda([State](const FString& Line)
	{
		FScopeLock Lock(&State->Mutex);
		if (State->Log)
		{
			const FTCHARToUTF8 Utf8(*(Line + LINE_TERMINATOR));
			State->Log->Serialize(const_cast<ANSICHAR*>(Utf8.Get()), Utf8.Length());
		}
		State->Tail.Add(Line);
		if (State->Tail.Num() > TailLines)
		{
			State->Tail.RemoveAt(0);
		}
	});
	Process->OnCompleted().BindLambda([State](int32 ReturnCode)
	{
		Finish(State, ReturnCode == 0 ? TEXT("Completed") : TEXT("Failed"), ReturnCode);
	});
	Process->OnCanceled().BindLambda([State]() { Finish(State, TEXT("Canceled"), -1); });
	State->Process = Process;
	if (!Process->Launch())
	{
		State->Process.Reset();
		State->Log.Reset();
		OutError = FString::Printf(TEXT("%s could not be started."), *Executable);
		return nullptr;
	}
	return Process;
}

TSharedPtr<FMonitoredProcess> StartUat(const FString& CommandLine, const FString& LogPath,
	TFunction<void(const FEnded&)> OnEnded, FString& OutError)
{
	const FString BatchDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineDir(), TEXT("Build/BatchFiles")));
#if PLATFORM_WINDOWS
	const FString Uat = FPaths::Combine(BatchDir, TEXT("RunUAT.bat"));
	// A batch file runs through the command interpreter, as the editor's own UAT tasks start it.
	const FString Url = TEXT("cmd.exe");
	const FString Params = FString::Printf(TEXT("/c \"\"%s\" %s\""), *Uat, *CommandLine);
#else
	const FString Uat = FPaths::Combine(BatchDir, TEXT("RunUAT.sh"));
	const FString Url = Uat;
	const FString Params = CommandLine;
#endif
	if (!FPaths::FileExists(Uat))
	{
		OutError = FString::Printf(TEXT("RunUAT was not found at %s."), *Uat);
		return nullptr;
	}
	// UAT writes its logs where uebp_LogFolder names (else a folder that differs by platform and by installed or
	// source engine): set for the child it starts, so the job's logs are where McpPackageJobs::UatLogDirectory says.
	const FString Previous = FPlatformMisc::GetEnvironmentVariable(TEXT("uebp_LogFolder"));
	IFileManager::Get().MakeDirectory(*McpPackageJobs::UatLogDirectory(), true);
	FPlatformMisc::SetEnvironmentVar(TEXT("uebp_LogFolder"), *McpPackageJobs::UatLogDirectory());
	TSharedPtr<FMonitoredProcess> Process = Start(Url, Params, LogPath, MoveTemp(OnEnded), OutError);
	// An empty Previous removes the variable (SetEnvironmentVar unsets on an empty value on every platform), as before.
	FPlatformMisc::SetEnvironmentVar(TEXT("uebp_LogFolder"), *Previous);
	return Process;
}

void Cancel(const TSharedPtr<FMonitoredProcess>& Process)
{
	if (Process.IsValid() && Process->Update()) // Update: whether it still runs
	{
		Process->Cancel(true);
	}
}
}

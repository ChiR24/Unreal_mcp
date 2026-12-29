#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Domains/SystemControl/McpSystemPackageJobs.h"

#include "Containers/Ticker.h"
#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "Dom/JsonObject.h"
#include "Domains/Log/McpLogHistory.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "EngineWireSubsystem.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#if PLATFORM_UNIX
#include <signal.h>
#endif

namespace McpSystemControlHandlers {
namespace {

// A packaged build was only ever checked inside the editor: nothing in the tool
// could start the game package_project produced, so "it packaged" stood in for
// "it runs". This starts that game for a short smoke run and closes it again.

// The packaged game of the editor's own platform: package_project archives it under <archive>/<folder>, its binaries
// in <folder>/<Project>/Binaries/<bin>, named <Project><ext> (Development) or <Project>-<bin>-<Configuration><ext>.
struct FLayout { const TCHAR* Folder; const TCHAR* Bin; const TCHAR* Ext; };
#if PLATFORM_WINDOWS
constexpr FLayout HostLayout{TEXT("Windows"), TEXT("Win64"), TEXT(".exe")};
#elif PLATFORM_LINUX
constexpr FLayout HostLayout{TEXT("Linux"), TEXT("Linux"), TEXT("")};
#endif

#if PLATFORM_WINDOWS || PLATFORM_LINUX
// The real game executable, not the bootstrap one at the archive root (the .exe or .sh there): killing the bootstrap
// would orphan the game it had started.
FString FindGameExecutable(const FString& ArchiveDir)
{
	const FString Project = FApp::GetProjectName();
	const FString BinDir = FPaths::Combine(ArchiveDir, HostLayout.Folder, Project, TEXT("Binaries"), HostLayout.Bin);
	const FString Exact = FPaths::Combine(BinDir, Project + HostLayout.Ext);
	if (FPaths::FileExists(Exact)) { return Exact; }
	TArray<FString> Found;
	IFileManager::Get().FindFiles(Found, *FPaths::Combine(BinDir, FString::Printf(TEXT("%s-%s-*%s"), *Project, HostLayout.Bin, HostLayout.Ext)), true, false);
	Found.RemoveAll([](const FString& File) { return File.Contains(TEXT(".")) && FString(HostLayout.Ext).IsEmpty(); }); // .debug, .sym
	if (Found.Num() > 0) { return FPaths::Combine(BinDir, Found[0]); }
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
	return Newest;
}
#endif

// Closes the game at its deadline and records how the run ended. A game that
// quits or crashes before the deadline fails the smoke run. At the deadline the
// game is asked to quit (on Linux a terminate signal, which the engine answers
// with its own shutdown, where it writes what it saves at exit, such as a PSO
// recording) and the run ends once it has, or when ShutdownSeconds pass.
constexpr double ShutdownSeconds = 60.0;

FString SmokeLogPath(const FString& JobId)
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir() / (TEXT("McpBuildRun-") + JobId + TEXT(".log")));
}

bool TickLaunch(const FString& JobId)
{
	McpPackageJobs::FJob* Job = McpPackageJobs::Registry().Find(JobId);
	if (Job == nullptr || !Job->Result.IsEmpty()) { return false; }
	const double Now = FPlatformTime::Seconds();
	const double Elapsed = Now - Job->StartedAtSeconds;
	if (FPlatformProcess::IsProcRunning(Job->Proc))
	{
		if (Elapsed < Job->RunSeconds) { return true; }
		if (Job->ClosingAtSeconds == 0.0)
		{
			Job->ClosingAtSeconds = Now;
			FPlatformProcess::TerminateProc(Job->Proc, true);
			return true;
		}
		if (Now - Job->ClosingAtSeconds < ShutdownSeconds) { return true; }
		// It did not quit when asked: killed, which it cannot ignore (on Linux the second terminate signal could be
		// ignored as the first was, and the job read done while the game ran on).
#if PLATFORM_UNIX
		if (Job->Proc.Get() > 0) { kill(Job->Proc.Get(), SIGKILL); }
#else
		FPlatformProcess::TerminateProc(Job->Proc, true);
#endif
		Job->bKilled = true;
		Job->Result = TEXT("Completed");
	}
	else
	{
		FPlatformProcess::GetProcReturnCode(Job->Proc, &Job->ExitCode);
		Job->Result = Job->ClosingAtSeconds > 0.0 ? TEXT("Completed") : TEXT("ExitedEarly");
	}
	Job->DurationSeconds = Job->ClosingAtSeconds > 0.0 ? Job->ClosingAtSeconds - Job->StartedAtSeconds : Elapsed;
	FPlatformProcess::CloseProc(Job->Proc);
	McpBuildRun::CollectPictures(JobId, *Job);
	return false;
}
}

bool HandleLaunchBuild(UEngineWireSubsystem* Self, const FString& RequestId,
                       const TSharedPtr<FJsonObject>& Payload, FSystemControlSocket RequestingSocket)
{
#if PLATFORM_WINDOWS || PLATFORM_LINUX
	// map: the level to open in place of the game's default map, so each level can have its own smoke run. Letters,
	// digits, '_' and '/' only: the value goes on the game's command line.
	McpPackageJobs::FJob Job;
	Job.Map = GetJsonStringField(Payload, TEXT("map")).TrimStartAndEnd();
	FString Code, Error;
	if (!McpBuildRun::ReadLook(Payload, Job, Code, Error))
	{
		Self->SendAutomationError(RequestingSocket, RequestId, Error + TEXT(". Nothing was started."), Code);
		return true;
	}
	const FString& Map = Job.Map;
	bool bMapIsName = !Map.Contains(TEXT("//")) && !Map.EndsWith(TEXT("/"));
	for (const TCHAR C : Map)
	{
		bMapIsName &= (C >= TCHAR('a') && C <= TCHAR('z')) || (C >= TCHAR('A') && C <= TCHAR('Z'))
			|| (C >= TCHAR('0') && C <= TCHAR('9')) || C == TCHAR('_') || C == TCHAR('/');
	}
	if (!Map.IsEmpty() && !bMapIsName)
	{
		Self->SendAutomationError(RequestingSocket, RequestId, FString::Printf(
			TEXT("map '%s' is not a level path or name (/Game/Maps/L_Main or L_Main). Nothing was started."), *Map),
			TEXT("INVALID_ARGUMENT"));
		return true;
	}

	FString ArchiveDir;
	Payload->TryGetStringField(TEXT("archiveDirectory"), ArchiveDir);
	ArchiveDir.TrimStartAndEndInline();
	// A relative archive directory is the project's, as package_project takes it.
	if (ArchiveDir.IsEmpty()) { ArchiveDir = TEXT("Packaged"); }
	ArchiveDir = FPaths::ConvertRelativePathToFull(FPaths::IsRelative(ArchiveDir) ? FPaths::Combine(FPaths::ProjectDir(), ArchiveDir) : ArchiveDir);
	FPaths::NormalizeDirectoryName(ArchiveDir);
	// Only a build inside this project may run: an archive directory anywhere else
	// would let a caller start any executable that happens to carry its name.
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	if (!FPaths::IsUnderDirectory(ArchiveDir, ProjectDir))
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			FString::Printf(TEXT("archiveDirectory must be inside the project (%s)."), *ProjectDir),
			TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const FString Exe = FindGameExecutable(ArchiveDir);
	if (Exe.IsEmpty())
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			FString::Printf(TEXT("No packaged %s game under %s. Run package_project first."), HostLayout.Bin, *ArchiveDir),
			TEXT("BUILD_NOT_FOUND"));
		return true;
	}
	// <Name>-<bin>-<Configuration> for DebugGame, Test and Shipping; a Development build carries no suffix.
	Job.Configuration = TEXT("Development");
	FPaths::GetBaseFilename(Exe).Split(FString::Printf(TEXT("-%s-"), HostLayout.Bin), nullptr, &Job.Configuration);
	const bool bShipping = Job.Configuration == TEXT("Shipping");
	if (bShipping && !Job.Look.IsEmpty())
	{
		Self->SendAutomationError(RequestingSocket, RequestId, FString::Printf(
			TEXT("This is a Shipping build, which takes no picture of itself, so it cannot be held against look '%s'. Package with configuration Development. Nothing was started."), *Job.Look),
			TEXT("NOT_SUPPORTED"));
		return true;
	}

	double Seconds = GetJsonNumberField(Payload, TEXT("seconds"), 20.0);
	Seconds = FMath::Clamp(Seconds, 5.0, 120.0);
	bool bWindowed = false;
	Payload->TryGetBoolField(TEXT("windowed"), bWindowed);

	const FString JobId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	const FString GameLog = SmokeLogPath(JobId);

	// Offscreen by default: no window appears and nobody's focus is taken.
	// No -FORCELOGFLUSH: a flush per line slowed startup several-fold, and an idle
	// title screen simply logs nothing more, which is not a truncated log.
	// A level on a game's command line comes first, before any switch.
	const FString MapArg = Map.IsEmpty() ? FString() : Map + TEXT(" ");
	// logPso: the game records every pipeline state it creates (-logPSO); bundle_pipeline_cache turns the recordings
	// into the bundled cache.
	bool bLogPso = false;
	Payload->TryGetBoolField(TEXT("logPso"), bLogPso);
	// The editor's own choice of graphics device carries over: on a machine whose editor runs on a software or CPU
	// device (no GPU), the game started here would refuse the same device without the same switches.
	FString Device;
	for (const TCHAR* Switch : {TEXT("vulkan"), TEXT("dx11"), TEXT("dx12"), TEXT("AllowSoftwareRendering"), TEXT("AllowCPUDevices")})
	{
		if (FParse::Param(FCommandLine::Get(), Switch)) Device += FString::Printf(TEXT(" -%s"), Switch);
	}
	// Vulkan keeps no file cache while precaching runs unless asked. The recording is written at shutdown; on Windows,
	// where the deadline ends the process outright, it is also saved every few seconds as the game runs.
	const TCHAR* LogPso = PLATFORM_WINDOWS
		? TEXT(" -logPSO -dpcvars=r.ShaderPipelineCache.Enabled=1,r.Vulkan.EnablePSOFileCacheWhenPrecachingActive=1,r.ShaderPipelineCache.AutoSaveTimeBoundPSO=10")
		: TEXT(" -logPSO -dpcvars=r.ShaderPipelineCache.Enabled=1,r.Vulkan.EnablePSOFileCacheWhenPrecachingActive=1");
	const FString Args = FString::Printf(TEXT("%s%s-windowed -ForceRes -ResX=%d -ResY=%d -unattended -nosplash -abslog=\"%s\"%s%s"), *MapArg,
		bWindowed ? TEXT("") : TEXT("-RenderOffscreen "), Job.PictureSize.X, Job.PictureSize.Y, *GameLog,
		bLogPso ? LogPso : TEXT(""), *Device);
	// Two thousand characters that take the pictures: not in the command line package_status answers with.
	const FString Pictures = bShipping ? FString() : McpBuildRun::PictureSwitches(JobId);

	Job.bLaunch = true;
	Job.CommandLine = FString::Printf(TEXT("\"%s\" %s"), *Exe, *Args);
	Job.ArchiveDirectory = ArchiveDir;
	Job.Platform = HostLayout.Bin;
	Job.bLogPso = bLogPso;
	Job.GameLogPath = GameLog;
	// A packaged game that is not Shipping keeps its Saved folder beside its Binaries.
	Job.GameSaved = FPaths::Combine(ArchiveDir, HostLayout.Folder, FApp::GetProjectName(), TEXT("Saved"));
	Job.RunSeconds = Seconds;
	Job.StartedAtSeconds = FPlatformTime::Seconds();
	Job.Proc = FPlatformProcess::CreateProc(*Exe, *(Args + Pictures), true, false, false, nullptr, 0, nullptr, nullptr);
	if (!Job.Proc.IsValid())
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			FString::Printf(TEXT("Could not start %s."), *Exe), TEXT("LAUNCH_FAILED"));
		return true;
	}
	McpPackageJobs::Registry().Add(JobId, Job);
	// ponytail: a run still going when the editor closes keeps running; it is capped at 120 s.
	FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([JobId](float) { return TickLaunch(JobId); }), 0.5f);

	TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetStringField(TEXT("jobId"), JobId);
	Result->SetStringField(TEXT("status"), TEXT("running"));
	Result->SetStringField(TEXT("executable"), Exe);
	Result->SetStringField(TEXT("gameLogPath"), GameLog);
	if (!Map.IsEmpty()) { Result->SetStringField(TEXT("map"), Map); }
	Result->SetNumberField(TEXT("seconds"), Seconds);
	Result->SetBoolField(TEXT("logPso"), bLogPso);
	Self->SendAutomationResponse(RequestingSocket, RequestId, true,
		FString::Printf(TEXT("Packaged game started for a %.0f s smoke run; poll package_status with this jobId."), Seconds),
		Result);
	return true;
#else
	Self->SendAutomationError(RequestingSocket, RequestId,
		TEXT("launch_build starts a packaged Win64 or Linux game and needs an editor on that platform."), TEXT("NOT_SUPPORTED"));
	return true;
#endif
}

void AppendLaunchStatus(const McpPackageJobs::FJob& Job, const TSharedPtr<FJsonObject>& Result)
{
	Result->SetStringField(TEXT("gameLogPath"), Job.GameLogPath);
	if (Job.bLogPso)
	{
		Result->SetArrayField(TEXT("psoRecordings"), McpHandlerUtils::ToJsonStringArray(FindPsoRecordings(Job.ArchiveDirectory)));
	}
	if (!Job.Map.IsEmpty()) { Result->SetStringField(TEXT("map"), Job.Map); }
	if (Job.Result == TEXT("ExitedEarly")) { Result->SetNumberField(TEXT("exitCode"), Job.ExitCode); }
	if (Job.bKilled) { Result->SetBoolField(TEXT("killed"), true); }
	if (!Job.Result.IsEmpty()) { McpBuildRun::AppendPictures(Job, Result); }
	// The game may still hold its log open for writing.
	FString Text;
	FFileHelper::LoadFileToString(Text, *Job.GameLogPath, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite);
	// No log is not a clean log: a Shipping run answered errorCount 0 and no maps loaded, which read as a clean
	// run although nothing had been seen at all.
	if (Text.IsEmpty())
	{
		if (!Job.Result.IsEmpty())
		{
			const bool bLogless = Job.Configuration == TEXT("Shipping") || Job.Configuration == TEXT("Test");
			McpHandlerUtils::AppendWarning(Result, FString::Printf(
				TEXT("The game wrote no log%s, so this run does not show which maps it loaded or what errors it hit.%s"),
				bLogless ? TEXT(" (a Shipping or Test build logs nothing)") : TEXT(""),
				bLogless ? TEXT(" Package with configuration Development for a run whose log can be read.") : TEXT("")));
		}
		return;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	Lines.RemoveAll([](const FString& Line) { return Line.Contains(McpBuildRun::PicturePrefix); });
	int32 Errors = 0;
	// "LogLoad: Took 0.12 seconds to LoadMap(/Game/Maps/L_Main)" is the proof the
	// game reached a level rather than just initialising the engine.
	TArray<TSharedPtr<FJsonValue>> Maps;
	for (const FString& Line : Lines)
	{
		if (Line.Contains(TEXT(": Error: ")) || Line.Contains(TEXT("Fatal error"))) { ++Errors; }
		FString Map;
		if (Line.Split(TEXT("to LoadMap("), nullptr, &Map) && Map.Split(TEXT(")"), &Map, nullptr))
		{
			Maps.Add(MakeShared<FJsonValueString>(Map));
		}
	}
	Result->SetArrayField(TEXT("mapsLoaded"), Maps);
	// A level that is not in the game (or not cooked) leaves the game on its default map, still running: the run
	// "succeeds" without ever having opened what it was asked to.
	if (!Job.Map.IsEmpty() && !Job.Result.IsEmpty() && !Maps.ContainsByPredicate([&Job](const TSharedPtr<FJsonValue>& Loaded)
		{
			const FString Path = Loaded->AsString();
			return Path.Equals(Job.Map, ESearchCase::IgnoreCase) || Path.EndsWith(TEXT("/") + Job.Map, ESearchCase::IgnoreCase);
		}))
	{
		McpHandlerUtils::AppendWarning(Result, FString::Printf(
			TEXT("The game never logged loading %s, so this run did not test it: check the name, and that the level "
			     "is in the packaged maps (package_project maps)."), *Job.Map));
	}
	TArray<TSharedPtr<FJsonValue>> Tail;
	for (int32 Index = FMath::Max(0, Lines.Num() - 30); Index < Lines.Num(); ++Index)
	{
		// Same redaction as read_log: the game's log carries host paths and account ids too.
		Tail.Add(MakeShared<FJsonValueString>(EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(
			FMcpLogHistory::KeepDiagnosticFileName(Lines[Index]))));
	}
	Result->SetNumberField(TEXT("errorCount"), Errors);
	Result->SetArrayField(TEXT("logTail"), Tail);
}
}

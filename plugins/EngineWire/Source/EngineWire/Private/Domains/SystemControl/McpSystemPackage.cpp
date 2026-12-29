#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"
#include "Domains/SystemControl/Launch/McpBuildRunGame.h"
#include "Domains/SystemControl/McpSystemPackageJobs.h"
#include "Domains/SystemControl/McpSystemPackageCommand.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Security/McpCommandValidate.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "EngineWireSubsystem.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Interfaces/IPluginManager.h"
#include "HAL/PlatformTime.h"

#include "Domains/SystemControl/McpSystemProcessRun.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/MonitoredProcess.h"

namespace McpSystemControlHandlers {
namespace {

TArray<TSharedPtr<FJsonValue>> TailOf(const TArray<FString>& Lines)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FString& Line : Lines) { Out.Add(MakeShared<FJsonValueString>(Line)); }
	return Out;
}
}

bool HandlePackageProject(UEngineWireSubsystem* Self, const FString& RequestId,
                          const TSharedPtr<FJsonObject>& Payload, FSystemControlSocket RequestingSocket)
{
	// UAT compiles and runs the project's C# build rules and scripts, and its build and cook compile and load the
	// project's C++, all on this computer.
	if (McpCapabilityPrincipal::ActiveRequestIsRemote())
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			TEXT("An app signed in from outside this machine cannot package or cook the project: the Automation Tool compiles and runs the project's C# build rules and its C++ on this computer. Nothing was started."),
			TEXT("REMOTE_NOT_PERMITTED"));
		return true;
	}

	const FString ProjectPath = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
	if (ProjectPath.IsEmpty() || !FPaths::FileExists(ProjectPath))
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			TEXT("No .uproject on disk to package."), TEXT("PROJECT_NOT_FOUND"));
		return true;
	}

	FString Platform = TEXT("Win64");
	Payload->TryGetStringField(TEXT("platform"), Platform);
	Platform.TrimStartAndEndInline();
	if (!McpIsAllowedUbtPlatform(Platform))
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			FString::Printf(TEXT("platform '%s' is not allowed. Allowed: Win64, Mac, Linux, LinuxArm64, Android, IOS, TVOS, HoloLens, VisionOS."), *Platform),
			TEXT("INVALID_ARGUMENT"));
		return true;
	}

	FString Configuration = TEXT("Development");
	Payload->TryGetStringField(TEXT("configuration"), Configuration);
	Configuration.TrimStartAndEndInline();
	if (!McpIsAllowedUbtConfiguration(Configuration))
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			FString::Printf(TEXT("configuration '%s' is not allowed. Allowed: Debug, DebugGame, Development, Test, Shipping."), *Configuration),
			TEXT("INVALID_ARGUMENT"));
		return true;
	}

	FString ArchiveDir;
	Payload->TryGetStringField(TEXT("archiveDirectory"), ArchiveDir);
	ArchiveDir.TrimStartAndEndInline();
	if (ArchiveDir.IsEmpty())
	{
		ArchiveDir = FPaths::Combine(FPaths::ProjectDir(), TEXT("Packaged"));
	}
	// A relative archive directory is the project's, not the editor binary's working directory.
	ArchiveDir = FPaths::ConvertRelativePathToFull(FPaths::IsRelative(ArchiveDir) ? FPaths::Combine(FPaths::ProjectDir(), ArchiveDir) : ArchiveDir);
	if (ArchiveDir.Contains(TEXT("\"")))
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			TEXT("archiveDirectory contains a quote."), TEXT("INVALID_ARGUMENT"));
		return true;
	}

	FString Maps;
	FString MapError;
	if (!McpPackageCommand::CollectMaps(Payload, Maps, MapError))
	{
		Self->SendAutomationError(RequestingSocket, RequestId, MapError, TEXT("INVALID_ARGUMENT"));
		return true;
	}

	bool bPak = true;
	Payload->TryGetBoolField(TEXT("pak"), bPak);
	bool bBuild = true;
	Payload->TryGetBoolField(TEXT("build"), bBuild);
	bool bCookOnly = false;
	Payload->TryGetBoolField(TEXT("cookOnly"), bCookOnly);

	// The launcher, the binaries and an Android package take the game target's name, not the project's.
	FString Target, TargetFile, TargetError, TargetCode;
	bool bTargetCreated = false;
	Payload->TryGetStringField(TEXT("executableName"), Target);
	Target.TrimStartAndEndInline();
	if (!Target.IsEmpty() && !McpEnsureGameTarget(Target, TargetFile, bTargetCreated, TargetError, TargetCode))
	{
		Self->SendAutomationError(RequestingSocket, RequestId, TargetError, TargetCode);
		return true;
	}

	McpPackageCommand::FRelease Release;
	Payload->TryGetStringField(TEXT("releaseVersion"), Release.Create);
	Payload->TryGetStringField(TEXT("dlcName"), Release.Dlc);
	Payload->TryGetStringField(TEXT("basedOnReleaseVersion"), Release.BasedOn);
	const TCHAR* ReleaseError = (!Release.Create.IsEmpty() && !McpPackageCommand::IsPlainName(Release.Create)) || (!Release.BasedOn.IsEmpty() && !McpPackageCommand::IsPlainName(Release.BasedOn))
		? TEXT("releaseVersion and basedOnReleaseVersion take a version name: letters, digits, '.', '_' or '-'.")
		: !Release.Dlc.IsEmpty() && !McpPackageCommand::IsPlainName(Release.Dlc) ? TEXT("dlcName is the name of a plugin of the project.")
		: Release.Dlc.IsEmpty() != Release.BasedOn.IsEmpty() ? TEXT("dlcName and basedOnReleaseVersion go together: the DLC is cooked against that release.")
		: !Release.Dlc.IsEmpty() && !Release.Create.IsEmpty() ? TEXT("A DLC cook makes no release: cook the release first (releaseVersion), then the DLC on it.") : nullptr;
	if (ReleaseError)
	{
		Self->SendAutomationError(RequestingSocket, RequestId, ReleaseError, TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const TSharedPtr<IPlugin> Pack = Release.Dlc.IsEmpty() ? nullptr : IPluginManager::Get().FindPlugin(Release.Dlc);
	if (!Release.Dlc.IsEmpty() && !(Pack.IsValid() && Pack->GetLoadedFrom() == EPluginLoadedFrom::Project))
	{
		Self->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("dlcName '%s' is not a plugin in the project's Plugins folder."), *Release.Dlc), TEXT("PLUGIN_NOT_FOUND"));
		return true;
	}
	// Said before the cook starts: a level the game opens by its name alone, or a plugin its content needs, is found missing only by whoever plays it.
	TArray<FString> MapList, LeftOut = McpShipReadiness::PluginsLeftOut();
	Maps.ParseIntoArray(MapList, TEXT("+"));
	for (const McpShipReadiness::FLevelLeftOut& Level : Release.Dlc.IsEmpty() ? McpShipReadiness::LevelsLeftOut(MapList) : TArray<McpShipReadiness::FLevelLeftOut>())
	{
		LeftOut.Add(McpShipReadiness::Describe(Level));
	}
	const FString CommandLine =
		McpPackageCommand::BuildCommandLine(ProjectPath, Platform, Configuration, ArchiveDir, Maps, Target, bPak, bBuild, bCookOnly, Release);
	const FString JobId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	const FString RunLogPath = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Logs"), FString::Printf(TEXT("McpPackage-%s.log"), *JobId)));

	// The reply waits for UAT to end, so the call itself reports what packaging did: past the client's time limit it
	// answers as a task (manage_tools get_task_result, tasks/get), and a cancel of that task stops UAT and its cook.
	TSharedPtr<FJsonObject> Started = McpHandlerUtils::CreateResultObject();
	Started->SetStringField(TEXT("jobId"), JobId);
	Started->SetStringField(TEXT("platform"), Platform);
	Started->SetStringField(TEXT("configuration"), Configuration);
	if (!bCookOnly) { Started->SetStringField(TEXT("archiveDirectory"), ArchiveDir); }
	Started->SetBoolField(TEXT("cookOnly"), bCookOnly);
	Started->SetStringField(TEXT("commandLine"), CommandLine);
	Started->SetStringField(TEXT("logPath"), RunLogPath);
	if (LeftOut.Num() > 0) { Started->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray(LeftOut)); }
	if (!Target.IsEmpty())
	{
		Started->SetStringField(TEXT("executableName"), Target);
		Started->SetStringField(TEXT("targetFile"), TargetFile);
		Started->SetBoolField(TEXT("targetCreated"), bTargetCreated);
	}
	const TWeakObjectPtr<UEngineWireSubsystem> WeakSelf(Self);
	FString StartError;
	const TSharedPtr<FMonitoredProcess> Process = McpProcessRun::StartUat(CommandLine, RunLogPath,
		[WeakSelf, JobId, RequestId, RequestingSocket, Started, bCookOnly](const McpProcessRun::FEnded& Ended)
		{
			McpPackageJobs::FJob* Tracked = McpPackageJobs::Registry().Find(JobId);
			if (Tracked)
			{
				Tracked->Result = Ended.Result;
				Tracked->DurationSeconds = Ended.Seconds;
				Tracked->Uat.Reset();
			}
			UEngineWireSubsystem* Subsystem = WeakSelf.Get();
			if (!Subsystem) { return; }
			Subsystem->RunLatentReply(RequestId, TEXT("system_control package_project"), [Subsystem, JobId, RequestId, RequestingSocket, Started, bCookOnly, Ended]()
			{
				McpPackageJobs::FJob* Job = McpPackageJobs::Registry().Find(JobId); // looked up again: a later tick may run this
				TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>(*Started);
				Result->SetStringField(TEXT("status"), Job ? McpPackageJobs::StatusOf(*Job) : TEXT("failed"));
				Result->SetStringField(TEXT("uatResult"), Ended.Result);
				Result->SetNumberField(TEXT("returnCode"), Ended.ReturnCode);
				Result->SetNumberField(TEXT("durationSeconds"), Ended.Seconds);
				const TCHAR* What = bCookOnly ? TEXT("Cook") : TEXT("Packaging");
				if (Ended.Result == TEXT("Completed"))
				{
					const TSharedPtr<FJsonObject> Next = Job && !bCookOnly ? McpBuildRun::LaunchCall(Job->Platform, Job->ArchiveDirectory) : nullptr;
					if (Next.IsValid()) { Result->SetObjectField(TEXT("nextCall"), Next); }
					Subsystem->SendAutomationResponse(RequestingSocket, RequestId, true,
						FString::Printf(TEXT("%s completed in %.0f s."), What, Ended.Seconds), Result);
					return;
				}
				Result->SetArrayField(TEXT("logTail"), TailOf(Ended.Tail));
				if (Job) { McpPackageJobs::AppendOutputs(*Job, TEXT("failed"), Result); } // failure: the first line saying why
				const bool bCancelled = Ended.Result == TEXT("Canceled");
				Subsystem->SendAutomationResponse(RequestingSocket, RequestId, false, bCancelled
					? FString::Printf(TEXT("%s cancelled after %.0f s: UAT and the cook it started were stopped. Anything already written to the archive or cooked folders stays."), What, Ended.Seconds)
					: FString::Printf(TEXT("%s failed (UAT exit code %d). failure has the first line that says why, logTail the last lines, logPath the whole log."), What, Ended.ReturnCode),
					Result, bCancelled ? TEXT("CANCELLED") : TEXT("PACKAGE_FAILED"));
			});
		}, StartError);
	if (!Process.IsValid())
	{
		Self->SendAutomationError(RequestingSocket, RequestId, StartError, TEXT("PROCESS_LAUNCH_FAILED"));
		return true;
	}

	McpPackageJobs::FJob Job;
	Job.CommandLine = CommandLine;
	Job.ArchiveDirectory = ArchiveDir;
	Job.Platform = Platform;
	Job.Configuration = Configuration;
	Job.StartedAtSeconds = FPlatformTime::Seconds();
	Job.Uat = Process;
	Job.LogPath = RunLogPath;
	McpPackageJobs::Registry().Add(JobId, Job);
	const TWeakPtr<FMonitoredProcess> WeakProcess = Process;
	Self->RegisterAutomationRequestCancellation(RequestId, [WeakProcess]() { McpProcessRun::Cancel(WeakProcess.Pin()); });
	Self->SendProgressUpdate(RequestId, 0.0f,
		FString::Printf(TEXT("%s started (job %s); its log is %s. %s"), bCookOnly ? TEXT("Cook") : TEXT("Packaging"), *JobId, *RunLogPath, *FString::Join(LeftOut, TEXT(" "))).TrimEnd(),
		true);
	return true;
}

bool HandlePackageStatus(UEngineWireSubsystem* Self, const FString& RequestId,
                         const TSharedPtr<FJsonObject>& Payload, FSystemControlSocket RequestingSocket)
{
	FString JobId;
	Payload->TryGetStringField(TEXT("jobId"), JobId);
	JobId.TrimStartAndEndInline();

	TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	if (JobId.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> Ids;
		for (const TPair<FString, McpPackageJobs::FJob>& Pair : McpPackageJobs::Registry())
		{
			Ids.Add(MakeShared<FJsonValueString>(Pair.Key));
		}
		Result->SetArrayField(TEXT("jobIds"), Ids);
		Self->SendAutomationResponse(RequestingSocket, RequestId, true,
			FString::Printf(TEXT("%d packaging job(s) this session. Pass jobId for one."), Ids.Num()), Result);
		return true;
	}

	const McpPackageJobs::FJob* Job = McpPackageJobs::Registry().Find(JobId);
	if (Job == nullptr)
	{
		Self->SendAutomationError(RequestingSocket, RequestId,
			FString::Printf(TEXT("No packaging job '%s' in this editor session. Jobs do not survive a restart."), *JobId),
			TEXT("JOB_NOT_FOUND"));
		return true;
	}

	const FString Status = McpPackageJobs::StatusOf(*Job);
	Result->SetStringField(TEXT("jobId"), JobId);
	Result->SetStringField(TEXT("status"), Status);
	Result->SetStringField(TEXT("platform"), Job->Platform);
	Result->SetStringField(TEXT("configuration"), Job->Configuration);
	Result->SetStringField(TEXT("archiveDirectory"), Job->ArchiveDirectory);
	Result->SetStringField(TEXT("commandLine"), Job->CommandLine);
	Result->SetNumberField(TEXT("elapsedSeconds"),
		Status == TEXT("running") ? FPlatformTime::Seconds() - Job->StartedAtSeconds : Job->DurationSeconds);
	if (!Job->Result.IsEmpty()) { Result->SetStringField(TEXT("uatResult"), Job->Result); }
	// A failed pack leaves nothing to point at, so say where UAT logged and why it stopped.
	McpPackageJobs::AppendOutputs(*Job, Status, Result);
	if (!Job->LogPath.IsEmpty()) { Result->SetStringField(TEXT("logPath"), Job->LogPath); }
	if (Job->bLaunch)
	{
		AppendLaunchStatus(*Job, Result);
	}
	Self->SendAutomationResponse(RequestingSocket, RequestId, true,
		FString::Printf(TEXT("%s %s %s."), Job->bLaunch ? TEXT("Build run") : TEXT("Packaging job"), *JobId,
			Status == TEXT("running") ? TEXT("is running") : *Status), Result);
	return true;
}
}

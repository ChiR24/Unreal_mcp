// Copyright (c) 2025 EngineWire Contributors
//
// The states of a preflight call (McpPreflight.h), read without holding the game thread. The walk of the roots'
// folders runs on a worker thread while the provider updates their states in one asynchronous status pass (with the
// modified state, which Perforce reads apart). A folder gone from disk is in that pass where the provider reports the
// files deleted in it (TraitsOf); Git's status of one reports none of them. A file that pass left with no state
// (Perforce reports no file it never had, Git none it ignores) is asked about in a pass of its own, never the whole set
// again, and so is, on Git, each file gone from disk the provider's cache holds under the roots: Git stamps no state,
// so only a fresh answer tells a delete still to submit from one committed or reverted since. When git itself fails,
// the pass still ends as one that succeeded and leaves the cached states as they were, so its error is kept for the read
// to refuse on: a verdict on states of an earlier call would be a guess. The provider's completion comes back on the
// game thread; the change is then read as the request's latent reply, under its caller's paths. A provider turned off
// or replaced while a pass runs is ticked no more and never answers: the call goes on without it, and the read refuses
// SOURCE_CONTROL_UNAVAILABLE.

#include "Preflight/McpPreflight.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SourceControlOperations.h"

namespace McpPreflight
{
namespace
{
const TCHAR* const PfStartAction = TEXT("manage_asset preflight_submit");

// Why a status pass left the states unread; empty when it read them. Git's worker reports success whatever git did, so
// what git died of ("fatal: ...") is read from the operation's messages; its warnings are none.
FString PfUnanswered(const ISourceControlOperation& Update, ECommandResult::Type Result)
{
	for (const FText& Each : Update.GetResultInfo().ErrorMessages)
	{
		if (Each.ToString().Contains(TEXT("fatal: ")))
		{
			return Each.ToString().TrimStartAndEnd();
		}
	}
	return Result == ECommandResult::Succeeded ? FString() : FString(TEXT("the status was refused or cancelled"));
}

// Asks Call's provider (the one in use) for Files' states asynchronously; Then runs once, on the game thread, when it is
// done, refused the operation at once, or is no longer the one in use. A pass that left the states of a provider that
// stamps none unread is kept in Call (the others' stamps say which states are of this call).
void PfStartStatus(const TSharedRef<FCall>& Call, const TArray<FString>& Files, TFunction<void()> Then)
{
	const FString Provider = Call->Read.Provider;
	const TSharedRef<bool> bBack = MakeShared<bool>(false);
	auto Back = [bBack, Then]() {
		if (!*bBack)
		{
			*bBack = true;
			Then();
		}
	};
	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> Update = ISourceControlOperation::Create<FUpdateStatus>();
	Update->SetUpdateModifiedState(true);
	// a folder is a path ending in a separator, so Perforce statuses one gone from disk through its client view
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
	Update->SetRequireDirPathEndWithSeparator(true);
#endif
	auto Keep = [Call, bStamps = TraitsOf(Provider).bStampsStates](const ISourceControlOperation& Done, ECommandResult::Type How) {
		if (!bStamps && Call->Unanswered.IsEmpty())
		{
			Call->Unanswered = PfUnanswered(Done, How);
		}
	};
	const ECommandResult::Type Result = ISourceControlModule::Get().GetProvider().Execute(Update, Files, EConcurrency::Asynchronous,
		FSourceControlOperationComplete::CreateLambda([Back, Keep](const FSourceControlOperationRef& Done, ECommandResult::Type How) {
			Keep(*Done, How);
			Back();
		}));
	if (Result == ECommandResult::Failed)
	{
		Keep(*Update, Result);
		Back();
		return;
	}
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([bBack, Back, Provider](float) {
		ISourceControlModule& Module = ISourceControlModule::Get();
		if (!*bBack && (!Module.IsEnabled() || Module.GetProvider().GetName().ToString() != Provider))
		{
			Back();
		}
		return !*bBack;
	}), 0.0f);
}

// The change read and judged as the request's latent reply: its caller's paths hold for what it reads and names.
void PfStartRead(const TSharedRef<FCall>& Call)
{
	UEngineWireSubsystem* Self = Call->Bridge.Get();
	if (!Self || Call->bDone)
	{
		return;
	}
	Self->RunLatentReply(Call->RequestId, PfStartAction, [Self, Call]() {
		FString Why, Code;
		if (!ReadChange(*Call, Why, Code))
		{
			Call->bDone = true;
			Self->SendAutomationError(Call->Socket, Call->RequestId, Why, Code);
			return;
		}
		FetchHeads(Call);
	});
}

// The walk and the roots' status pass are both back: the files are those on disk and those the provider reports under
// the roots (a delete is gone from disk); the ones on disk it gave no state for, and on a provider that stamps no state
// those gone from disk, are asked about once more, by name.
void PfStartJoin(const TSharedRef<FCall>& Call)
{
	if (--Call->Waiting > 0 || Call->bDone)
	{
		return;
	}
	ISourceControlModule& Module = ISourceControlModule::Get();
	TSet<FString> Files = Call->OnDisk;
	TArray<FString> ByName;
	if (Module.IsEnabled() && Module.GetProvider().GetName().ToString() == Call->Read.Provider)
	{
		ISourceControlProvider& Provider = Module.GetProvider();
		const TArray<FString>& Dirs = Call->Dirs;
		for (const FSourceControlStateRef& State : Provider.GetCachedStateByPredicate([&Dirs](const FSourceControlStateRef& S) {
				 return Dirs.ContainsByPredicate([&S](const FString& Dir) { return S->GetFilename().StartsWith(Dir); });
			 }))
		{
			const FString File = FPaths::ConvertRelativePathToFull(State->GetFilename());
			if (File.EndsWith(FPackageName::GetAssetPackageExtension()) || File.EndsWith(FPackageName::GetMapPackageExtension()))
			{
				Files.Add(File);
			}
		}
		const bool bStamps = TraitsOf(Call->Read.Provider).bStampsStates;
		for (const FString& File : Files)
		{
			const FSourceControlStatePtr State = Provider.GetState(File, EStateCacheUsage::Use);
			if (Call->OnDisk.Contains(File) ? (!State.IsValid() || State->IsUnknown()) : !bStamps)
			{
				ByName.Add(File);
			}
		}
	}
	Call->Files = Files.Array();
	if (ByName.IsEmpty())
	{
		PfStartRead(Call);
		return;
	}
	PfStartStatus(Call, ByName, [Call]() { PfStartRead(Call); });
}
} // namespace

void Begin(const TSharedRef<FCall>& Call)
{
	// two to come back: the walk of the folders (a worker thread) and the provider's status pass of them
	Call->Waiting = 2;
	Call->Asked = FDateTime::Now();
	const TArray<FString> Dirs = Call->Dirs;
	Async(EAsyncExecution::Thread, [Call, Dirs]() {
		TSet<FString> Found = PackageFilesUnder(Dirs);
		AsyncTask(ENamedThreads::GameThread, [Call, Found = MoveTemp(Found)]() mutable {
			Call->OnDisk = MoveTemp(Found);
			PfStartJoin(Call);
		});
	});
	TArray<FString> Statused = Dirs;
	if (!TraitsOf(Call->Read.Provider).bStatusesGoneFolders)
	{
		Statused.RemoveAll([](const FString& Dir) { return !IFileManager::Get().DirectoryExists(*Dir); });
	}
	if (Statused.IsEmpty())
	{
		PfStartJoin(Call);
		return;
	}
	PfStartStatus(Call, Statused, [Call]() { PfStartJoin(Call); });
}
} // namespace McpPreflight

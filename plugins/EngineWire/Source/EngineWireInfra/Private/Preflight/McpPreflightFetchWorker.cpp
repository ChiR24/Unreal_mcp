// Copyright (c) 2025 EngineWire Contributors
//
// Head revisions read on worker threads (McpPreflightFetchWorker.h). Every batch started is kept until it is finished,
// so the editor's quit can stop it before the source control modules shut down: it waits for each batch, and lets go
// of one still inside a provider's fetch after a few seconds.

#include "Preflight/McpPreflightFetchWorker.h"
#include "Preflight/McpPreflight.h"

#include "Async/Async.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ISourceControlRevision.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/Timespan.h"

namespace McpPreflight
{
namespace
{
// The batches started and not yet seen finished. Game thread.
TArray<TSharedRef<FHeadBatch>>& PfBatchesRunning()
{
	static TArray<TSharedRef<FHeadBatch>> Running;
	return Running;
}

// How long the editor's quit waits for a provider's fetch in flight. Its window is gone by then (Slate shuts down
// first), and a fetch from a server that stopped answering would hold the process for as long as the connection lives.
constexpr double PfQuitWaitSeconds = 5.0;

void PfEndBatchesAtExit()
{
	EndHeadBatches(TArray<TSharedRef<FHeadBatch>>(PfBatchesRunning()), PfQuitWaitSeconds);
}

// A provider's revision fetched to a temporary file and its references read. Worker thread.
bool PfProviderHead(FHeadBatch& Batch, const FHeadJob& Job, const FString& Folder, TArray<FString>& OutDeps, FString& OutWhy)
{
	FString Fetched = FPaths::CreateTempFilename(*Folder, TEXT("Head"), *FPaths::GetExtension(Job.File, true));
	Batch.Fetching(true);
	const bool bFetched = Job.Revision->Get(Fetched, Job.Concurrency);
	Batch.Fetching(false);
	bool bRead = false;
	if (!bFetched || !FPaths::FileExists(Fetched))
	{
		OutWhy = FString::Printf(TEXT("revision %s could not be fetched"), *Job.Revision->GetRevision());
	}
	else
	{
		bRead = PackageReferences(Fetched, OutDeps, OutWhy);
	}
	IFileManager::Get().Delete(*Fetched, false, true, true);
	return bRead;
}

// The batch's heads, one after another, until the deadline, the stop or the editor's quit. Worker thread.
void PfReadBatch(FHeadBatch& Batch, const TArray<FHeadJob>& Jobs, double Deadline, const FString& Folder)
{
	const FString Svn = Jobs.ContainsByPredicate([](const FHeadJob& Job) { return !Job.Revision.IsValid(); }) ? SvnCommandLine() : FString();
	for (const FHeadJob& Job : Jobs)
	{
		const double Left = Deadline - FPlatformTime::Seconds();
		if (Left <= 0.0 || Batch.bStop.load() || IsEngineExitRequested())
		{
			break;
		}
		FHeadRead Head;
		Head.Index = Job.Index;
		Head.bRead = Job.Revision.IsValid() ? PfProviderHead(Batch, Job, Folder, Head.Deps, Head.Why)
											: SvnHeadReferences(Svn, Job.File, Folder, Left, Head.Deps, Head.Why);
		Head.Deps.Remove(Job.Package);
		FScopeLock Guard(&Batch.Lock);
		Batch.Done.Add(MoveTemp(Head));
	}
	Batch.bFinished = true;
}
} // namespace

TArray<FHeadRead> FHeadBatch::Take()
{
	FScopeLock Guard(&Lock);
	TArray<FHeadRead> Out = MoveTemp(Done);
	Done.Reset();
	return Out;
}

bool FHeadBatch::LetGo()
{
	FScopeLock Guard(&Lock);
	bLetGo = bLetGo || bInFetch;
	return bLetGo;
}

void FHeadBatch::Fetching(bool bInside)
{
	{
		FScopeLock Guard(&Lock);
		bInFetch = bInside;
		if (!bLetGo)
		{
			return;
		}
	}
	// the quit went on without this fetch: the modules, the task graph and the files it would touch next may be gone,
	// so the thread holds no lock and does nothing more (the process ends it), as the engine parks a thread on a crash
	FPlatformProcess::SleepInfinite();
}

TSharedRef<FHeadBatch> StartHeadBatch(TArray<FHeadJob> Jobs, double Deadline, const FString& Folder)
{
	static bool bHooked = false;
	if (!bHooked)
	{
		bHooked = true;
		FCoreDelegates::OnPreExit.AddStatic(&PfEndBatchesAtExit);
	}
	PfBatchesRunning().RemoveAll([](const TSharedRef<FHeadBatch>& Each) { return Each->bFinished.load(); });
	const TSharedRef<FHeadBatch> Batch = MakeShared<FHeadBatch>();
	// a thread of its own: one download can take long, and a task-graph worker held that long is one the editor lacks
	Batch->Worker = Async(EAsyncExecution::Thread, [Batch, Jobs = MoveTemp(Jobs), Deadline, Folder]() { PfReadBatch(*Batch, Jobs, Deadline, Folder); });
	PfBatchesRunning().Add(Batch);
	return Batch;
}

void EndHeadBatches(const TArray<TSharedRef<FHeadBatch>>& Batches, double LetGoAfter)
{
	for (const TSharedRef<FHeadBatch>& Batch : Batches)
	{
		Batch->bStop = true;
	}
	// each stops before its next head. One inside a provider's fetch past LetGoAfter is let go of; any other is waited
	// for: an svn export ends as the editor quits (McpLocks::RunWithTimeLimit), a fetched file is read off disk
	const double LetGoAt = FPlatformTime::Seconds() + LetGoAfter;
	for (const TSharedRef<FHeadBatch>& Batch : Batches)
	{
		while (!Batch->Worker.WaitFor(FTimespan::FromMilliseconds(20.0)))
		{
			if (FPlatformTime::Seconds() >= LetGoAt && Batch->LetGo())
			{
				break;
			}
		}
	}
	// finished or let go of: none is waited for again
	PfBatchesRunning().RemoveAll([&Batches](const TSharedRef<FHeadBatch>& Each) { return Batches.Contains(Each); });
}
} // namespace McpPreflight

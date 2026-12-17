// Copyright (c) 2025 EngineWire Contributors
//
// Head revisions read on worker threads (McpPreflightFetchWorker.h). Every batch started is kept until it is finished,
// so the editor's quit can stop it and wait for the head it is reading before the source control modules shut down.

#include "Preflight/McpPreflightFetchWorker.h"
#include "Preflight/McpPreflight.h"

#include "Async/Async.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ISourceControlRevision.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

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

// As the editor quits (FCoreDelegates::OnPreExit, before the modules shut down): each batch stops before its next
// head, and the one it is reading is waited for. A provider's fetch cannot be cut short and still reads its provider
// when it ends; an svn export ends at once (McpLocks::RunWithTimeLimit ends its process when the editor quits).
void PfEndBatchesAtExit()
{
	for (const TSharedRef<FHeadBatch>& Batch : PfBatchesRunning())
	{
		Batch->bStop = true;
	}
	for (const TSharedRef<FHeadBatch>& Batch : PfBatchesRunning())
	{
		Batch->Worker.Wait();
	}
	PfBatchesRunning().Reset();
}

// A provider's revision fetched to a temporary file and its references read. Worker thread.
bool PfProviderHead(const ISourceControlRevision& Head, const FString& File, const FString& Folder, TArray<FString>& OutDeps, FString& OutWhy)
{
	FString Fetched = FPaths::CreateTempFilename(*Folder, TEXT("Head"), *FPaths::GetExtension(File, true));
	bool bRead = false;
	if (!Head.Get(Fetched, EConcurrency::Asynchronous) || !FPaths::FileExists(Fetched))
	{
		OutWhy = FString::Printf(TEXT("revision %s could not be fetched"), *Head.GetRevision());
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
		Head.bRead = Job.Revision.IsValid() ? PfProviderHead(*Job.Revision, Job.File, Folder, Head.Deps, Head.Why)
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
} // namespace McpPreflight

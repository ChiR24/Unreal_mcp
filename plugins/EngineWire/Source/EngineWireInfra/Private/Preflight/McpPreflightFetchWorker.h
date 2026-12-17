// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "HAL/CriticalSection.h"
#include "ISourceControlProvider.h"

#include <atomic>

class ISourceControlRevision;

// The downloads of a preflight's head revisions (McpPreflight.h), off the game thread. A batch of heads is read on a
// worker thread of its own, one after another, until the call's deadline, its stop, or the editor's quit; the game
// thread takes what is read on its ticks. A provider's revision is fetched as its provider takes a fetch off the game
// thread (TraitsOf): EConcurrency::Asynchronous, so Perforce opens a connection of its own instead of sharing the
// editor's, but Synchronous on Git, which fetches the same way at either and warns at any other. A Subversion head (no
// revision) is exported at HEAD by the svn command line. As the editor quits, before the source control modules go,
// every batch stops before its next head and is waited for, a few seconds at most: an svn export is ended at once, and
// a provider's fetch, which nothing can cut short, is let go of when it is still running then. Its worker does nothing
// more once the fetch returns (it sleeps until the process ends), so it never runs on what the quit has freed by then.
namespace McpPreflight
{
/** One head to read: its package's index in FRead::Packages, its file, the provider's revision (null: svn) and how it
 *  is fetched off the game thread. */
struct FHeadJob
{
	int32 Index = INDEX_NONE;
	FString File, Package;
	TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> Revision;
	EConcurrency::Type Concurrency = EConcurrency::Asynchronous;
};

/** One head read, or not: its references (its own package left out), or why not (empty: the time ran out first). */
struct FHeadRead
{
	int32 Index = INDEX_NONE;
	bool bRead = false;
	TArray<FString> Deps;
	FString Why;
};

/** One worker's batch. bStop, Take and LetGo are the game thread's; bFinished is set by the worker once it has stopped,
 *  and Fetching by the worker around each provider's fetch. */
struct FHeadBatch
{
	std::atomic<bool> bStop{false};
	std::atomic<bool> bFinished{false};

	/** The heads read since the last Take. */
	TArray<FHeadRead> Take();

	/** As the editor quits: lets go of the worker if it is inside a provider's fetch, or was let go of already (true).
	 *  Otherwise (false) it is between heads or reading a file of its own, and stops soon. */
	bool LetGo();

	/** The worker entering (true) or leaving a provider's fetch. Leaving one it was let go of in, it sleeps until the
	 *  process ends: never returns. */
	void Fetching(bool bInside);

	FCriticalSection Lock;
	TArray<FHeadRead> Done;
	bool bInFetch = false, bLetGo = false; // under Lock
	TFuture<void> Worker;
};

/** Starts a worker that reads Jobs in order into temporary files in Folder (each deleted once read), until Deadline
 *  (FPlatformTime::Seconds()). Game thread. */
TSharedRef<FHeadBatch> StartHeadBatch(TArray<FHeadJob> Jobs, double Deadline, const FString& Folder);

/** Stops Batches before their next head and waits for each; one still inside a provider's fetch after LetGoAfter
 *  seconds is let go of. Game thread: the editor's quit calls it with every batch running (FCoreDelegates::OnPreExit). */
void EndHeadBatches(const TArray<TSharedRef<FHeadBatch>>& Batches, double LetGoAfter);
} // namespace McpPreflight

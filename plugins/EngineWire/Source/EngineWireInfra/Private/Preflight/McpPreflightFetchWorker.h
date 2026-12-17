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
// every batch stops and the head each is reading is waited for: a provider's fetch cannot be cut short and reads its
// provider, and an svn export is ended at once.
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

/** One worker's batch. bStop and Take are the game thread's; bFinished is set by the worker once it has stopped. */
struct FHeadBatch
{
	std::atomic<bool> bStop{false};
	std::atomic<bool> bFinished{false};

	/** The heads read since the last Take. */
	TArray<FHeadRead> Take();

	FCriticalSection Lock;
	TArray<FHeadRead> Done;
	TFuture<void> Worker;
};

/** Starts a worker that reads Jobs in order into temporary files in Folder (each deleted once read), until Deadline
 *  (FPlatformTime::Seconds()). Game thread. */
TSharedRef<FHeadBatch> StartHeadBatch(TArray<FHeadJob> Jobs, double Deadline, const FString& Folder);
} // namespace McpPreflight

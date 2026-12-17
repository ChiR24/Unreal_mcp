// Copyright (c) 2025 EngineWire Contributors
//
// The head revisions a preflight call needs (McpPreflight.h), fetched under one deadline and a cap without holding the
// game thread. Subversion's files behind the server are exported at HEAD by the svn command line on a worker thread,
// one after another, each process ended at the deadline (the provider reads a working copy file's history only up to
// its own revision). Every other head comes through the provider: its history is updated asynchronously a batch of
// files at a time, and its revision fetch (synchronous in every engine provider) runs one per editor tick, so the
// editor keeps drawing between them. At the deadline the call answers with what it has: a head not fetched by then is
// unread, and the verdict is then not clean.

#include "Preflight/McpPreflight.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlRevision.h"
#include "ISourceControlState.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "SourceControlOperations.h"

#include <atomic>

namespace McpPreflight
{
namespace
{
// The files whose history one asynchronous update asks for: past the deadline, at most one batch is still running.
constexpr int32 PfFetchBatch = 16;

struct FPfFetched
{
	int32 Index = INDEX_NONE;
	bool bRead = false;
	TArray<FString> Deps;
	FString Why;
};

// What the svn worker has read so far, taken by the game thread under the lock.
struct FPfExports
{
	FCriticalSection Lock;
	TArray<FPfFetched> Done;
	std::atomic<bool> bFinished{false};
};

struct FPfSvnJob
{
	int32 Index = INDEX_NONE;
	FString File, Package;
};

struct FPfFetch
{
	explicit FPfFetch(const TSharedRef<FCall>& InCall) : Call(InCall) {}
	TSharedRef<FCall> Call;
	FString Folder;
	TArray<int32> Through; // fetched through the provider, in order
	int32 Next = 0, BatchEnd = 0;
	bool bHistoryPending = false;
	TSharedPtr<FUpdateStatus, ESPMode::ThreadSafe> History;
	TSharedPtr<FPfExports> Exports; // null: nothing for svn
};

// The svn worker's heads into the packages.
void PfFetchDrain(FPfFetch& Fetch)
{
	if (!Fetch.Exports.IsValid())
	{
		return;
	}
	TArray<FPfFetched> Done;
	{
		FScopeLock Guard(&Fetch.Exports->Lock);
		Done = MoveTemp(Fetch.Exports->Done);
		Fetch.Exports->Done.Reset();
	}
	for (FPfFetched& Each : Done)
	{
		FPackage& P = Fetch.Call->Read.Packages[Each.Index];
		P.bHeadRead = Each.bRead, P.HeadDeps = MoveTemp(Each.Deps), P.HeadWhy = Each.Why;
	}
}

// One head through the provider: its newest history entry fetched to a temporary file and read. Game thread.
void PfFetchOne(FPfFetch& Fetch, int32 Index)
{
	FPackage& P = Fetch.Call->Read.Packages[Index];
	const FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider().GetState(P.File.File, EStateCacheUsage::Use);
	const TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> Head = State.IsValid() && State->GetHistorySize() > 0 ? State->GetHistoryItem(0) : nullptr;
	if (!Head.IsValid())
	{
		P.HeadWhy = TEXT("the provider gave no history for it");
		return;
	}
	FString Fetched = FPaths::CreateTempFilename(*Fetch.Folder, TEXT("Head"), *FPaths::GetExtension(P.File.File, true));
	if (!Head->Get(Fetched) || !FPaths::FileExists(Fetched))
	{
		P.HeadWhy = FString::Printf(TEXT("revision %s could not be fetched"), *Head->GetRevision());
	}
	else
	{
		P.bHeadRead = PackageReferences(Fetched, P.HeadDeps, P.HeadWhy);
		P.HeadDeps.Remove(P.Package);
	}
	IFileManager::Get().Delete(*Fetched, false, true, true);
}

// The provider's next step: one revision fetch of the batch whose history is in, or the next batch's history asked for.
void PfFetchStep(const TSharedRef<FPfFetch>& Fetch)
{
	if (Fetch->bHistoryPending)
	{
		return;
	}
	if (Fetch->Next < Fetch->BatchEnd)
	{
		PfFetchOne(*Fetch, Fetch->Through[Fetch->Next++]);
		return;
	}
	if (Fetch->Next >= Fetch->Through.Num())
	{
		return;
	}
	Fetch->BatchEnd = FMath::Min(Fetch->Next + PfFetchBatch, Fetch->Through.Num());
	TArray<FString> Files;
	for (int32 K = Fetch->Next; K < Fetch->BatchEnd; ++K)
	{
		Files.Add(Fetch->Call->Read.Packages[Fetch->Through[K]].File.File);
	}
	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> Update = ISourceControlOperation::Create<FUpdateStatus>();
	Update->SetUpdateHistory(true);
	Fetch->History = Update;
	Fetch->bHistoryPending = true;
	// a provider that refuses at once answers Failed (having called back or not): each fetch then finds no history
	if (ISourceControlModule::Get().GetProvider().Execute(Update, Files, EConcurrency::Asynchronous,
			FSourceControlOperationComplete::CreateLambda([Fetch](const FSourceControlOperationRef&, ECommandResult::Type) { Fetch->bHistoryPending = false; }))
		== ECommandResult::Failed)
	{
		Fetch->bHistoryPending = false;
	}
}

// One editor tick of the fetch: false once the call is answered (the ticker lets go of it).
bool PfFetchTick(const TSharedRef<FPfFetch>& Fetch)
{
	FCall& Call = *Fetch->Call;
	if (Call.bDone)
	{
		return false;
	}
	PfFetchDrain(*Fetch);
	const bool bTimeUp = FPlatformTime::Seconds() >= Call.Start + Call.Budget;
	if (!bTimeUp)
	{
		PfFetchStep(Fetch);
	}
	const bool bSvnDone = !Fetch->Exports.IsValid() || Fetch->Exports->bFinished.load();
	const bool bProviderDone = !Fetch->bHistoryPending && Fetch->Next >= Fetch->Through.Num();
	if (!bTimeUp && !(bSvnDone && bProviderDone))
	{
		return true;
	}
	PfFetchDrain(*Fetch);
	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	if (Fetch->bHistoryPending && Fetch->History.IsValid() && Provider.CanCancelOperation(Fetch->History.ToSharedRef()))
	{
		Provider.CancelOperation(Fetch->History.ToSharedRef());
	}
	MarkUnfetched(Call.Read, FString::Printf(TEXT("not fetched within budget (budgetSeconds %g)"), Call.Budget));
	Answer(Fetch->Call);
	return false;
}
} // namespace

TArray<int32> HeadsToFetch(FRead& Read, int32 Cap)
{
	TArray<int32> Order;
	// with nothing to submit the head after is the head before: nothing can break, and no head is needed
	if (!Read.Packages.ContainsByPredicate([](const FPackage& P) { return !P.Op.IsEmpty(); }))
	{
		return Order;
	}
	// the change's own files first (whether a reference it makes is new), then the others' (what a delete breaks)
	for (const bool bInChange : {true, false})
	{
		for (int32 Index = 0; Index < Read.Packages.Num(); ++Index)
		{
			if (Read.Packages[Index].NeedsHead() && Read.Packages[Index].Op.IsEmpty() != bInChange)
			{
				Order.Add(Index);
			}
		}
	}
	for (int32 K = FMath::Max(Cap, 0); K < Order.Num(); ++K)
	{
		Read.Packages[Order[K]].HeadWhy = FString::Printf(TEXT("past the %d head revisions one call fetches"), Cap);
	}
	Order.SetNum(FMath::Clamp(Cap, 0, Order.Num()));
	return Order;
}

void MarkUnfetched(FRead& Read, const FString& Why)
{
	for (FPackage& P : Read.Packages)
	{
		if (P.NeedsHead() && !P.bHeadRead && P.HeadWhy.IsEmpty())
		{
			P.HeadWhy = Why;
		}
	}
}

void FetchHeads(const TSharedRef<FCall>& Call)
{
	const TSharedRef<FPfFetch> Fetch = MakeShared<FPfFetch>(Call);
	Fetch->Folder = HeadsFolder();
	TArray<FPfSvnJob> Jobs;
	for (const int32 Index : HeadsToFetch(Call->Read, MaxHeads))
	{
		const FPackage& P = Call->Read.Packages[Index];
		if (Call->Read.Provider == TEXT("Subversion") && !P.File.State.bCurrent)
		{
			Jobs.Add({Index, P.File.File, P.Package});
		}
		else
		{
			Fetch->Through.Add(Index);
		}
	}
	if (!Jobs.IsEmpty())
	{
		const TSharedRef<FPfExports> Out = MakeShared<FPfExports>();
		Fetch->Exports = Out;
		const double Deadline = Call->Start + Call->Budget;
		const FString Folder = Fetch->Folder;
		Async(EAsyncExecution::Thread, [Jobs = MoveTemp(Jobs), Out, Deadline, Folder]() {
			const FString Svn = SvnCommandLine();
			for (const FPfSvnJob& Job : Jobs)
			{
				const double Left = Deadline - FPlatformTime::Seconds();
				if (Left <= 0.0)
				{
					break;
				}
				FPfFetched Head;
				Head.Index = Job.Index;
				Head.bRead = SvnHeadReferences(Svn, Job.File, Folder, Left, Head.Deps, Head.Why);
				Head.Deps.Remove(Job.Package);
				FScopeLock Guard(&Out->Lock);
				Out->Done.Add(MoveTemp(Head));
			}
			Out->bFinished = true;
		});
	}
	// the first step at once (a call with nothing to fetch, or no time left, answers now); the rest one per editor tick
	if (PfFetchTick(Fetch))
	{
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Fetch](float) { return PfFetchTick(Fetch); }), 0.0f);
	}
}
} // namespace McpPreflight

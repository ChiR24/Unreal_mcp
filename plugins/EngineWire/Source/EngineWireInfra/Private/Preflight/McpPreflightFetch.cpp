// Copyright (c) 2025 EngineWire Contributors
//
// The head revisions a preflight call needs (McpPreflight.h), fetched under one deadline and a cap without holding the
// game thread. The game thread plans and asks; every download runs on a worker thread (McpPreflightFetchWorker.cpp).
// Subversion's heads are exported at HEAD by the svn command line, all in one batch (the provider reads a working copy
// file's history only up to its own revision). Every other head comes through the provider: its history is updated
// asynchronously a batch of files at a time, the newest revision of each is taken from it here, and the batch's
// revisions are then fetched on a worker, one after another, before the next batch's history is asked for. At the
// deadline the call answers with what it has: a head not read by then is unread.

#include "Preflight/McpPreflight.h"
#include "Preflight/McpPreflightFetchWorker.h"

#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlRevision.h"
#include "ISourceControlState.h"
#include "SourceControlOperations.h"

namespace McpPreflight
{
namespace
{
// The files whose history one asynchronous update asks for, and whose revisions one worker then fetches: past the
// deadline, at most one batch's history update is still running.
constexpr int32 PfFetchBatch = 16;

struct FPfFetch
{
	explicit FPfFetch(const TSharedRef<FCall>& InCall) : Call(InCall) {}
	TSharedRef<FCall> Call;
	FString Folder;
	TArray<int32> Through;  // fetched through the provider, in order
	int32 Asked = 0;        // of Through, those whose history was asked for
	TArray<int32> Ready;    // their history is in; not handed to a worker yet
	bool bHistoryPending = false;
	TSharedPtr<FUpdateStatus, ESPMode::ThreadSafe> History;
	TArray<TSharedRef<FHeadBatch>> Batches; // every worker started for the call
};

bool PfBusy(const FPfFetch& Fetch)
{
	return Fetch.Batches.ContainsByPredicate([](const TSharedRef<FHeadBatch>& Batch) { return !Batch->bFinished.load(); });
}

// What the workers have read so far into the packages.
void PfFetchDrain(FPfFetch& Fetch)
{
	for (const TSharedRef<FHeadBatch>& Batch : Fetch.Batches)
	{
		for (FHeadRead& Each : Batch->Take())
		{
			FPackage& P = Fetch.Call->Read.Packages[Each.Index];
			P.bHeadRead = Each.bRead, P.HeadDeps = MoveTemp(Each.Deps), P.HeadWhy = Each.Why;
		}
	}
}

// The batch whose history is in handed to a worker: each file's newest revision, read off the provider's cache here.
void PfFetchReady(FPfFetch& Fetch)
{
	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	const EConcurrency::Type Concurrency = TraitsOf(Fetch.Call->Read.Provider).FetchConcurrency;
	TArray<FHeadJob> Jobs;
	for (const int32 Index : Fetch.Ready)
	{
		FPackage& P = Fetch.Call->Read.Packages[Index];
		const FSourceControlStatePtr State = Provider.GetState(P.File.File, EStateCacheUsage::Use);
		TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> Head = State.IsValid() && State->GetHistorySize() > 0 ? State->GetHistoryItem(0) : nullptr;
		if (!Head.IsValid())
		{
			P.HeadWhy = TEXT("the provider gave no history for it");
			continue;
		}
		Jobs.Add({Index, P.File.File, P.Package, MoveTemp(Head), Concurrency});
	}
	Fetch.Ready.Reset();
	if (!Jobs.IsEmpty())
	{
		Fetch.Batches.Add(StartHeadBatch(MoveTemp(Jobs), Fetch.Call->Start + Fetch.Call->Budget, Fetch.Folder));
	}
}

// The provider's next step: the batch whose history is in handed to a worker, or, once the worker is done, the next
// batch's history asked for.
void PfFetchStep(const TSharedRef<FPfFetch>& Fetch)
{
	if (Fetch->bHistoryPending || PfBusy(*Fetch))
	{
		return;
	}
	if (!Fetch->Ready.IsEmpty())
	{
		PfFetchReady(*Fetch);
		return;
	}
	if (Fetch->Asked >= Fetch->Through.Num())
	{
		return;
	}
	const int32 End = FMath::Min(Fetch->Asked + PfFetchBatch, Fetch->Through.Num());
	const TArray<int32> Batch(Fetch->Through.GetData() + Fetch->Asked, End - Fetch->Asked);
	Fetch->Asked = End;
	TArray<FString> Files;
	for (const int32 Index : Batch)
	{
		Files.Add(Fetch->Call->Read.Packages[Index].File.File);
	}
	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> Update = ISourceControlOperation::Create<FUpdateStatus>();
	Update->SetUpdateHistory(true);
	Fetch->History = Update;
	Fetch->bHistoryPending = true;
	// once, whichever comes first: the provider's completion, or its refusal at once (each fetch then finds no history)
	auto Back = [Fetch, Batch]() {
		if (Fetch->bHistoryPending)
		{
			Fetch->bHistoryPending = false;
			Fetch->Ready.Append(Batch);
		}
	};
	if (ISourceControlModule::Get().GetProvider().Execute(Update, Files, EConcurrency::Asynchronous,
			FSourceControlOperationComplete::CreateLambda([Back](const FSourceControlOperationRef&, ECommandResult::Type) { Back(); }))
		== ECommandResult::Failed)
	{
		Back();
	}
}

bool PfFetchDone(const FPfFetch& Fetch)
{
	return !Fetch.bHistoryPending && Fetch.Ready.IsEmpty() && Fetch.Asked >= Fetch.Through.Num() && !PfBusy(Fetch);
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
	if (!bTimeUp && !PfFetchDone(*Fetch))
	{
		return true;
	}
	PfFetchDrain(*Fetch);
	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	if (Fetch->bHistoryPending && Fetch->History.IsValid() && Provider.CanCancelOperation(Fetch->History.ToSharedRef()))
	{
		Provider.CancelOperation(Fetch->History.ToSharedRef());
	}
	// a worker still reading a head stops before its next one; what it reads now is not waited for
	for (const TSharedRef<FHeadBatch>& Batch : Fetch->Batches)
	{
		Batch->bStop = true;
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
	// first the heads that can change the verdict (submit.dl). While the change deletes a package, the head of a file
	// outside it may still refer to that package, and only reading it tells (deleted_while_referenced); the change's
	// own heads can only show a break the server already has. Without a delete the change's own come first, and the
	// others' only fill the blast radius.
	const bool bDeletes = Read.Packages.ContainsByPredicate([](const FPackage& P) { return P.Op == TEXT("delete"); });
	for (const bool bInChange : {!bDeletes, bDeletes})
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
	TArray<FHeadJob> Svn;
	for (const int32 Index : HeadsToFetch(Call->Read, MaxHeads))
	{
		const FPackage& P = Call->Read.Packages[Index];
		if (Call->Read.Provider == TEXT("Subversion"))
		{
			Svn.Add({Index, P.File.File, P.Package, nullptr});
		}
		else
		{
			Fetch->Through.Add(Index);
		}
	}
	if (!Svn.IsEmpty() && Call->Budget > 0.0)
	{
		Fetch->Batches.Add(StartHeadBatch(MoveTemp(Svn), Call->Start + Call->Budget, Fetch->Folder));
	}
	// the first step at once (a call with nothing to fetch, or no time left, answers now); the rest on editor ticks
	if (PfFetchTick(Fetch))
	{
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Fetch](float) { return PfFetchTick(Fetch); }), 0.0f);
	}
}
} // namespace McpPreflight

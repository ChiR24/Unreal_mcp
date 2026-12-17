// Live state revisions per reach: a caller held to content paths reads, and pins its calls against, counters that
// move only for changes inside its paths (FMcpLiveStateRevisions::AdvanceWithin), never for another team's edits.

#include "Foundation/McpLiveStateRevisions.h"

#include "Async/Async.h"
#include "Foundation/McpCapabilityPrincipal.h"


FMcpLiveStateRevisions::FReach& FMcpLiveStateRevisions::ReachFor(const TArray<FString>& Prefixes)
{
	const FString Key = McpCapabilityPrincipal::PrefixSetKey(Prefixes);
	if (FReach* Found = Reaches.Find(Key))
	{
		return *Found;
	}
	FReach& Made = Reaches.Add(Key);
	Made.Prefixes = Prefixes;
	// Its share of the selection as it stands now, so the first change after is judged against it: here on the game
	// thread, else on the game thread's next turn (a selection change before then moves nothing for it).
	if (SelectionPrinter && IsInGameThread())
	{
		Made.SelectionPrint = SelectionPrinter(Made.Prefixes);
		Made.bPrinted = true;
	}
	else if (SelectionPrinter)
	{
		AsyncTask(ENamedThreads::GameThread, []() { FMcpLiveStateRevisions::Get().PrintNewReaches(); });
	}
	return Made;
}

void FMcpLiveStateRevisions::PrintNewReaches()
{
	FScopeLock Lock(&Mutex);
	for (TPair<FString, FReach>& Each : Reaches)
	{
		if (!Each.Value.bPrinted && SelectionPrinter)
		{
			Each.Value.SelectionPrint = SelectionPrinter(Each.Value.Prefixes);
			Each.Value.bPrinted = true;
		}
	}
}

void FMcpLiveStateRevisions::Advance(EMcpStateKind Kind)
{
	AdvanceWithin(Kind, [](const TArray<FString>&) { return true; });
}

void FMcpLiveStateRevisions::AdvanceWithin(EMcpStateKind Kind, TFunctionRef<bool(const TArray<FString>& Prefixes)> Sees)
{
	FScopeLock Lock(&Mutex);
	++Revisions.FindOrAdd(Kind, McpInitialStateRevision);
	for (TPair<FString, FReach>& Each : Reaches)
	{
		if (Sees(Each.Value.Prefixes))
		{
			++Each.Value.Revisions.FindOrAdd(Kind, McpInitialStateRevision);
		}
	}
}

void FMcpLiveStateRevisions::AdvanceSelection(TFunctionRef<uint32(const TArray<FString>& Prefixes)> Print)
{
	FScopeLock Lock(&Mutex);
	++Revisions.FindOrAdd(EMcpStateKind::Selection, McpInitialStateRevision);
	for (TPair<FString, FReach>& Each : Reaches)
	{
		FReach& Reach = Each.Value;
		const uint32 Now = Print(Reach.Prefixes);
		// A reach not yet read has nothing to compare with: it is read now, and moves from the next change on.
		if (Reach.bPrinted && Now != Reach.SelectionPrint)
		{
			++Reach.Revisions.FindOrAdd(EMcpStateKind::Selection, McpInitialStateRevision);
		}
		Reach.SelectionPrint = Now;
		Reach.bPrinted = true;
	}
}

void FMcpLiveStateRevisions::SetSelectionPrinter(TFunction<uint32(const TArray<FString>& Prefixes)> Printer)
{
	FScopeLock Lock(&Mutex);
	SelectionPrinter = MoveTemp(Printer);
}

FMcpLiveStateRevisionSnapshot FMcpLiveStateRevisions::SnapshotFor(const TArray<FString>& Prefixes)
{
	FScopeLock Lock(&Mutex);
	return SnapshotOf(Prefixes.Num() > 0 ? ReachFor(Prefixes).Revisions : Revisions);
}

bool FMcpLiveStateRevisions::CheckPreconditionsFor(
	const TArray<FString>& Prefixes,
	const TMap<EMcpStateKind, int64>& Expected,
	EMcpStateKind& OutKind,
	int64& OutExpected,
	int64& OutCurrent)
{
	FScopeLock Lock(&Mutex);
	return FirstStale(Prefixes.Num() > 0 ? ReachFor(Prefixes).Revisions : Revisions, Expected, OutKind, OutExpected, OutCurrent);
}

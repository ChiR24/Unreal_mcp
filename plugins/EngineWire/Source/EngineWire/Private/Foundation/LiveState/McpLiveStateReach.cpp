// Live state revisions per reach: a caller held to content paths reads, and pins its calls against, counters that
// move only for changes inside its paths (FMcpLiveStateRevisions::AdvanceWithin), never for another team's edits. Each
// reach counts from a number of its own, so a pin read under other paths (before a token's changed) matches none of it.

#include "Foundation/McpLiveStateRevisions.h"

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
	Made.SelectionShare = SelectionShareOf(Prefixes);
	// Starts lie 65,536 apart and above any count of the whole editor's; a JSON number holds them exactly.
	const int64 Start = (static_cast<int64>(GetTypeHash(FGuid::NewGuid())) + 0x10000) << 16;
	for (const EMcpStateKind Kind : {EMcpStateKind::Selection, EMcpStateKind::Level, EMcpStateKind::AssetRegistry, EMcpStateKind::Package})
	{
		Made.Revisions.Add(Kind, Start);
	}
	return Made;
}

uint32 FMcpLiveStateRevisions::SelectionShareOf(const TArray<FString>& Prefixes) const
{
	// A sum, so the order the map gives its packages in does not matter.
	uint32 Share = 0;
	for (const TPair<FString, uint32>& Each : Selection)
	{
		if (McpCapabilityPrincipal::PathWithinAny(Prefixes, Each.Key))
		{
			Share += HashCombine(GetTypeHash(Each.Key), Each.Value);
		}
	}
	return Share;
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
			++Each.Value.Revisions[Kind];
		}
	}
}

void FMcpLiveStateRevisions::AdvanceSelection(FMcpSelectedPackages Selected)
{
	FScopeLock Lock(&Mutex);
	Selection = MoveTemp(Selected);
	++Revisions.FindOrAdd(EMcpStateKind::Selection, McpInitialStateRevision);
	for (TPair<FString, FReach>& Each : Reaches)
	{
		FReach& Reach = Each.Value;
		const uint32 Share = SelectionShareOf(Reach.Prefixes);
		if (Share != Reach.SelectionShare)
		{
			++Reach.Revisions[EMcpStateKind::Selection];
			Reach.SelectionShare = Share;
		}
	}
}

void FMcpLiveStateRevisions::SetSelection(FMcpSelectedPackages Selected)
{
	FScopeLock Lock(&Mutex);
	Selection = MoveTemp(Selected);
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

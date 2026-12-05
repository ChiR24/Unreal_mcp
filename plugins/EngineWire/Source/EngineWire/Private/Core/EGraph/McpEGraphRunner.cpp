// Copyright (c) 2025 EngineWire Contributors
//
// The equality-saturation runner (Public/McpEGraph.h): read every rule's matches, then apply them, then rebuild,
// with egg's backoff scheduler, until saturated or out of iterations, nodes or time.

#include "McpEGraph.h"

#include "HAL/PlatformTime.h"

// -------------------------------------------------------------------------------------------------------------- runner

FString FMcpRunReport::StopText() const
{
	switch (Stop)
	{
	case EMcpStopReason::Saturated: return TEXT("saturated");
	case EMcpStopReason::IterationLimit: return TEXT("iteration_limit");
	case EMcpStopReason::NodeLimit: return TEXT("node_limit");
	case EMcpStopReason::TimeLimit: return TEXT("time_limit");
	}
	return TEXT("unknown");
}

FMcpRunReport McpRunEqualitySaturation(FMcpEGraph& Graph, TConstArrayView<FMcpRewrite> Rules, const FMcpRunnerLimits& Limits)
{
	struct FRuleStats
	{
		int32 BannedUntil = 0;
		int32 TimesBanned = 0;
	};
	FMcpRunReport Report;
	const double Began = FPlatformTime::Seconds();
	TArray<FRuleStats> Stats;
	Stats.SetNum(Rules.Num());
	Graph.Rebuild();
	for (int32 Iteration = 0;; ++Iteration)
	{
		if (Iteration >= Limits.MaxIterations)
		{
			Report.Stop = EMcpStopReason::IterationLimit;
			break;
		}
		if (Graph.NumNodes() > Limits.MaxNodes)
		{
			Report.Stop = EMcpStopReason::NodeLimit;
			break;
		}
		if (FPlatformTime::Seconds() - Began > Limits.MaxSeconds)
		{
			Report.Stop = EMcpStopReason::TimeLimit;
			break;
		}
		Report.Iterations = Iteration + 1;

		// Read phase: every rule's matches against the same graph.
		double Mark = FPlatformTime::Seconds();
		TArray<TArray<FMcpMatch>> AllMatches;
		AllMatches.SetNum(Rules.Num());
		for (int32 Index = 0; Index < Rules.Num(); ++Index)
		{
			FRuleStats& Rule = Stats[Index];
			if (Limits.bBackoff && Iteration < Rule.BannedUntil)
			{
				continue;
			}
			const int32 Threshold = Limits.bBackoff ? Limits.MatchLimit << FMath::Min(Rule.TimesBanned, 20) : MAX_int32;
			Rules[Index].Search(Graph, AllMatches[Index], Limits.bBackoff ? Threshold + 1 : MAX_int32);
			if (Limits.bBackoff && AllMatches[Index].Num() > Threshold)
			{
				// Too many: ban it for a while and drop this round's matches (egg's BackoffScheduler).
				Rule.BannedUntil = Iteration + (Limits.BanLength << FMath::Min(Rule.TimesBanned, 20));
				++Rule.TimesBanned;
				AllMatches[Index].Reset();
			}
		}

		// Write phase.
		Report.SearchSeconds += FPlatformTime::Seconds() - Mark;
		Mark = FPlatformTime::Seconds();
		int32 Changed = 0;
		// Growth is measured across the whole write phase: an applier that adds nodes without a union changed the graph.
		const int32 NodesBefore = Graph.NumNodes();
		const int32 ClassesBefore = Graph.NumClasses();
		// Past twice the node limit no later rule applies either: the round ends, and the next one stops at the limit.
		bool bOverGrown = false;
		for (int32 Index = 0; Index < Rules.Num() && !bOverGrown; ++Index)
		{
			int32 RuleChanged = 0;
			for (const FMcpMatch& Match : AllMatches[Index])
			{
				RuleChanged += Rules[Index].Apply(Graph, Match);
				if (Graph.NumNodes() > Limits.MaxNodes * 2)
				{
					bOverGrown = true;
					break;
				}
			}
			if (RuleChanged > 0)
			{
				Report.Applied.FindOrAdd(Rules[Index].Name()) += RuleChanged;
				Changed += RuleChanged;
			}
		}
		Report.ApplySeconds += FPlatformTime::Seconds() - Mark;
		Mark = FPlatformTime::Seconds();
		Changed += Graph.Rebuild();
		Report.RebuildSeconds += FPlatformTime::Seconds() - Mark;
		const bool bGrew = Graph.NumNodes() != NodesBefore || Graph.NumClasses() != ClassesBefore;
		if (Changed == 0 && !bGrew)
		{
			// Nothing new; saturated only when no rule sat out this round. Otherwise lift the bans and go again.
			bool bAnyBanned = false;
			for (FRuleStats& Rule : Stats)
			{
				if (Rule.BannedUntil > Iteration)
				{
					bAnyBanned = true;
					Rule.BannedUntil = Iteration + 1;
				}
			}
			if (!bAnyBanned)
			{
				Report.Stop = EMcpStopReason::Saturated;
				break;
			}
		}
	}
	Report.Nodes = Graph.NumNodes();
	Report.Classes = Graph.NumClasses();
	Report.Seconds = FPlatformTime::Seconds() - Began;
	Report.Conflicts = Graph.Conflicts();
	Report.ConflictsByReason = Graph.ConflictsByReason();
	return Report;
}

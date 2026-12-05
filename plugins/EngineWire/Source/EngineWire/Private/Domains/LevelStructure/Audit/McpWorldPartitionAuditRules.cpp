// Copyright (c) 2025 EngineWire Contributors
//
// audit_world_partition (McpWorldPartitionAudit.h): the measured grids judged by rule set world_partition, and the
// findings rendered.

#include "Domains/LevelStructure/Audit/McpWorldPartitionAudit.h"

#include "Foundation/Datalog/McpRuleSets.h"

namespace McpWorldPartitionAudit
{
namespace
{
constexpr int32 MaxPromotedListed = 20;

FString Join(const TArray<FString>& Names, int32 Most)
{
    TArray<FString> Shown(Names.GetData(), FMath::Min(Names.Num(), Most));
    return FString::Join(Shown, TEXT(", ")) + (Names.Num() > Most ? FString::Printf(TEXT(" and %d more"), Names.Num() - Most) : FString());
}

// Each row of Relation whose first column is a grid: Apply(the grid's stats, the row).
template <typename F>
void PerGrid(const McpDatalog::FEngine& Rules, const TCHAR* Relation, FResult& Result, F&& Apply)
{
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, Relation))
    {
        Apply(Result.Grids[int32(Row[0].Int)], Row);
    }
}

FIssue GridIssue(const FProblem& Problem, const FResult& Result, const TArray<TArray<FString>>& Promoted, int32 Index, const FString& Kind)
{
    const FGrid& Grid = Problem.Grids[Index];
    const FGridStats& Stats = Result.Grids[Index];
    const double C = FMath::Max(Grid.CellSize, 1.0);
    const double R = FMath::Max(Grid.LoadingRange, 0.0);
    if (Kind == TEXT("cell_hotspot"))
    {
        return {Kind, Grid.Name, FString::Printf(TEXT("cell (%d, %d) holds %d actors against a mean of %.1f in the occupied cells: it streams in as one burst"),
                                                 Stats.HotCell.X, Stats.HotCell.Y, Stats.MaxCellActors, Stats.MeanCellActors)};
    }
    if (Kind == TEXT("coarse_cells"))
    {
        return {Kind, Grid.Name, FString::Printf(TEXT("cells of %.0f cm against a loading range of %.0f cm: the %lld cells loaded cover %.1f times the range's own disk"),
                                                 C, R, Stats.LoadedCells, Stats.LoadedAreaRatio)};
    }
    if (Kind == TEXT("fine_cells"))
    {
        return {Kind, Grid.Name, FString::Printf(TEXT("%lld cells of %.0f cm are inside the %.0f cm loading range at once: each is a level to stream and track"),
                                                 Stats.LoadedCells, C, R)};
    }
    if (Kind == TEXT("promoted_actors"))
    {
        return {Kind, Grid.Name, FString::Printf(TEXT("%d actor(s) are wider than a %.0f cm cell and stream with a coarser level, loaded whenever the range touches its larger cell: %s"),
                                                 Promoted[Index].Num(), C, *Join(Promoted[Index], MaxPromotedListed))};
    }
    if (Kind == TEXT("grid_without_hlod"))
    {
        return {Kind, Grid.Name, FString::Printf(TEXT("none of its %d HLOD-relevant actors has an HLOD layer, and the level has no default one: past %.0f cm everything in it vanishes"),
                                                 Stats.HlodRelevant, R), true};
    }
    if (Kind == TEXT("actors_without_hlod"))
    {
        return {Kind, Grid.Name, FString::Printf(TEXT("%d of %d HLOD-relevant actors have no HLOD layer: they vanish past %.0f cm"), Stats.WithoutHlod, Stats.HlodRelevant, R)};
    }
    return {Kind, Grid.Name, FString::Printf(TEXT("at %.0f cm/s the viewer reaches a cell %.2f s after it starts loading, under the %.2f s a cell takes%s"),
                                             Problem.Speed, Stats.SecondsToReach, Problem.StreamSeconds,
                                             Grid.bBlockOnSlowStreaming ? TEXT(" (the grid blocks on slow streaming, so the game hitches instead)") : TEXT("")), true};
}
} // namespace

FResult Audit(const FProblem& Problem, FString* OutError)
{
    using McpDatalog::FValue;
    FResult Result;
    McpDatalog::FFactSet Facts;
    Measure(Problem, Result, Facts);
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("hotspot_factor")), FValue::Float(Problem.HotspotFactor)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("hotspot_min")), FValue::Float(Problem.HotspotMin)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("max_always_loaded")), FValue::Float(Problem.MaxAlwaysLoaded)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("stream_seconds")), FValue::Float(Problem.StreamSeconds)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("hlod_actors")), FValue::Float(Problem.HlodActors)});
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("world_partition"), Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Result;
    }
    PerGrid(Rules, TEXT("actors"), Result, [](FGridStats& S, const TArray<FValue>& Row) { S.Actors = int32(Row[1].Int); });
    PerGrid(Rules, TEXT("occupied"), Result, [](FGridStats& S, const TArray<FValue>& Row) { S.OccupiedCells = int32(Row[1].Int); });
    PerGrid(Rules, TEXT("max_cell"), Result, [](FGridStats& S, const TArray<FValue>& Row) { S.MaxCellActors = int32(Row[1].Int); });
    PerGrid(Rules, TEXT("hot"), Result, [](FGridStats& S, const TArray<FValue>& Row) { S.HotCell = FIntPoint(int32(Row[1].Int), int32(Row[2].Int)); });
    PerGrid(Rules, TEXT("mean"), Result, [](FGridStats& S, const TArray<FValue>& Row) { S.MeanCellActors = Row[1].AsReal(); });
    PerGrid(Rules, TEXT("promoted"), Result, [](FGridStats& S, const TArray<FValue>& Row) { S.Promoted = int32(Row[1].Int); });
    PerGrid(Rules, TEXT("hlod_relevant"), Result, [](FGridStats& S, const TArray<FValue>& Row) { S.HlodRelevant = int32(Row[1].Int); });
    PerGrid(Rules, TEXT("without_hlod"), Result, [](FGridStats& S, const TArray<FValue>& Row) { S.WithoutHlod = int32(Row[1].Int); });
    Result.AlwaysLoaded = int32(McpRuleSets::FirstNumber(Rules, TEXT("always_loaded"), 0));

    // The promoted actors by name, in the level's order.
    TArray<TArray<FString>> Promoted;
    Promoted.SetNum(Problem.Grids.Num());
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("placed")))
    {
        if (Row[2].Int > 0)
        {
            Promoted[int32(Row[1].Int)].Add(FString::Printf(TEXT("%s (level %d)"), *Problem.Actors[int32(Row[0].Int)].Name, int32(Row[2].Int)));
        }
    }
    TMap<int32, int32> Strays;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("unknown")))
    {
        Strays.Add(int32(Row[0].Int), int32(Row[1].Int));
    }
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("issue")))
    {
        const int32 Section = int32(Row[0].Int), Index = int32(Row[1].Int);
        const FString& Kind = Row[3].Text;
        if (Section == 0)
        {
            Result.Issues.Add(GridIssue(Problem, Result, Promoted, Index, Kind));
        }
        else if (Section == 1)
        {
            const FString& Name = Problem.Actors[Index].GridName;
            Result.Issues.Add({Kind, Name, FString::Printf(TEXT("%d actor(s) name runtime grid %s, which the level does not have"), Strays.FindRef(Index), *Name), true});
        }
        else if (Section == 2)
        {
            Result.Issues.Add({Kind, TEXT("level"), TEXT("actors have HLOD layers but the level has no HLOD actors: build HLODs or distant content vanishes"), true});
        }
        else
        {
            Result.Issues.Add({Kind, TEXT("level"), FString::Printf(TEXT("%d actors are not spatially loaded: they load with the level wherever the viewer is"), Result.AlwaysLoaded)});
        }
    }
    return Result;
}
} // namespace McpWorldPartitionAudit

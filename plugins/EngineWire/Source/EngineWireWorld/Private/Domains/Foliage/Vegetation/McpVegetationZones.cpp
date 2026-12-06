// Copyright (c) 2025 EngineWire Contributors
//
// Foliage zoning (McpVegetation.h): zone cells measured on the ground the competition grows on, and audit_vegetation's
// zones rule, which judges a map handed back (as compile_vegetation returned it) on ground read again.

#include "Domains/Foliage/Vegetation/McpVegetation.h"

#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "HAL/PlatformTime.h"

namespace McpVegetation
{
void ZoneCells(const FGround& Ground, const FBox2D& Area, double CellCm, McpZones::FZoneMap& OutMap, TArray<McpZones::FZoneCell>& OutCells)
{
    OutMap.Cell = FMath::Max(CellCm, 1.0);
    OutMap.Width = FMath::Clamp(FMath::CeilToInt(Area.GetSize().X / OutMap.Cell), 1, 256);
    OutMap.Height = FMath::Clamp(FMath::CeilToInt(Area.GetSize().Y / OutMap.Cell), 1, 256);
    OutMap.Origin = Area.Min + FVector2D(0.5 * OutMap.Cell);
    OutMap.Zone.Init(INDEX_NONE, OutMap.Width * OutMap.Height);
    OutCells.Reset();
    for (int32 Y = 0; Y < OutMap.Height; ++Y)
    {
        for (int32 X = 0; X < OutMap.Width; ++X)
        {
            McpZones::FZoneCell& Cell = OutCells.AddDefaulted_GetRef();
            Cell.bGround = Ground.Sample(OutMap.Origin + FVector2D(X, Y) * OutMap.Cell, Cell.HeightCm, Cell.SlopeDeg, Cell.ClearanceCm);
        }
    }
}

bool LayZones(const FAsk& Ask, const FGround& Ground, double Deadline, McpZones::FZoneMap& OutMap)
{
    TArray<McpZones::FZoneCell> Cells;
    ZoneCells(Ground, Ask.Rules.Area, Ask.Zones.CellCm, OutMap, Cells);
    const FVector2D Origin = OutMap.Origin;
    OutMap = McpZones::Solve(Ask.Zones, Cells, OutMap.Width, OutMap.Height, Deadline);
    OutMap.Origin = Origin;
    return OutMap.bSolved;
}

TSharedPtr<FJsonObject> ZoneProofAsk(const FAsk& Ask, const McpZones::FZoneMap& Map, double GroundCellCm, const TSharedPtr<FJsonObject>& Payload,
                                     const TSharedPtr<FJsonObject>& Result)
{
    if (!Ask.bZones)
    {
        return Payload;
    }
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>(*Payload);
    Result->SetObjectField(TEXT("zoneMap"), McpZones::MapToJson(Ask.Zones, Map));
    Out->SetObjectField(TEXT("zoneMap"), Result->GetObjectField(TEXT("zoneMap")));
    Out->SetNumberField(TEXT("groundCellCm"), GroundCellCm);
    return Out;
}

bool InItsZone(const McpZones::FZoneMap& Map, uint64 Mask, const FVector2D& At)
{
    const int32 Zone = Map.At(At);
    return Zone != INDEX_NONE && (Mask == 0 || ((Mask >> Zone) & 1));
}

FZoneJudgement JudgeZones(UWorld* World, const FAsk& Ask, const TArray<FStanding>& Standing, const TSharedPtr<FJsonObject>& Payload)
{
    FZoneJudgement Out;
    const TSharedPtr<FJsonObject>* MapJson = nullptr;
    if (!Ask.bZones || !Payload->TryGetObjectField(TEXT("zoneMap"), MapJson) || !MapJson)
    {
        Out.Undecided = Ask.bZones ? 1 : 0;
        if (Ask.bZones)
        {
            Out.Violations.Add(TEXT("zones were asked without the zoneMap to judge"));
        }
        return Out;
    }
    McpZones::FZoneMap Map;
    FString Why;
    if (!McpZones::ReadMap(*MapJson, Ask.Zones, Map, Why))
    {
        Out.Undecided = 1;
        Out.Violations.Add(Why);
        return Out;
    }
    // The ground under the map, read again on the grid the growth used, and the map judged on it cell by cell.
    const FBox2D Box(Map.Origin - FVector2D(0.5 * Map.Cell), Map.Origin + FVector2D(Map.Width - 0.5, Map.Height - 0.5) * Map.Cell);
    FGround Ground;
    if (!ReadGround(World, Box, GetJsonNumberField(Payload, TEXT("groundCellCm"), 100.0), Ask.Ground, FPlatformTime::Seconds() + 8.0, Ground, Why))
    {
        Out.Undecided = 1;
        Out.Violations.Add(Why);
        return Out;
    }
    McpZones::FZoneMap Grid;
    TArray<McpZones::FZoneCell> Cells;
    ZoneCells(Ground, Box, Map.Cell, Grid, Cells);
    if (Grid.Width != Map.Width || Grid.Height != Map.Height)
    {
        Out.Undecided = 1;
        Out.Violations.Add(FString::Printf(TEXT("the zoneMap's grid is %d x %d cells, but the area at its cell size reads as %d x %d%s"), Map.Width, Map.Height,
                                           Grid.Width, Grid.Height, Grid.Width > 256 || Grid.Height > 256 ? TEXT(" (more than 256 x 256)") : TEXT(": the map was made for another area or cell size")));
        return Out;
    }
    const McpZones::FZoneIssues Issues = McpZones::Check(Ask.Zones, Map, Cells);
    const auto Centre = [&Map](int32 Cell) { return Map.Origin + FVector2D(Cell % Map.Width, Cell / Map.Width) * Map.Cell; };
    const auto ZoneName = [&Ask](int32 Zone) { return Ask.Zones.Zones.IsValidIndex(Zone) ? Ask.Zones.Zones[Zone].Name : FString(TEXT("no zone")); };
    for (const int32 Cell : Issues.Unsuited)
    {
        Out.Violations.Add(FString::Printf(TEXT("cell at (%.0f, %.0f) is %s, which its ground does not suit"), Centre(Cell).X, Centre(Cell).Y, *ZoneName(Map.Zone[Cell])));
    }
    for (const FIntPoint& Pair : Issues.Touching)
    {
        Out.Violations.Add(FString::Printf(TEXT("%s at (%.0f, %.0f) beside %s, which zones keeps apart"), *ZoneName(Map.Zone[Pair.X]), Centre(Pair.X).X, Centre(Pair.X).Y,
                                           *ZoneName(Map.Zone[Pair.Y])));
    }
    Out.Checked = Cells.Num();
    Out.Failed = Issues.Unsuited.Num() + Issues.Touching.Num();
    for (const FStanding& One : Standing)
    {
        const uint64 Mask = Ask.SpeciesZones.IsValidIndex(One.Type) ? Ask.SpeciesZones[One.Type] : 0;
        ++Out.Checked;
        if (!InItsZone(Map, Mask, FVector2D(One.Location)))
        {
            ++Out.Failed;
            Out.Violations.Add(FString::Printf(TEXT("%s at (%.0f, %.0f) grows in %s, outside its zones"), *FPaths::GetBaseFilename(Ask.TypePaths[One.Type]), One.Location.X,
                                               One.Location.Y, *ZoneName(Map.At(FVector2D(One.Location)))));
        }
    }
    return Out;
}
} // namespace McpVegetation

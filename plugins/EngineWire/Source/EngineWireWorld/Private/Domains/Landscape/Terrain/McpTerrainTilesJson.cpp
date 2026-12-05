// Copyright (c) 2025 EngineWire Contributors
//
// compile_terrain's tiles read from a payload in world cm, and the laid map as a reply and back for audit_terrain
// (McpTerrainRegion.h).

#include "Domains/Landscape/Terrain/McpTerrainRegion.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpTerrainCompiling
{
bool ReadTiles(const TSharedPtr<FJsonObject>& Payload, const FTerrainRegion& Region, McpTerrainTiles::FTileSpec& Out, bool& bAsked, FString& OutError)
{
    const TSharedPtr<FJsonObject>* Tiles = nullptr;
    bAsked = Payload->TryGetObjectField(TEXT("tiles"), Tiles) && Tiles && Tiles->IsValid();
    if (!bAsked)
    {
        return true;
    }
    const TSharedPtr<FJsonObject>& T = *Tiles;
    const double Cell = FMath::Abs(Region.Scale.X);
    const FVector Corner = Region.ToWorld(0.0, 0.0, 0.0);
    // The levels: given as world heights, or a count rising by a step from a base.
    TArray<double> LevelsZ;
    const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
    if (T->TryGetArrayField(TEXT("levelsZ"), Given) && Given)
    {
        for (const TSharedPtr<FJsonValue>& Z : *Given)
        {
            LevelsZ.Add(Z.IsValid() ? Z->AsNumber() : 0.0);
        }
    }
    else
    {
        const int32 Count = GetJsonIntField(T, TEXT("levels"), 3);
        const double Step = GetJsonNumberField(T, TEXT("levelStepCm"), 1000.0), Base = GetJsonNumberField(T, TEXT("baseZ"), Corner.Z);
        // One past the most is still read, so a count above it is refused below instead of cut to the most.
        for (int32 Index = 0; Index < Count && Index <= McpTerrainTiles::MaxLevels; ++Index)
        {
            LevelsZ.Add(Base + Index * Step);
        }
    }
    for (int32 Index = 0; Index < LevelsZ.Num(); ++Index)
    {
        if (Index > 0 && LevelsZ[Index] <= LevelsZ[Index - 1])
        {
            break;
        }
        Out.LevelCm.Add(Region.ToCm(FVector(Corner.X, Corner.Y, LevelsZ[Index])));
    }
    if (Out.LevelCm.Num() != LevelsZ.Num() || LevelsZ.Num() < 1 || LevelsZ.Num() > McpTerrainTiles::MaxLevels)
    {
        OutError = FString::Printf(TEXT("tiles needs 1 to %d levels, rising (levelsZ, or levels with levelStepCm above 0)."), McpTerrainTiles::MaxLevels);
        return false;
    }
    Out.TileCells = FMath::Max(2.0, GetJsonNumberField(T, TEXT("tileCm"), 16.0 * Cell) / Cell);
    Out.Seed = GetJsonIntField(T, TEXT("seed"), 1);
    Out.MaxBacktracks = FMath::Clamp(GetJsonIntField(T, TEXT("maxBacktracks"), 4000), 0, 100000);
    Out.Weight = FMath::Clamp(GetJsonNumberField(T, TEXT("weight"), 0.5), 0.001, 100.0);
    Out.BorderLevel = GetJsonIntField(T, TEXT("borderLevel"), INDEX_NONE);
    const TSharedPtr<FJsonObject>* Shapes = nullptr;
    static const TCHAR* ShapeNames[5] = {TEXT("flat"), TEXT("ramp"), TEXT("outer"), TEXT("inner"), TEXT("saddle")};
    for (int32 Shape = 0; Shape < 5 && T->TryGetObjectField(TEXT("shapes"), Shapes) && Shapes; ++Shape)
    {
        Out.ShapeWeights[Shape] = FMath::Max(0.0, GetJsonNumberField(*Shapes, ShapeNames[Shape], Out.ShapeWeights[Shape]));
    }
    const TArray<TSharedPtr<FJsonValue>>* Weights = nullptr;
    for (const TSharedPtr<FJsonValue>& Weight : T->TryGetArrayField(TEXT("levelWeights"), Weights) && Weights ? *Weights : TArray<TSharedPtr<FJsonValue>>())
    {
        Out.LevelWeights.Add(FMath::Max(0.0, Weight.IsValid() ? Weight->AsNumber() : 1.0));
    }
    const TArray<TSharedPtr<FJsonValue>>* Pins = nullptr;
    for (const TSharedPtr<FJsonValue>& Pin : T->TryGetArrayField(TEXT("pins"), Pins) && Pins ? *Pins : TArray<TSharedPtr<FJsonValue>>())
    {
        const TSharedPtr<FJsonObject> Entry = Pin.IsValid() ? Pin->AsObject() : nullptr;
        const TSharedPtr<FJsonObject>* Location = nullptr;
        const int32 Level = Entry ? GetJsonIntField(Entry, TEXT("level"), INDEX_NONE) : INDEX_NONE;
        if (!Entry || !Entry->TryGetObjectField(TEXT("location"), Location) || !Location || Level < 0 || Level >= Out.LevelCm.Num())
        {
            OutError = TEXT("each tiles.pins entry needs location {x, y} and a level among the levels (0 the lowest).");
            return false;
        }
        const McpTerrainCompile::FPoint2 At = Region.ToCell(FVector(GetJsonNumberField(*Location, TEXT("x"), 0.0), GetJsonNumberField(*Location, TEXT("y"), 0.0), 0.0));
        Out.Pins.Emplace(FMath::FloorToInt(At.X / Out.TileCells), FMath::FloorToInt(At.Y / Out.TileCells), Level);
    }
    if (Out.BorderLevel != INDEX_NONE && (Out.BorderLevel < 0 || Out.BorderLevel >= Out.LevelCm.Num()))
    {
        OutError = TEXT("tiles.borderLevel must be one of the levels (0 the lowest).");
        return false;
    }
    return true;
}

double TileTolerance(const TSharedPtr<FJsonObject>& Payload, const McpTerrainTiles::FTileMap& Map)
{
    double Step = 400.0;
    for (int32 Index = 1; Index < Map.LevelCm.Num(); ++Index)
    {
        Step = Index == 1 ? Map.LevelCm[1] - Map.LevelCm[0] : FMath::Min(Step, Map.LevelCm[Index] - Map.LevelCm[Index - 1]);
    }
    return FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("tileToleranceCm"), 0.25 * Step));
}

TSharedPtr<FJsonObject> TileMapToJson(const McpTerrainTiles::FTileMap& Map, const FTerrainRegion& Region)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    const FVector Origin = Region.ToWorld(Map.OriginX, Map.OriginY, 0.0);
    const TSharedPtr<FJsonObject> At = MakeShared<FJsonObject>();
    At->SetNumberField(TEXT("x"), Origin.X);
    At->SetNumberField(TEXT("y"), Origin.Y);
    Out->SetObjectField(TEXT("originCm"), At);
    Out->SetNumberField(TEXT("tileCm"), Map.TileCells * FMath::Abs(Region.Scale.X));
    Out->SetNumberField(TEXT("width"), Map.Width);
    Out->SetNumberField(TEXT("height"), Map.Height);
    TArray<TSharedPtr<FJsonValue>> Levels, Tiles;
    for (const double Cm : Map.LevelCm)
    {
        Levels.Add(MakeShared<FJsonValueNumber>(Region.ToWorld(0.0, 0.0, Cm).Z));
    }
    int32 Shapes[5] = {0, 0, 0, 0, 0};
    for (const McpTerrainTiles::FTile& Tile : Map.Tiles)
    {
        TArray<TSharedPtr<FJsonValue>> Corners;
        for (const uint8 Level : Tile.Corners)
        {
            Corners.Add(MakeShared<FJsonValueNumber>(Level));
        }
        Tiles.Add(MakeShared<FJsonValueArray>(Corners));
        ++Shapes[static_cast<int32>(Tile.Shape)];
    }
    Out->SetArrayField(TEXT("levelsZ"), Levels);
    Out->SetArrayField(TEXT("tiles"), Tiles);
    const TSharedPtr<FJsonObject> Counts = MakeShared<FJsonObject>();
    static const TCHAR* ShapeNames[5] = {TEXT("flat"), TEXT("ramp"), TEXT("outer"), TEXT("inner"), TEXT("saddle")};
    for (int32 Shape = 0; Shape < 5; ++Shape)
    {
        Counts->SetNumberField(ShapeNames[Shape], Shapes[Shape]);
    }
    Out->SetObjectField(TEXT("shapes"), Counts);
    Out->SetNumberField(TEXT("backtracks"), Map.Backtracks);
    return Out;
}

bool ReadTileMap(const TSharedPtr<FJsonObject>& Json, const FTerrainRegion& Region, McpTerrainTiles::FTileMap& Out, FString& OutError)
{
    const TSharedPtr<FJsonObject>* Origin = nullptr;
    const TArray<TSharedPtr<FJsonValue>>*Levels = nullptr, *Tiles = nullptr;
    OutError = TEXT("tileMap needs originCm {x, y}, tileCm, width, height, levelsZ and tiles (four corner levels each), as compile_terrain returned it.");
    const double Cell = FMath::Abs(Region.Scale.X);
    if (!Json || !Json->TryGetObjectField(TEXT("originCm"), Origin) || !Origin || !Json->TryGetArrayField(TEXT("levelsZ"), Levels) || !Levels ||
        !Json->TryGetArrayField(TEXT("tiles"), Tiles) || !Tiles || Levels->Num() < 1 || Levels->Num() > McpTerrainTiles::MaxLevels)
    {
        return false;
    }
    const McpTerrainCompile::FPoint2 At = Region.ToCell(FVector(GetJsonNumberField(*Origin, TEXT("x"), 0.0), GetJsonNumberField(*Origin, TEXT("y"), 0.0), 0.0));
    Out.OriginX = At.X;
    Out.OriginY = At.Y;
    Out.TileCells = GetJsonNumberField(Json, TEXT("tileCm"), 0.0) / Cell;
    Out.Width = GetJsonIntField(Json, TEXT("width"), 0);
    Out.Height = GetJsonIntField(Json, TEXT("height"), 0);
    if (Out.TileCells < 1.0 || Out.Width < 1 || Out.Height < 1 || int64(Out.Width) * Out.Height > 1000000 || Tiles->Num() != Out.Width * Out.Height)
    {
        return false;
    }
    const FVector Corner = Region.ToWorld(0.0, 0.0, 0.0);
    for (const TSharedPtr<FJsonValue>& Z : *Levels)
    {
        Out.LevelCm.Add(Region.ToCm(FVector(Corner.X, Corner.Y, Z.IsValid() ? Z->AsNumber() : 0.0)));
    }
    for (const TSharedPtr<FJsonValue>& Entry : *Tiles)
    {
        const TArray<TSharedPtr<FJsonValue>>* Corners = nullptr;
        if (!Entry.IsValid() || !Entry->TryGetArray(Corners) || !Corners || Corners->Num() != 4)
        {
            return false;
        }
        McpTerrainTiles::FTile& Tile = Out.Tiles.AddDefaulted_GetRef();
        for (int32 Index = 0; Index < 4; ++Index)
        {
            Tile.Corners[Index] = static_cast<uint8>(FMath::Clamp(static_cast<int32>((*Corners)[Index]->AsNumber()), 0, 255));
        }
    }
    Out.bSolved = true;
    OutError.Reset();
    return true;
}
} // namespace McpTerrainCompiling

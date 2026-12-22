// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticRooms.h"

#include "Algo/BinarySearch.h"

namespace McpAcousticRooms
{
TArray<FBox> CoverBoxes(const FGrid& Grid, const FSegmentation& Segmentation, int32 Room, double Share, int32 MaxBoxes, double& OutCovered)
{
    TArray<int32> Cells = Segmentation.Rooms[Room].Cells;
    Cells.Sort();
    // Marks over the room's own cells only (found by grid index in Cells): no grid-sized array for each room.
    TArray<uint8> Used;
    Used.Init(0, Cells.Num());
    const auto Mark = [&](int32 I) -> uint8& { return Used[Algo::BinarySearch(Cells, I)]; };
    const auto Free = [&](int32 X, int32 Y, int32 Z)
    {
        if (!Grid.Inside(X, Y, Z))
        {
            return false;
        }
        const int32 I = Grid.Index(X, Y, Z);
        return Segmentation.Label[I] == Room && !Mark(I);
    };
    TArray<TPair<int32, FIntVector[2]>> Found;
    for (int32 At = 0; At < Cells.Num(); ++At)
    {
        if (Used[At])
        {
            continue;
        }
        const int32 Start = Cells[At];
        const FIntVector Lo = Grid.Coord(Start);
        FIntVector Hi = Lo;
        while (Free(Hi.X + 1, Lo.Y, Lo.Z))
        {
            ++Hi.X;
        }
        const auto Row = [&](int32 Y, int32 Z)
        {
            for (int32 X = Lo.X; X <= Hi.X; ++X)
            {
                if (!Free(X, Y, Z))
                {
                    return false;
                }
            }
            return true;
        };
        while (Row(Hi.Y + 1, Lo.Z))
        {
            ++Hi.Y;
        }
        const auto Layer = [&](int32 Z)
        {
            for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
            {
                if (!Row(Y, Z))
                {
                    return false;
                }
            }
            return true;
        };
        while (Layer(Hi.Z + 1))
        {
            ++Hi.Z;
        }
        for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
        {
            for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
            {
                for (int32 X = Lo.X; X <= Hi.X; ++X)
                {
                    Mark(Grid.Index(X, Y, Z)) = 1;
                }
            }
        }
        TPair<int32, FIntVector[2]>& Box = Found.AddDefaulted_GetRef();
        Box.Key = (Hi.X - Lo.X + 1) * (Hi.Y - Lo.Y + 1) * (Hi.Z - Lo.Z + 1);
        Box.Value[0] = Lo;
        Box.Value[1] = Hi;
    }
    Found.Sort([](const TPair<int32, FIntVector[2]>& L, const TPair<int32, FIntVector[2]>& R) { return L.Key > R.Key; });
    TArray<FBox> Out;
    int32 Covered = 0;
    const int32 Need = FMath::CeilToInt(Share * Cells.Num());
    for (const TPair<int32, FIntVector[2]>& Box : Found)
    {
        // mcp-cap: reported covered (the boxes stop at MaxBoxes; the share of the room they cover goes out as covered)
        if (Out.Num() >= MaxBoxes || Covered >= Need)
        {
            break;
        }
        Out.Add(FBox(FVector(Box.Value[0]) * Grid.Cell, (FVector(Box.Value[1]) + FVector(1.0)) * Grid.Cell));
        Covered += Box.Key;
    }
    OutCovered = Cells.Num() > 0 ? double(Covered) / Cells.Num() : 0.0;
    return Out;
}
} // namespace McpAcousticRooms

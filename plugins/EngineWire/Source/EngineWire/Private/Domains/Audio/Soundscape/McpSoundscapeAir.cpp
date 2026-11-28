// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"

namespace McpSoundscape
{
// Points standing Height above every floor of the grid, a lattice of Step cells, in the air all the way up.
TArray<FVector> Standing(const McpAcousticRooms::FGrid& Grid, double Height, int32 Step, TArray<int32>* OutCells)
{
    TArray<FVector> Out;
    const int32 Up = FMath::Max(1, FMath::RoundToInt(Height / Grid.Cell));
    for (int32 Y = Step / 2; Y < Grid.Size.Y; Y += Step)
    {
        for (int32 X = Step / 2; X < Grid.Size.X; X += Step)
        {
            for (int32 Z = 1; Z + Up < Grid.Size.Z; ++Z)
            {
                if (Grid.Cells[Grid.Index(X, Y, Z - 1)] != McpAcousticRooms::ECell::Solid || Grid.Cells[Grid.Index(X, Y, Z)] == McpAcousticRooms::ECell::Solid)
                {
                    continue;
                }
                bool bClear = true;
                for (int32 K = 0; K <= Up && bClear; ++K)
                {
                    bClear = Grid.Cells[Grid.Index(X, Y, Z + K)] != McpAcousticRooms::ECell::Solid;
                }
                if (!bClear)
                {
                    continue;
                }
                // The floor's top is the solid cell's top face; the point is Height above it.
                Out.Add(Grid.Frame.TransformPosition(FVector((X + 0.5) * Grid.Cell, (Y + 0.5) * Grid.Cell, Z * Grid.Cell + Height)));
                if (OutCells)
                {
                    OutCells->Add(Grid.Index(X, Y, FMath::Min(Grid.Size.Z - 1, Z + FMath::FloorToInt(Height / Grid.Cell))));
                }
            }
        }
    }
    return Out;
}

int32 CellAt(const McpAcousticRooms::FGrid& Grid, const FVector& World)
{
    const FVector Local = Grid.Frame.InverseTransformPosition(World) / Grid.Cell;
    const int32 X = FMath::FloorToInt(Local.X), Y = FMath::FloorToInt(Local.Y), Z = FMath::FloorToInt(Local.Z);
    return Grid.Inside(X, Y, Z) ? Grid.Index(X, Y, Z) : INDEX_NONE;
}

// Outside is air under open sky, or air whose room reaches the region's edge (the open air round a building reads as
// one room that touches the edge: no closed room does).
void Classify(const McpAcousticRooms::FGrid& Grid, const McpAcousticRooms::FSegmentation& Segmentation, int32 Cell, FListener& Out)
{
    Out.Cell = Cell;
    Out.Room = Cell != INDEX_NONE && Segmentation.Label.IsValidIndex(Cell) ? Segmentation.Label[Cell] : INDEX_NONE;
    Out.bOutside = Cell == INDEX_NONE || Grid.Cells[Cell] == McpAcousticRooms::ECell::Outside;
    if (!Out.bOutside && Out.Room != INDEX_NONE)
    {
        const FBox& B = Segmentation.Rooms[Out.Room].Bounds;
        const FVector Extent = FVector(Grid.Size) * Grid.Cell;
        const double Margin = 1.5 * Grid.Cell;
        Out.bOutside = B.Min.X <= Margin || B.Min.Y <= Margin || B.Max.X >= Extent.X - Margin || B.Max.Y >= Extent.Y - Margin || B.Max.Z >= Extent.Z - Margin;
    }
    if (Out.bOutside)
    {
        Out.Room = INDEX_NONE;
    }
}

bool InZone(const FLayer& Layer, const FListener& Listener, const TArray<float>& Near)
{
    switch (Layer.Zone)
    {
    case EZone::All:
        return true;
    case EZone::Inside:
        return !Listener.bOutside && Listener.Room != INDEX_NONE;
    case EZone::Outside:
        return Listener.bOutside;
    case EZone::Near:
        return Near.IsValidIndex(Listener.Cell) && Near[Listener.Cell] <= Layer.NearCm;
    }
    return true;
}

TArray<float> NearField(const McpAcousticRooms::FGrid& Grid, const TArray<FBox>& Boxes, double Reach)
{
    // Dijkstra over the air cells, 26 neighbours, from the air cells next to the boxes (each seeded with its own
    // distance to the nearest box): near is near through the air, so a listener behind a wall is as far as the way
    // round it.
    const int32 N = Grid.Cells.Num();
    TArray<float> Dist;
    Dist.Init(MAX_flt, N);
    using FEntry = TPair<float, int32>;
    TArray<FEntry> Heap;
    auto Less = [](const FEntry& A, const FEntry& B) { return A.Key < B.Key; };
    for (int32 I = 0; I < N; ++I)
    {
        if (Grid.Cells[I] == McpAcousticRooms::ECell::Solid)
        {
            continue;
        }
        const FVector At = Grid.Centre(I);
        double Best = MAX_dbl;
        for (const FBox& Box : Boxes)
        {
            Best = FMath::Min(Best, FMath::Sqrt(Box.ComputeSquaredDistanceToPoint(At)));
        }
        if (Best <= 1.5 * Grid.Cell)
        {
            Dist[I] = float(Best);
            Heap.HeapPush(FEntry(Dist[I], I), Less);
        }
    }
    while (Heap.Num() > 0)
    {
        FEntry Top;
        Heap.HeapPop(Top, Less);
        if (Top.Key > Dist[Top.Value] || Top.Key > Reach)
        {
            continue;
        }
        const FIntVector C = Grid.Coord(Top.Value);
        for (int32 DZ = -1; DZ <= 1; ++DZ)
        {
            for (int32 DY = -1; DY <= 1; ++DY)
            {
                for (int32 DX = -1; DX <= 1; ++DX)
                {
                    if ((DX | DY | DZ) == 0 || !Grid.Inside(C.X + DX, C.Y + DY, C.Z + DZ))
                    {
                        continue;
                    }
                    const int32 J = Grid.Index(C.X + DX, C.Y + DY, C.Z + DZ);
                    if (Grid.Cells[J] == McpAcousticRooms::ECell::Solid)
                    {
                        continue;
                    }
                    const float Next = Top.Key + float(Grid.Cell * FMath::Sqrt(double(DX * DX + DY * DY + DZ * DZ)));
                    if (Next < Dist[J])
                    {
                        Dist[J] = Next;
                        Heap.HeapPush(FEntry(Next, J), Less);
                    }
                }
            }
        }
    }
    return Dist;
}
} // namespace McpSoundscape

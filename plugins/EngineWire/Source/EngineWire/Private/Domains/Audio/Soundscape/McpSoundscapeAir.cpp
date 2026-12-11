// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"

namespace McpSoundscape
{
namespace
{
using McpAcousticRooms::ECell;

// The cells a near field reads around its boxes, in all: beyond it the anchors are too many or too large for the grid.
constexpr int64 MaxSeedCells = 32000000;

// The index box (in the grid's frame) of the cells within Margin of Box, clamped to the grid; false when it misses the grid.
bool CellRange(const McpAcousticRooms::FGrid& Grid, const FBox& Box, double Margin, FIntVector& OutLow, FIntVector& OutHigh)
{
    FBox Local(ForceInit);
    for (int32 Corner = 0; Corner < 8; ++Corner)
    {
        const FVector At((Corner & 1) ? Box.Max.X : Box.Min.X, (Corner & 2) ? Box.Max.Y : Box.Min.Y, (Corner & 4) ? Box.Max.Z : Box.Min.Z);
        Local += Grid.Frame.InverseTransformPosition(At);
    }
    Local = Local.ExpandBy(Margin);
    const FVector Low = Local.Min / Grid.Cell, High = Local.Max / Grid.Cell;
    OutLow = FIntVector(FMath::Max(0, FMath::FloorToInt(Low.X)), FMath::Max(0, FMath::FloorToInt(Low.Y)), FMath::Max(0, FMath::FloorToInt(Low.Z)));
    OutHigh = FIntVector(FMath::Min(Grid.Size.X - 1, FMath::FloorToInt(High.X)), FMath::Min(Grid.Size.Y - 1, FMath::FloorToInt(High.Y)), FMath::Min(Grid.Size.Z - 1, FMath::FloorToInt(High.Z)));
    return OutLow.X <= OutHigh.X && OutLow.Y <= OutHigh.Y && OutLow.Z <= OutHigh.Z;
}

// The cell a point of a box's surface belongs to, from the side of the box: the point taken a little into the box, so a
// box that only touches a wall's face is not counted inside the wall's cell.
FIntVector BoxSideCell(const McpAcousticRooms::FGrid& Grid, const FBox& Box, const FVector& Point)
{
    const FVector Inward = (Box.GetCenter() - Point).GetSafeNormal() * FMath::Min(0.01 * Grid.Cell, 0.5 * Box.GetSize().GetMin() + 1e-3);
    const FVector Local = Grid.Frame.InverseTransformPosition(Point + Inward) / Grid.Cell;
    return FIntVector(FMath::FloorToInt(Local.X), FMath::FloorToInt(Local.Y), FMath::FloorToInt(Local.Z));
}
} // namespace

// Points standing Height above every floor of the grid, a lattice of Step cells, in the air from the floor through the
// cell the point is in (the cell over it may be a ceiling).
TArray<FVector> Standing(const McpAcousticRooms::FGrid& Grid, double Height, int32 Step, TArray<int32>* OutCells)
{
    TArray<FVector> Out;
    const int32 Up = FMath::Max(0, FMath::FloorToInt(Height / Grid.Cell));
    for (int32 Y = Step / 2; Y < Grid.Size.Y; Y += Step)
    {
        for (int32 X = Step / 2; X < Grid.Size.X; X += Step)
        {
            for (int32 Z = 1; Z + Up < Grid.Size.Z; ++Z)
            {
                if (Grid.Cells[Grid.Index(X, Y, Z - 1)] != ECell::Solid || Grid.Cells[Grid.Index(X, Y, Z)] == ECell::Solid)
                {
                    continue;
                }
                bool bClear = true;
                for (int32 K = 0; K <= Up && bClear; ++K)
                {
                    bClear = Grid.Cells[Grid.Index(X, Y, Z + K)] != ECell::Solid;
                }
                if (!bClear)
                {
                    continue;
                }
                // The floor's top is the solid cell's top face; the point is Height above it, in cell Z + Up.
                Out.Add(Grid.Frame.TransformPosition(FVector((X + 0.5) * Grid.Cell, (Y + 0.5) * Grid.Cell, Z * Grid.Cell + Height)));
                if (OutCells)
                {
                    OutCells->Add(Grid.Index(X, Y, Z + Up));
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

TArray<bool> OpenRooms(const McpAcousticRooms::FGrid& Grid, const McpAcousticRooms::FSegmentation& Segmentation)
{
    // A room is open when one of its cells meets, face to face, air on the region's edge (the scan marks that air
    // outside): the open air round a building reaches the edge; a room walled off from it does not, wherever it stands.
    TArray<bool> Open;
    Open.Init(false, Segmentation.Rooms.Num());
    static const FIntVector Faces[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int32 Cell = 0; Cell < Segmentation.Label.Num(); ++Cell)
    {
        const int32 Room = Segmentation.Label[Cell];
        if (!Open.IsValidIndex(Room) || Open[Room])
        {
            continue;
        }
        const FIntVector C = Grid.Coord(Cell);
        for (const FIntVector& Face : Faces)
        {
            const FIntVector N = C + Face;
            const bool bEdge = N.X == 0 || N.Y == 0 || N.Z == 0 || N.X == Grid.Size.X - 1 || N.Y == Grid.Size.Y - 1 || N.Z == Grid.Size.Z - 1;
            if (Grid.Inside(N.X, N.Y, N.Z) && bEdge && Grid.Cells[Grid.Index(N.X, N.Y, N.Z)] == ECell::Outside)
            {
                Open[Room] = true;
                break;
            }
        }
    }
    return Open;
}

// Outside is air under open sky, or air whose room reaches the outside air on the region's edge (OpenRooms).
void Classify(const FSite& Site, int32 Cell, FListener& Out)
{
    const McpAcousticRooms::FSegmentation& Segmentation = Site.Air.Segmentation;
    Out.Cell = Cell;
    Out.Room = Cell != INDEX_NONE && Segmentation.Label.IsValidIndex(Cell) ? Segmentation.Label[Cell] : INDEX_NONE;
    Out.bOutside = Cell == INDEX_NONE || Site.Air.Grid.Cells[Cell] == ECell::Outside || (Site.OpenRooms.IsValidIndex(Out.Room) && Site.OpenRooms[Out.Room]);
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

bool ClearBetween(const McpAcousticRooms::FGrid& Grid, const FIntVector& A, const FIntVector& B)
{
    // Every cell of the box A and B span, but the two themselves, is air (or past the grid's edge, where nothing is
    // known to stand): a diagonal step does not cut a solid corner, nor a seed reach through a wall.
    for (int32 Z = FMath::Min(A.Z, B.Z); Z <= FMath::Max(A.Z, B.Z); ++Z)
    {
        for (int32 Y = FMath::Min(A.Y, B.Y); Y <= FMath::Max(A.Y, B.Y); ++Y)
        {
            for (int32 X = FMath::Min(A.X, B.X); X <= FMath::Max(A.X, B.X); ++X)
            {
                const FIntVector C(X, Y, Z);
                if (C != A && C != B && Grid.Inside(X, Y, Z) && Grid.Cells[Grid.Index(X, Y, Z)] == ECell::Solid)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

bool NearField(const McpAcousticRooms::FGrid& Grid, const TArray<FBox>& Boxes, double Reach, TArray<float>& Dist, FString& OutError)
{
    // Dijkstra over the air cells, 26 neighbours, never across a solid corner, from the air cells next to the boxes
    // (each seeded with its own distance to the nearest box, when nothing solid stands between it and the box): near is
    // near through the air, so a listener behind a wall is as far as the way round it. Only the cells around each box
    // are read for the seeds, and those, in all, are counted before any is.
    const double Margin = 1.5 * Grid.Cell;
    TArray<TPair<FIntVector, FIntVector>> Ranges;
    int64 Work = 0;
    for (const FBox& Box : Boxes)
    {
        FIntVector Low, High;
        if (CellRange(Grid, Box, Margin, Low, High))
        {
            Ranges.Add({Low, High});
            Work += int64(High.X - Low.X + 1) * (High.Y - Low.Y + 1) * (High.Z - Low.Z + 1);
        }
        else
        {
            Ranges.Add({FIntVector(0), FIntVector(-1)});
        }
    }
    if (Work > MaxSeedCells) // mcp-cap: input the call is refused; nothing is cut
    {
        OutError = FString::Printf(TEXT("%d anchors cover %lld cells around them, more than the %lld a near field reads: narrow anchors, or give a larger cellSize."), Boxes.Num(),
                                   static_cast<int64>(Work), static_cast<int64>(MaxSeedCells));
        return false;
    }
    Dist.Init(MAX_flt, Grid.Cells.Num());
    using FEntry = TPair<float, int32>;
    TArray<FEntry> Heap;
    auto Less = [](const FEntry& A, const FEntry& B) { return A.Key < B.Key; };
    for (int32 B = 0; B < Boxes.Num(); ++B)
    {
        const FIntVector& Low = Ranges[B].Key;
        const FIntVector& High = Ranges[B].Value;
        for (int32 Z = Low.Z; Z <= High.Z; ++Z)
        {
            for (int32 Y = Low.Y; Y <= High.Y; ++Y)
            {
                for (int32 X = Low.X; X <= High.X; ++X)
                {
                    const int32 I = Grid.Index(X, Y, Z);
                    const FVector At = Grid.Centre(I);
                    const double D = FMath::Sqrt(Boxes[B].ComputeSquaredDistanceToPoint(At));
                    if (Grid.Cells[I] == ECell::Solid || D > Margin || D >= Dist[I] || !ClearBetween(Grid, FIntVector(X, Y, Z), BoxSideCell(Grid, Boxes[B], Boxes[B].GetClosestPointTo(At))))
                    {
                        continue;
                    }
                    Dist[I] = float(D);
                    Heap.HeapPush(FEntry(Dist[I], I), Less);
                }
            }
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
                    const FIntVector N(C.X + DX, C.Y + DY, C.Z + DZ);
                    if ((DX | DY | DZ) == 0 || !Grid.Inside(N.X, N.Y, N.Z))
                    {
                        continue;
                    }
                    const int32 J = Grid.Index(N.X, N.Y, N.Z);
                    if (Grid.Cells[J] == ECell::Solid || !ClearBetween(Grid, C, N))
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
    return true;
}
} // namespace McpSoundscape

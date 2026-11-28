// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticRooms.h"

namespace McpAcousticRooms
{
namespace
{
constexpr double RoomsFar = 1e20;

// One line of the squared distance transform: the lower envelope of parabolas rooted at every sample.
void DistanceLine(const TArray<double>& F, TArray<double>& D, TArray<int32>& V, TArray<double>& Z)
{
    const int32 N = F.Num();
    int32 K = 0;
    V[0] = 0;
    Z[0] = -RoomsFar;
    Z[1] = RoomsFar;
    for (int32 Q = 1; Q < N; ++Q)
    {
        double S = ((F[Q] + double(Q) * Q) - (F[V[K]] + double(V[K]) * V[K])) / (2.0 * Q - 2.0 * V[K]);
        while (K > 0 && S <= Z[K])
        {
            --K;
            S = ((F[Q] + double(Q) * Q) - (F[V[K]] + double(V[K]) * V[K])) / (2.0 * Q - 2.0 * V[K]);
        }
        ++K;
        V[K] = Q;
        Z[K] = S;
        Z[K + 1] = RoomsFar;
    }
    K = 0;
    for (int32 Q = 0; Q < N; ++Q)
    {
        while (Z[K + 1] < Q)
        {
            ++K;
        }
        D[Q] = double(Q - V[K]) * (Q - V[K]) + F[V[K]];
    }
}

int32 FindRoot(TArray<int32>& Parent, int32 Cell)
{
    while (Parent[Cell] != Cell)
    {
        Parent[Cell] = Parent[Parent[Cell]];
        Cell = Parent[Cell];
    }
    return Cell;
}

const FIntVector Steps[6] = {FIntVector(1, 0, 0), FIntVector(-1, 0, 0), FIntVector(0, 1, 0), FIntVector(0, -1, 0), FIntVector(0, 0, 1), FIntVector(0, 0, -1)};
} // namespace

FVector FGrid::Centre(int32 CellIndex) const
{
    const FIntVector C = Coord(CellIndex);
    return Frame.TransformPosition(FVector(C.X + 0.5, C.Y + 0.5, C.Z + 0.5) * Cell);
}

TArray<float> DistanceToSolid(const FGrid& Grid)
{
    const int32 Total = Grid.Cells.Num();
    TArray<double> Sq;
    Sq.SetNumUninitialized(Total);
    for (int32 I = 0; I < Total; ++I)
    {
        Sq[I] = Grid.Cells[I] == ECell::Solid ? 0.0 : RoomsFar;
    }
    const int32 Longest = FMath::Max3(Grid.Size.X, Grid.Size.Y, Grid.Size.Z);
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        const int32 N = Grid.Size[Axis];
        const int32 A = (Axis + 1) % 3, B = (Axis + 2) % 3;
        TArray<double> F, D, Z;
        TArray<int32> V;
        F.SetNum(N);
        D.SetNum(N);
        V.SetNum(N);
        Z.SetNum(N + 1);
        for (int32 I = 0; I < Grid.Size[A]; ++I)
        {
            for (int32 J = 0; J < Grid.Size[B]; ++J)
            {
                FIntVector C;
                C[A] = I;
                C[B] = J;
                for (int32 Q = 0; Q < N; ++Q)
                {
                    C[Axis] = Q;
                    F[Q] = Sq[Grid.Index(C.X, C.Y, C.Z)];
                }
                DistanceLine(F, D, V, Z);
                for (int32 Q = 0; Q < N; ++Q)
                {
                    C[Axis] = Q;
                    Sq[Grid.Index(C.X, C.Y, C.Z)] = D[Q];
                }
            }
        }
    }
    TArray<float> Out;
    Out.SetNumUninitialized(Total);
    for (int32 I = 0; I < Total; ++I)
    {
        Out[I] = Sq[I] >= RoomsFar * 0.5 ? float(Longest) : float(FMath::Sqrt(Sq[I]));
    }
    return Out;
}

FSegmentation Segment(const FGrid& Grid, double MergeRatio, double MinVolumeM3)
{
    FSegmentation Out;
    Out.Distance = DistanceToSolid(Grid);
    const int32 Total = Grid.Cells.Num();
    TArray<int32> Order;
    for (int32 I = 0; I < Total; ++I)
    {
        if (Grid.Cells[I] == ECell::Air)
        {
            Order.Add(I);
        }
    }
    Order.StableSort([&Out](int32 L, int32 R) { return Out.Distance[L] > Out.Distance[R]; });
    TArray<int32> Parent;
    Parent.Init(INDEX_NONE, Total);
    TArray<float> Peak;
    Peak.Init(0.0f, Total);
    for (const int32 Cell : Order)
    {
        const FIntVector C = Grid.Coord(Cell);
        TArray<int32, TInlineAllocator<6>> Roots;
        for (const FIntVector& Step : Steps)
        {
            const FIntVector N = C + Step;
            const int32 Next = Grid.Inside(N.X, N.Y, N.Z) ? Grid.Index(N.X, N.Y, N.Z) : INDEX_NONE;
            if (Next != INDEX_NONE && Parent[Next] != INDEX_NONE)
            {
                Roots.AddUnique(FindRoot(Parent, Next));
            }
        }
        if (Roots.Num() == 0)
        {
            Parent[Cell] = Cell;
            Peak[Cell] = Out.Distance[Cell];
            continue;
        }
        Roots.Sort([&Peak](int32 L, int32 R) { return Peak[L] > Peak[R]; });
        int32 Main = Roots[0];
        Parent[Cell] = Main;
        for (int32 Other = 1; Other < Roots.Num(); ++Other)
        {
            const int32 Root = FindRoot(Parent, Roots[Other]);
            Main = FindRoot(Parent, Main);
            if (Root != Main && Out.Distance[Cell] >= MergeRatio * FMath::Min(Peak[Root], Peak[Main]))
            {
                Parent[Root] = Main; // Main has the higher peak: Roots were sorted by it
            }
        }
    }
    TMap<int32, int32> RoomOf;
    Out.Label.Init(INDEX_NONE, Total);
    const double CellM3 = FMath::Pow(Grid.Cell / 100.0, 3.0);
    TArray<TArray<int32>> Groups;
    for (const int32 Cell : Order)
    {
        const int32 Root = FindRoot(Parent, Cell);
        int32& Room = RoomOf.FindOrAdd(Root, INDEX_NONE);
        if (Room == INDEX_NONE)
        {
            Room = Groups.AddDefaulted();
        }
        Groups[Room].Add(Cell);
    }
    for (TArray<int32>& Cells : Groups)
    {
        if (Cells.Num() * CellM3 < MinVolumeM3)
        {
            continue;
        }
        FRoom& Room = Out.Rooms.AddDefaulted_GetRef();
        Room.VolumeM3 = Cells.Num() * CellM3;
        for (const int32 Cell : Cells)
        {
            Out.Label[Cell] = Out.Rooms.Num() - 1;
            const FIntVector C = Grid.Coord(Cell);
            Room.Bounds += FVector(C) * Grid.Cell;
            Room.Bounds += (FVector(C) + FVector(1.0)) * Grid.Cell;
            if (Room.Peak == INDEX_NONE || Out.Distance[Cell] > Out.Distance[Room.Peak])
            {
                Room.Peak = Cell;
            }
        }
        Room.RadiusCm = Out.Distance[Room.Peak] * Grid.Cell;
        Room.Cells = MoveTemp(Cells);
    }
    TMap<TPair<int32, int32>, FPortal> Portals;
    for (int32 Cell = 0; Cell < Total; ++Cell)
    {
        const int32 A = Out.Label[Cell];
        if (A == INDEX_NONE)
        {
            continue;
        }
        const FIntVector C = Grid.Coord(Cell);
        for (int32 S = 0; S < 6; ++S)
        {
            const FIntVector N = C + Steps[S];
            const bool In = Grid.Inside(N.X, N.Y, N.Z);
            const int32 Next = In ? Grid.Index(N.X, N.Y, N.Z) : INDEX_NONE;
            const bool ToOutside = !In || Grid.Cells[Next] == ECell::Outside;
            const int32 B = ToOutside ? INDEX_NONE : Out.Label[Next];
            if (!ToOutside && (B == INDEX_NONE || B <= A))
            {
                continue; // each pair of rooms is counted once, from the lower room
            }
            FPortal& Portal = Portals.FindOrAdd(TPair<int32, int32>(A, B));
            Portal.A = A;
            Portal.B = B;
            ++Portal.Faces;
            Portal.Centre += Grid.Frame.TransformPosition((FVector(C) + FVector(0.5) + FVector(Steps[S]) * 0.5) * Grid.Cell);
        }
    }
    for (TPair<TPair<int32, int32>, FPortal>& Pair : Portals)
    {
        Pair.Value.Centre /= Pair.Value.Faces;
        Pair.Value.AreaM2 = Pair.Value.Faces * FMath::Square(Grid.Cell / 100.0);
        Out.Portals.Add(Pair.Value);
    }
    return Out;
}

TArray<FBox> CoverBoxes(const FGrid& Grid, const FSegmentation& Segmentation, int32 Room, double Share, int32 MaxBoxes, double& OutCovered)
{
    TArray<uint8> Used;
    Used.Init(0, Grid.Cells.Num());
    const auto Free = [&](int32 X, int32 Y, int32 Z)
    {
        if (!Grid.Inside(X, Y, Z))
        {
            return false;
        }
        const int32 I = Grid.Index(X, Y, Z);
        return Segmentation.Label[I] == Room && !Used[I];
    };
    TArray<TPair<int32, FIntVector[2]>> Found;
    TArray<int32> Cells = Segmentation.Rooms[Room].Cells;
    Cells.Sort();
    for (const int32 Start : Cells)
    {
        if (Used[Start])
        {
            continue;
        }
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
                    Used[Grid.Index(X, Y, Z)] = 1;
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

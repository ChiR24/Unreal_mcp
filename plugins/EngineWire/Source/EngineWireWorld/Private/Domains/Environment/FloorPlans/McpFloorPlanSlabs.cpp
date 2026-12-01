// Copyright (c) 2025 EngineWire Contributors
//
// compile_floor_plan's slabs (McpFloorPlan.h). A storey's slab is its rooms grown half a wall onto their walls, less the
// stairwells of the flights coming up into it; the ceiling of a storey is its rooms (grown so) less those of the storey
// above, whose floor is the ceiling there; the roof lies on each ceiling, grown by the eaves, short of the storey above.
// A floor strip no wider than a wall is laid as the wall's footing.
// Each is a union and difference of rectangles, cut into rectangles that do not overlap on the plan's own grid (every
// x and y a rectangle starts or ends at), so no two slabs share volume or a face.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

namespace McpFloorPlan
{
namespace
{
TArray<double> Cuts(const TArray<FRect>& A, const TArray<FRect>& B, bool bX)
{
    TArray<double> Out;
    for (const TArray<FRect>* List : {&A, &B})
    {
        for (const FRect& R : *List)
        {
            Out.Add(bX ? R.Min.X : R.Min.Y);
            Out.Add(bX ? R.Max.X : R.Max.Y);
        }
    }
    Out.Sort();
    TArray<double> Unique;
    for (const double V : Out)
    {
        if (Unique.Num() == 0 || V - Unique.Last() > 0.01) Unique.Add(V);
    }
    return Unique;
}

bool Inside(const FRect& R, const FVector2D& P) { return P.X > R.Min.X && P.X < R.Max.X && P.Y > R.Min.Y && P.Y < R.Max.Y; }

FPiece Slab(EKind Kind, int32 Storey, int32 Room, const FRect& R, double Bottom, double Top)
{
    FPiece Out;
    Out.Kind = Kind;
    Out.Storey = Storey;
    Out.Room = Room;
    Out.Center = FVector(0.5 * (R.Min + R.Max), 0.5 * (Bottom + Top));
    Out.Size = FVector(R.Size(), Top - Bottom);
    return Out;
}
} // namespace

TArray<TPair<FRect, int32>> Region(const TArray<FRect>& Add, const TArray<FRect>& Take)
{
    const TArray<double> Xs = Cuts(Add, Take, true), Ys = Cuts(Add, Take, false);
    const int32 NX = Xs.Num() - 1, NY = Ys.Num() - 1;
    TArray<TPair<FRect, int32>> Out;
    if (NX < 1 || NY < 1) return Out;
    // Each cell of the grid: the first rectangle of Add its centre is in, unless one of Take holds it.
    TArray<int32> Owner;
    Owner.Init(INDEX_NONE, NX * NY);
    for (int32 Y = 0; Y < NY; ++Y)
    {
        for (int32 X = 0; X < NX; ++X)
        {
            const FVector2D Mid(0.5 * (Xs[X] + Xs[X + 1]), 0.5 * (Ys[Y] + Ys[Y + 1]));
            if (Take.ContainsByPredicate([&](const FRect& R) { return Inside(R, Mid); })) continue;
            Owner[Y * NX + X] = Add.IndexOfByPredicate([&](const FRect& R) { return Inside(R, Mid); });
        }
    }
    // Runs of one owner along each row, grown up while the row above holds the same run.
    TMap<FIntVector, int32> Open; // (from, to, owner) -> index in Out
    for (int32 Y = 0; Y < NY; ++Y)
    {
        TMap<FIntVector, int32> Next;
        for (int32 X = 0; X < NX;)
        {
            const int32 Who = Owner[Y * NX + X];
            if (Who == INDEX_NONE)
            {
                ++X;
                continue;
            }
            int32 To = X;
            while (To < NX && Owner[Y * NX + To] == Who) ++To;
            const FIntVector Run(X, To, Who);
            const int32* Prior = Open.Find(Run);
            const int32 Index = Prior ? *Prior : Out.Add(TPair<FRect, int32>(FRect{FVector2D(Xs[X], Ys[Y]), FVector2D(Xs[To], Ys[Y + 1])}, Who));
            Out[Index].Key.Max.Y = Ys[Y + 1];
            Next.Add(Run, Index);
            X = To;
        }
        Open = MoveTemp(Next);
    }
    return Out;
}

TArray<FRect> Subtract(const FRect& Rect, const TArray<FRect>& Holes)
{
    TArray<FRect> Out;
    for (const TPair<FRect, int32>& Part : Region({Rect}, Holes)) Out.Add(Part.Key);
    return Out;
}

void LaySlabs(const FPlan& Plan, TArray<FPiece>& Out)
{
    const double T = Plan.Thickness, Half = 0.5 * T;
    const FVector2D At(Plan.Origin);
    const int32 Storeys = Plan.Heights.Num();
    // Per storey: its rooms grown half a wall (and their indices), and the stairwells cut from its floor.
    TArray<TArray<FRect>> Grown, Wells;
    TArray<TArray<int32>> Index;
    Grown.SetNum(Storeys + 1);
    Wells.SetNum(Storeys + 1);
    Index.SetNum(Storeys + 1);
    for (int32 R = 0; R < Plan.Rooms.Num(); ++R)
    {
        const FRoom& Room = Plan.Rooms[R];
        Grown[Room.Storey].Add(Room.Rect.Grown(Half));
        Index[Room.Storey].Add(R);
    }
    for (const FStair& S : Plan.Stairs)
    {
        const FVector2D Up = S.Dir == 0 ? FVector2D(1, 0) : S.Dir == 1 ? FVector2D(-1, 0) : S.Dir == 2 ? FVector2D(0, 1) : FVector2D(0, -1);
        const FVector2D Across(-Up.Y, Up.X), End = S.At + Up * S.Length;
        const FVector2D A = S.At - Across * (0.5 * S.Width), B = End + Across * (0.5 * S.Width);
        Wells[Plan.Rooms[S.To].Storey].Add(FRect{FVector2D::Min(A, B), FVector2D::Max(A, B)});
    }
    const auto Emit = [&](const TArray<TPair<FRect, int32>>& Parts, EKind Kind, int32 Storey, const TArray<int32>& Rooms, double Bottom, double Top)
    {
        for (const TPair<FRect, int32>& Part : Parts)
        {
            // A strip of floor no wider than a wall (left where a stairwell meets a wall) is that wall's footing, not
            // floor a room stands on: it is laid as wall, so every floor piece is room floor.
            const bool bFooting = Kind == EKind::Floor && FMath::Min(Part.Key.Size().X, Part.Key.Size().Y) <= T + 0.01;
            Out.Add(Slab(bFooting ? EKind::Wall : Kind, Storey, bFooting || !Rooms.IsValidIndex(Part.Value) ? INDEX_NONE : Rooms[Part.Value], FRect{Part.Key.Min + At, Part.Key.Max + At}, Bottom, Top));
        }
    };
    for (int32 K = 0; K < Storeys; ++K)
    {
        const double Floor = Plan.Elevation(K), Next = Plan.Elevation(K + 1);
        Emit(Region(Grown[K], Wells[K]), EKind::Floor, K, Index[K], Floor - T, Floor);
        const TArray<TPair<FRect, int32>> Ceilings = Region(Grown[K], Grown[K + 1]);
        Emit(Ceilings, EKind::Ceiling, K, Index[K], Next - T, Next);
        if (!Plan.bRoof || Ceilings.Num() == 0) continue;
        // The roof: each ceiling grown by the eaves, short of the storey above.
        TArray<FRect> Eaved;
        TArray<int32> Owners;
        for (const TPair<FRect, int32>& Part : Ceilings)
        {
            Eaved.Add(Part.Key.Grown(Plan.Eaves));
            Owners.Add(Index[K].IsValidIndex(Part.Value) ? Index[K][Part.Value] : INDEX_NONE);
        }
        Emit(Region(Eaved, Grown[K + 1]), EKind::Roof, K, Owners, Next, Next + Plan.RoofThickness);
    }
}
} // namespace McpFloorPlan

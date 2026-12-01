// Copyright (c) 2025 EngineWire Contributors
//
// relation(k) in compile_interior's CP-SAT model (McpInteriorModelPrivate.h), each a literal assumed true:
//   near    the gaps along x and y, whose sum bounds the Euclidean gap, within N; their sum is a soft cost;
//   facing  the line ahead of its centre meets the other's box a centimetre inside its edges, and the other's centre
//           lies within its Degrees of its front, 45 unless asked (it points at the other, not past a corner of it; 90:
//           anywhere its line ahead meets it), as linear rows at
//           each turn, in doubled cm so the centres are whole; how far that line runs off the other's centre is a soft
//           cost (Aim then turns it to point straight at it).
// And the symmetry of interchangeable items broken: each class laid in one order of its corners.
#include "Domains/Environment/Interiors/McpInteriorModelPrivate.h"

namespace McpInterior
{
void AddRelations(FBuilt& B, const FLayoutSpec& Spec)
{
    using McpCpSat::FExpr;
    McpCpSat::FModel& M = B.M;
    const int32 Span = 2 * FMath::Max(B.W, B.D);
    for (int32 K = 0; K < Spec.Relations.Num(); ++K)
    {
        const FRelation& Rel = Spec.Relations[K];
        const int32 L = M.NewBool(FString::Printf(TEXT("relation(%d)"), K));
        B.Rules.Add(FString::Printf(TEXT("relation(%d)"), K));
        B.RuleLiterals.Add(L);
        const int32 A = Rel.Subject, O = Rel.Object;
        if (Rel.Kind == TEXT("near"))
        {
            // gx and gy are at least the gaps along x and y; gx + gy, at least the Euclidean gap, is held within N.
            const int32 Gx = M.NewInt(0, B.W), Gy = M.NewInt(0, B.D);
            for (const TPair<int32, int32>& Pair : {TPair<int32, int32>(A, O), TPair<int32, int32>(O, A)})
            {
                FExpr Rx = FExpr::Var(Gx).Add(B.X[Pair.Value], -1).Add(B.X[Pair.Key], 1);
                FExpr Ry = FExpr::Var(Gy).Add(B.Y[Pair.Value], -1).Add(B.Y[Pair.Key], 1);
                for (int32 V = 0; V < B.Sx(Pair.Key).Vars.Num(); ++V) Rx.Add(B.Sx(Pair.Key).Vars[V], B.Sx(Pair.Key).Coeffs[V]);
                for (int32 V = 0; V < B.Sy(Pair.Key).Vars.Num(); ++V) Ry.Add(B.Sy(Pair.Key).Vars[V], B.Sy(Pair.Key).Coeffs[V]);
                Rx.Offset += B.Sx(Pair.Key).Offset;
                Ry.Offset += B.Sy(Pair.Key).Offset;
                M.Linear(Rx, 0, MAX_int32); // gx >= x_other - (x_this + sx_this)
                M.Linear(Ry, 0, MAX_int32);
            }
            M.Linear(FExpr::Var(Gx).Add(Gy, 1), 0, FMath::Max(0, FMath::FloorToInt(Rel.Within) - 1), {L});
            B.Cost.Add(Gx, 2).Add(Gy, 2);
            continue;
        }
        // facing: at turn q the line ahead of A's centre meets O's box. Across A's front its extent is its width b,
        // along it its depth a; the rows are in doubled cm so the centres are whole.
        const int32 Off = M.NewInt(0, Span);
        const int32 Depth = B.Size[A].X, Width = B.Size[A].Y;
        for (int32 Q = 0; Q < 4; ++Q)
        {
            const bool bOdd = Q % 2 == 1;
            const int32 LatA = bOdd ? B.X[A] : B.Y[A], LatO = bOdd ? B.X[O] : B.Y[O];
            const int32 AheadA = bOdd ? B.Y[A] : B.X[A], AheadO = bOdd ? B.Y[O] : B.X[O];
            const FExpr SLat = bOdd ? B.Sx(O) : B.Sy(O), SAhead = bOdd ? B.Sy(O) : B.Sx(O);
            const auto Scaled = [](FExpr E, const FExpr& S, int64 By) {
                for (int32 V = 0; V < S.Vars.Num(); ++V) E.Add(S.Vars[V], S.Coeffs[V] * By);
                E.Offset += S.Offset * By;
                return E;
            };
            const TArray<int32> When{B.R[A][Q], L};
            // A centimetre inside its edges: a line along an edge only grazes it, and reads as not facing it.
            FExpr Low = FExpr::Var(LatA, 2).Add(LatO, -2);
            Low.Offset = Width;
            M.Linear(Low, 2, MAX_int32, When); // 2 lat_O + 2 <= 2 lat_A + b
            FExpr High = Scaled(FExpr::Var(LatO, 2).Add(LatA, -2), SLat, 2);
            High.Offset -= Width;
            M.Linear(High, 2, MAX_int32, When); // 2 lat_A + b <= 2 lat_O + 2 s_O - 2
            FExpr Ahead = Q < 2 ? Scaled(FExpr::Var(AheadO, 2).Add(AheadA, -2), SAhead, 2) : FExpr::Var(AheadA, 2).Add(AheadO, -2);
            Ahead.Offset += Q < 2 ? -Depth : Depth;
            M.Linear(Ahead, 1, MAX_int32, When); // O lies ahead of A's centre
            // Off: how far A's centre line is from O's, the soft side of facing.
            FExpr Mid = Scaled(FExpr::Var(LatA, 2).Add(LatO, -2), SLat, -1);
            Mid.Offset += Width;
            // Within 45 degrees: O's centre no further off A's centre line than it is ahead of A's centre.
            FExpr Fore = Q < 2 ? Scaled(FExpr::Var(AheadO, 2).Add(AheadA, -2), SAhead, 1) : Scaled(FExpr::Var(AheadA, 2).Add(AheadO, -2), SAhead, -1);
            Fore.Offset += Q < 2 ? -Depth : Depth;
            if (Rel.Degrees < 90.0)
            {
                // Within Degrees: O's centre no further off A's centre line than tan(Degrees) times as far ahead, in 64ths.
                const int64 Tan = FMath::Max<int64>(1, FMath::RoundToInt64(64.0 * FMath::Tan(FMath::DegreesToRadians(FMath::Max(1.0, Rel.Degrees)))));
                const FExpr Ahead64 = Scaled(FExpr(), Fore, Tan);
                M.Linear(Scaled(Ahead64, Mid, -64), 0, MAX_int32, When);
                M.Linear(Scaled(Ahead64, Mid, 64), 0, MAX_int32, When);
            }
            M.Linear(Scaled(FExpr::Var(Off), Mid, -1), 0, MAX_int32, When);
            M.Linear(Scaled(FExpr::Var(Off), Mid, 1), 0, MAX_int32, When);
        }
        B.Cost.Add(Off, 1);
    }
}
namespace
{
// Whether swapping items I and J maps the relations onto themselves (the swap is an automorphism of the model).
bool SwapKeeps(const FLayoutSpec& Spec, int32 I, int32 J)
{
    const auto Swap = [&](int32 K) { return K == I ? J : K == J ? I : K; };
    for (const FRelation& Rel : Spec.Relations)
    {
        if (!Spec.Relations.ContainsByPredicate([&](const FRelation& Other) {
                return Other.Kind == Rel.Kind && Other.Within == Rel.Within && Other.Subject == Swap(Rel.Subject) && Other.Object == Swap(Rel.Object);
            }))
        {
            return false;
        }
    }
    return true;
}
} // namespace

void BreakSymmetry(FBuilt& B, const FLayoutSpec& Spec)
{
    using McpCpSat::FExpr;
    // Classes of interchangeable items: alike, and every swap within the class keeps the relations. Transpositions of a
    // class generate all its permutations, so any one order of its members' corners keeps a layout of every class.
    TArray<int32> Class;
    Class.Init(INDEX_NONE, Spec.Items.Num());
    for (int32 J = 0; J < Spec.Items.Num(); ++J)
    {
        const FItem& Item = Spec.Items[J];
        for (int32 I = 0; I < J && Class[J] == INDEX_NONE; ++I)
        {
            const FItem& Other = Spec.Items[I];
            if (Class[I] == I && Other.Half.Equals(Item.Half, 0.01) && Other.Place == Item.Place && Other.bFront == Item.bFront && Other.Look == Item.Look && !Item.Look.IsEmpty() && SwapKeeps(Spec, I, J))
            {
                Class[J] = I;
            }
        }
        if (Class[J] == INDEX_NONE) Class[J] = J;
    }
    // Two such items never share a corner (their boxes would overlap), so the order is strict: corner x major, y minor.
    const int64 Key = B.D + 1;
    for (int32 J = 0; J < Class.Num(); ++J)
    {
        int32 Prior = INDEX_NONE;
        for (int32 I = J - 1; I >= 0 && Prior == INDEX_NONE; --I)
        {
            if (Class[I] == Class[J]) Prior = I;
        }
        if (Prior == INDEX_NONE) continue;
        FExpr Order = FExpr::Var(B.X[J], Key).Add(B.Y[J], 1).Add(B.X[Prior], -Key).Add(B.Y[Prior], -1);
        B.M.Linear(Order, 1, MAX_int64);
        ++B.SymmetryOrders;
    }
}
} // namespace McpInterior

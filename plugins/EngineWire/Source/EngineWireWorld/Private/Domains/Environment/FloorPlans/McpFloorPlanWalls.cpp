// Copyright (c) 2025 EngineWire Contributors
//
// compile_floor_plan's walls and openings (McpFloorPlan.h). Every room edge of a storey lies on a wall line (an x or a y
// where an edge runs); the edges on one line are merged, so a wall two rooms share is built once. Walls along x own the
// corners (grown half a wall past an end another wall meets there); walls along y stop at their faces, and are cut where
// a wall along x crosses them. Each opening is put in the wall its rooms share (or the outer part of its room's side),
// a wall's thickness clear of either end, and the wall is cut round it: full height beside it, a lintel over it, a sill
// under a window.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

namespace McpFloorPlan
{
namespace
{
constexpr double Tol = 0.5;

struct FLine
{
    int32 Axis = 0;     // 0: the wall runs along x at y = At; 1: along y at x = At
    double At = 0.0;
    TArray<FVector2D> Spans; // merged, sorted
};

// The edges of a storey's rooms on their lines, merged.
TArray<FLine> Lines(const FPlan& Plan, int32 Storey)
{
    TArray<FLine> Out;
    const auto Add = [&](int32 Axis, double At, double Lo, double Hi)
    {
        FLine* Line = Out.FindByPredicate([&](const FLine& L) { return L.Axis == Axis && FMath::Abs(L.At - At) < Tol; });
        if (!Line)
        {
            Line = &Out.AddDefaulted_GetRef();
            Line->Axis = Axis;
            Line->At = At;
        }
        Line->Spans.Add(FVector2D(Lo, Hi));
    };
    for (const FRoom& Room : Plan.Rooms)
    {
        if (Room.Storey != Storey) continue;
        const FRect& R = Room.Rect;
        Add(0, R.Min.Y, R.Min.X, R.Max.X);
        Add(0, R.Max.Y, R.Min.X, R.Max.X);
        Add(1, R.Min.X, R.Min.Y, R.Max.Y);
        Add(1, R.Max.X, R.Min.Y, R.Max.Y);
    }
    for (FLine& Line : Out)
    {
        Line.Spans.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
        TArray<FVector2D> Merged;
        for (const FVector2D& S : Line.Spans)
        {
            if (Merged.Num() > 0 && S.X <= Merged.Last().Y + Tol) Merged.Last().Y = FMath::Max(Merged.Last().Y, S.Y);
            else Merged.Add(S);
        }
        Line.Spans = MoveTemp(Merged);
    }
    return Out;
}

// How a line of the other axis standing at Along (on this line) meets this line at At: 0 not, 1 it ends there, 2 it
// passes through.
int32 Meets(const TArray<FLine>& All, int32 Axis, double At, double Along)
{
    int32 Best = 0;
    for (const FLine& L : All)
    {
        if (L.Axis == Axis || FMath::Abs(L.At - Along) > Tol) continue;
        for (const FVector2D& S : L.Spans)
        {
            if (At > S.X + Tol && At < S.Y - Tol) return 2;
            if (FMath::Abs(At - S.X) <= Tol || FMath::Abs(At - S.Y) <= Tol) Best = 1;
        }
    }
    return Best;
}

// The outer parts of a room's side: the side less what other rooms of its storey share of it.
TArray<FVector2D> OuterRuns(const FPlan& Plan, int32 RoomIndex, int32 Side)
{
    const FRoom& Room = Plan.Rooms[RoomIndex];
    const bool bAlongX = Side >= 2;
    const double At = Side == 0 ? Room.Rect.Max.X : Side == 1 ? Room.Rect.Min.X : Side == 2 ? Room.Rect.Max.Y : Room.Rect.Min.Y;
    TArray<FVector2D> Runs{bAlongX ? FVector2D(Room.Rect.Min.X, Room.Rect.Max.X) : FVector2D(Room.Rect.Min.Y, Room.Rect.Max.Y)};
    for (int32 O = 0; O < Plan.Rooms.Num(); ++O)
    {
        const FRoom& Other = Plan.Rooms[O];
        if (O == RoomIndex || Other.Storey != Room.Storey) continue;
        const double Near = Side == 0 ? Other.Rect.Min.X : Side == 1 ? Other.Rect.Max.X : Side == 2 ? Other.Rect.Min.Y : Other.Rect.Max.Y;
        if (FMath::Abs(Near - At) > Tol) continue;
        const FVector2D Cut = bAlongX ? FVector2D(Other.Rect.Min.X, Other.Rect.Max.X) : FVector2D(Other.Rect.Min.Y, Other.Rect.Max.Y);
        TArray<FVector2D> Left;
        for (const FVector2D& Run : Runs)
        {
            if (Cut.X > Run.X + Tol) Left.Add(FVector2D(Run.X, FMath::Min(Run.Y, Cut.X)));
            if (Cut.Y < Run.Y - Tol) Left.Add(FVector2D(FMath::Max(Run.X, Cut.Y), Run.Y));
        }
        Runs = MoveTemp(Left);
    }
    Runs.RemoveAll([](const FVector2D& R) { return R.Y - R.X <= Tol; });
    return Runs;
}

FPiece WallBox(const FPlan& Plan, int32 Storey, int32 Axis, double At, double Lo, double Hi, double Bottom, double Top)
{
    FPiece Out;
    Out.Kind = EKind::Wall;
    Out.Storey = Storey;
    const double Half = 0.5 * Plan.Thickness, Base = Plan.Elevation(Storey);
    const FVector2D Mid = Axis == 0 ? FVector2D(0.5 * (Lo + Hi), At) : FVector2D(At, 0.5 * (Lo + Hi));
    Out.Center = FVector(FVector2D(Plan.Origin) + Mid, Base + 0.5 * (Bottom + Top));
    Out.Size = Axis == 0 ? FVector(Hi - Lo, 2.0 * Half, Top - Bottom) : FVector(2.0 * Half, Hi - Lo, Top - Bottom);
    return Out;
}
} // namespace

bool PlaceOpenings(FPlan& Plan, FString& Why)
{
    const double T = Plan.Thickness;
    for (int32 Index = 0; Index < Plan.Openings.Num(); ++Index)
    {
        FOpening& O = Plan.Openings[Index];
        const FRoom& A = Plan.Rooms[O.A];
        TArray<FVector2D> Runs;
        if (O.B != INDEX_NONE)
        {
            const FRect &Ra = A.Rect, &Rb = Plan.Rooms[O.B].Rect;
            const FVector2D OverX(FMath::Max(Ra.Min.X, Rb.Min.X), FMath::Min(Ra.Max.X, Rb.Max.X)), OverY(FMath::Max(Ra.Min.Y, Rb.Min.Y), FMath::Min(Ra.Max.Y, Rb.Max.Y));
            if (FMath::Abs(Ra.Max.X - Rb.Min.X) < Tol || FMath::Abs(Ra.Min.X - Rb.Max.X) < Tol)
            {
                O.Axis = 1;
                O.Line = FMath::Abs(Ra.Max.X - Rb.Min.X) < Tol ? Ra.Max.X : Ra.Min.X;
                Runs.Add(OverY);
            }
            else if (FMath::Abs(Ra.Max.Y - Rb.Min.Y) < Tol || FMath::Abs(Ra.Min.Y - Rb.Max.Y) < Tol)
            {
                O.Axis = 0;
                O.Line = FMath::Abs(Ra.Max.Y - Rb.Min.Y) < Tol ? Ra.Max.Y : Ra.Min.Y;
                Runs.Add(OverX);
            }
            Runs.RemoveAll([](const FVector2D& R) { return R.Y - R.X <= Tol; });
        }
        else
        {
            O.Axis = O.Side >= 2 ? 0 : 1;
            O.Line = O.Side == 0 ? A.Rect.Max.X : O.Side == 1 ? A.Rect.Min.X : O.Side == 2 ? A.Rect.Max.Y : A.Rect.Min.Y;
            Runs = OuterRuns(Plan, O.A, O.Side);
        }
        const FString Where = O.B != INDEX_NONE ? FString::Printf(TEXT("between '%s' and '%s'"), *A.Name, *Plan.Rooms[O.B].Name)
                                                : FString::Printf(TEXT("in the %s outer wall of '%s'"), O.Side == 0 ? TEXT("+X") : O.Side == 1 ? TEXT("-X") : O.Side == 2 ? TEXT("+Y") : TEXT("-Y"), *A.Name);
        if (Runs.Num() == 0)
        {
            Why = FString::Printf(TEXT("openings[%d] %s: %s"), Index, *Where, O.B != INDEX_NONE ? TEXT("the rooms share no wall") : TEXT("that side is all shared with other rooms"));
            return false;
        }
        // The run it asks for (alongCm from its start), else the longest; a wall's thickness kept at either end.
        Runs.Sort([](const FVector2D& L, const FVector2D& R) { return L.Y - L.X > R.Y - R.X; });
        const FVector2D Run = Runs[0];
        const double Centre = O.Along >= 0.0 ? Run.X + O.Along : 0.5 * (Run.X + Run.Y);
        O.Lo = Centre - 0.5 * O.Width;
        O.Hi = Centre + 0.5 * O.Width;
        if (O.Lo < Run.X + T - Tol || O.Hi > Run.Y - T + Tol)
        {
            Why = FString::Printf(TEXT("openings[%d] %s: %.0f cm wide needs %.0f cm of wall there, and the wall is %.0f cm"), Index, *Where, O.Width, O.Width + 2.0 * T, Run.Y - Run.X);
            return false;
        }
        for (int32 Other = 0; Other < Index; ++Other)
        {
            const FOpening& P = Plan.Openings[Other];
            if (Plan.Rooms[P.A].Storey == A.Storey && P.Axis == O.Axis && FMath::Abs(P.Line - O.Line) < Tol && P.Lo < O.Hi + T && O.Lo < P.Hi + T)
            {
                Why = FString::Printf(TEXT("openings[%d] %s comes within a wall's thickness of openings[%d]"), Index, *Where, Other);
                return false;
            }
        }
    }
    return true;
}

void LayWalls(const FPlan& Plan, TArray<FPiece>& Out)
{
    const double Half = 0.5 * Plan.Thickness;
    for (int32 K = 0; K < Plan.Heights.Num(); ++K)
    {
        const double Top = Plan.Heights[K] - Plan.Thickness;
        const TArray<FLine> All = Lines(Plan, K);
        for (const FLine& Line : All)
        {
            for (const FVector2D& Span : Line.Spans)
            {
                // The span's pieces between the walls that cross it (a wall along y is cut where one along x crosses).
                TArray<FVector2D> Parts;
                double From = Span.X;
                if (Line.Axis == 1)
                {
                    TArray<double> Crossings;
                    for (const FLine& L : All)
                    {
                        if (L.Axis == 0 && L.At > Span.X + Tol && L.At < Span.Y - Tol && Meets(All, 1, Line.At, L.At) == 2) Crossings.Add(L.At);
                    }
                    Crossings.Sort();
                    for (const double C : Crossings)
                    {
                        Parts.Add(FVector2D(From, C - Half));
                        From = C + Half;
                    }
                }
                Parts.Add(FVector2D(From, Span.Y));
                if (Line.Axis == 1)
                {
                    // Stop short of a wall along x met at either end.
                    if (Meets(All, 1, Line.At, Span.X) > 0) Parts[0].X += Half;
                    if (Meets(All, 1, Line.At, Span.Y) > 0) Parts.Last().Y -= Half;
                }
                else
                {
                    // Own a corner (a wall along y ends there); stop at a wall along y that passes through.
                    const int32 Lo = Meets(All, 0, Line.At, Span.X), Hi = Meets(All, 0, Line.At, Span.Y);
                    Parts[0].X += Lo == 1 ? -Half : Lo == 2 ? Half : 0.0;
                    Parts.Last().Y += Hi == 1 ? Half : Hi == 2 ? -Half : 0.0;
                }
                for (const FVector2D& Part : Parts)
                {
                    // Cut at each opening in it: between its edges the wall stands only above and below it.
                    TArray<const FOpening*> Here;
                    TArray<double> Breaks{Part.X, Part.Y};
                    for (const FOpening& O : Plan.Openings)
                    {
                        if (Plan.Rooms[O.A].Storey != K || O.Axis != Line.Axis || FMath::Abs(O.Line - Line.At) > Tol || O.Hi <= Part.X || O.Lo >= Part.Y) continue;
                        Here.Add(&O);
                        Breaks.Append({FMath::Max(O.Lo, Part.X), FMath::Min(O.Hi, Part.Y)});
                    }
                    Breaks.Sort();
                    for (int32 B = 0; B + 1 < Breaks.Num(); ++B)
                    {
                        const double Lo = Breaks[B], Hi = Breaks[B + 1], Mid = 0.5 * (Lo + Hi);
                        if (Hi - Lo <= Tol) continue;
                        double Bottom = 0.0;
                        for (const FOpening* O : Here)
                        {
                            if (Mid <= O->Lo || Mid >= O->Hi) continue;
                            if (O->Sill > Tol) Out.Add(WallBox(Plan, K, Line.Axis, Line.At, Lo, Hi, Bottom, O->Sill));
                            Bottom = O->Sill + O->Height;
                        }
                        if (Top - Bottom > Tol) Out.Add(WallBox(Plan, K, Line.Axis, Line.At, Lo, Hi, Bottom, Top));
                    }
                }
            }
        }
    }
}
} // namespace McpFloorPlan

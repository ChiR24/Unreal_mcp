// Copyright (c) 2025 EngineWire Contributors
//
// compile_floor_plan's stairs and ramps (McpFloorPlan.h). A flight climbs one storey in a straight run: stairs in steps
// no higher than stepRiseCm and treadCm deep (each step a solid block from the floor, so a nav agent climbs them as steps),
// a ramp as one slab at slopeDeg. The run and a landing a flight wide at its foot lie in the lower room, the run and a
// landing at its head in the upper room (so its stairwell is cut from that room's floor alone), clear of the doors of
// both rooms, of other flights and of stairwells cut from the lower floor, and each of the two rooms must stay joined:
// its floor less its flights and stairwells, kept where nothing is nearer than half the agent's passage (a configuration
// space on a 10 cm grid), must link every door and every landing in it. Where none is given, every place on a 10 cm grid
// and each way up is tried, nearest a wall first (along its side, then behind its foot), and the first that joins is taken,
// slid onto the wall beside it when the grid left a strip too thin to stand on.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

namespace McpFloorPlan
{
namespace
{
constexpr double DoorDepth = 100.0; // floor kept clear inside a door

FVector2D UpOf(int32 Dir) { return Dir == 0 ? FVector2D(1, 0) : Dir == 1 ? FVector2D(-1, 0) : Dir == 2 ? FVector2D(0, 1) : FVector2D(0, -1); }

double Rise(const FPlan& Plan, const FStair& S) { return Plan.Heights[Plan.Rooms[S.From].Storey]; }

double RunLength(const FPlan& Plan, const FStair& S)
{
    const double H = Rise(Plan, S);
    return S.bRamp ? H / FMath::Tan(FMath::DegreesToRadians(S.SlopeDeg)) : FMath::CeilToDouble(H / Plan.StepRise - 1e-6) * Plan.Tread;
}

// The rectangle from From going Length along Up, Width across it.
FRect Band(const FVector2D& From, const FVector2D& Up, double Length, double Width)
{
    const FVector2D Across(-Up.Y, Up.X), A = From - Across * (0.5 * Width), B = From + Up * Length + Across * (0.5 * Width);
    return FRect{FVector2D::Min(A, B), FVector2D::Max(A, B)};
}

// The floor kept clear inside each door of a room.
TArray<FRect> DoorZones(const FPlan& Plan, int32 Room)
{
    TArray<FRect> Out;
    const FRect& R = Plan.Rooms[Room].Rect;
    for (const FOpening& O : Plan.Openings)
    {
        if (O.bWindow || (O.A != Room && O.B != Room)) continue;
        // Into the room from its wall: the side of the line the room's middle is on.
        const double Mid = O.Axis == 0 ? 0.5 * (R.Min.Y + R.Max.Y) : 0.5 * (R.Min.X + R.Max.X);
        const double In = Mid > O.Line ? 1.0 : -1.0;
        const FVector2D A = O.Axis == 0 ? FVector2D(O.Lo, O.Line) : FVector2D(O.Line, O.Lo);
        const FVector2D B = O.Axis == 0 ? FVector2D(O.Hi, O.Line + In * DoorDepth) : FVector2D(O.Line + In * DoorDepth, O.Hi);
        Out.Add(FRect{FVector2D::Min(A, B), FVector2D::Max(A, B)});
    }
    return Out;
}

// Why the flight does not fit where it stands (empty when it does).
FString Misfit(const FPlan& Plan, const FStair& S, const TArray<FRect>& Taken)
{
    const FVector2D Up = UpOf(S.Dir);
    const double Land = FMath::Max(100.0, S.Width), Half = 0.5 * Plan.Thickness;
    const FRect Lower = Plan.Rooms[S.From].Rect.Grown(-Half), Upper = Plan.Rooms[S.To].Rect.Grown(-Half);
    const FRect Foot = Band(S.At - Up * Land, Up, Land, S.Width), Run = Band(S.At, Up, S.Length, S.Width), Head = Band(S.At + Up * S.Length, Up, Land, S.Width);
    if (!Lower.Contains(Foot) || !Lower.Contains(Run)) return TEXT("the flight and its foot landing must lie in the lower room");
    if (!Upper.Contains(Run) || !Upper.Contains(Head)) return TEXT("the flight and its head landing must lie under the upper room");
    for (const FRect& Zone : DoorZones(Plan, S.From))
    {
        if (Zone.Overlaps(Run)) return TEXT("the flight stands in front of a door of the lower room");
    }
    for (const FRect& Zone : DoorZones(Plan, S.To))
    {
        if (Zone.Overlaps(Run) || Zone.Overlaps(Head)) return TEXT("its stairwell or head landing is in front of a door of the upper room");
    }
    for (const FRect& Other : Taken)
    {
        if (Other.Overlaps(Run) || Other.Overlaps(Foot) || Other.Overlaps(Head)) return TEXT("it meets another flight or a stairwell");
    }
    return FString();
}
// Whether Room's floor still links its doors and the landings of the flights in it for an agent that needs
// Plan.Passage clear: a 10 cm cell is free when no flight standing in the room (or stairwell cut from it) and no wall is
// nearer its centre than half the passage; the free cells are flood-filled from one door or landing, which must reach all.
bool Joined(const FPlan& Plan, int32 Room, const TArray<const FStair*>& Flights)
{
    TArray<FRect> Blocks, Ports = DoorZones(Plan, Room);
    for (const FStair* S : Flights)
    {
        if (S->From != Room && S->To != Room) continue;
        const FVector2D Up = UpOf(S->Dir);
        const double Land = FMath::Max(100.0, S->Width);
        Blocks.Add(Band(S->At, Up, S->Length, S->Width));
        Ports.Add(S->From == Room ? Band(S->At - Up * Land, Up, Land, S->Width) : Band(S->At + Up * S->Length, Up, Land, S->Width));
    }
    if (Plan.Passage <= 0.0 || Ports.Num() < 2) return true;
    const double Cell = 10.0, Keep = 0.5 * Plan.Passage;
    const FRect R = Plan.Rooms[Room].Rect.Grown(-0.5 * Plan.Thickness), Walk = R.Grown(-Keep);
    const int32 NX = FMath::Max(1, FMath::FloorToInt32(R.Size().X / Cell)), NY = FMath::Max(1, FMath::FloorToInt32(R.Size().Y / Cell));
    const auto Centre = [&](int32 I) { return R.Min + FVector2D((I % NX + 0.5) * Cell, (I / NX + 0.5) * Cell); };
    const auto Within = [](const FRect& B, const FVector2D& C) { return FMath::Max3(B.Min.X - C.X, 0.0, C.X - B.Max.X) == 0.0 && FMath::Max3(B.Min.Y - C.Y, 0.0, C.Y - B.Max.Y) == 0.0; };
    TArray<uint8> State; // 0 blocked, 1 free, 2 reached
    State.Init(0, NX * NY);
    for (int32 I = 0; I < NX * NY; ++I)
    {
        const FVector2D C = Centre(I);
        State[I] = Within(Walk, C) && !Blocks.ContainsByPredicate([&](const FRect& B) { return FVector2D(FMath::Max3(B.Min.X - C.X, 0.0, C.X - B.Max.X), FMath::Max3(B.Min.Y - C.Y, 0.0, C.Y - B.Max.Y)).Size() < Keep; }) ? 1 : 0;
    }
    TArray<int32> Queue;
    for (int32 I = 0; I < NX * NY; ++I)
    {
        if (State[I] == 1 && Within(Ports[0], Centre(I))) { State[I] = 2; Queue.Add(I); }
    }
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const int32 I = Queue[Head], X = I % NX, Y = I / NX;
        for (const int32 J : {X > 0 ? I - 1 : -1, X + 1 < NX ? I + 1 : -1, Y > 0 ? I - NX : -1, Y + 1 < NY ? I + NX : -1})
        {
            if (J >= 0 && State[J] == 1) { State[J] = 2; Queue.Add(J); }
        }
    }
    for (const FRect& Port : Ports)
    {
        bool bReached = false;
        for (int32 I = 0; I < NX * NY && !bReached; ++I) bReached = State[I] == 2 && Within(Port, Centre(I));
        if (!bReached) return false;
    }
    return true;
}
} // namespace

bool PlaceStairs(FPlan& Plan, FString& Why)
{
    // Per storey: what flights already take of its floor, and the stairwells cut from it.
    TArray<TArray<FRect>> Taken;
    Taken.SetNum(Plan.Heights.Num() + 1);
    TArray<const FStair*> Flights; // those placed so far
    for (int32 Index = 0; Index < Plan.Stairs.Num(); ++Index)
    {
        FStair& S = Plan.Stairs[Index];
        S.Length = RunLength(Plan, S);
        const int32 K = Plan.Rooms[S.From].Storey;
        TArray<FRect> Near = Taken[K];
        Near.Append(Taken[K + 1]);
        const FString Name = FString::Printf(TEXT("stairs[%d] from '%s' to '%s'"), Index, *Plan.Rooms[S.From].Name, *Plan.Rooms[S.To].Name);
        if (S.bPlaced)
        {
            const FString Wrong = Misfit(Plan, S, Near);
            if (!Wrong.IsEmpty())
            {
                Why = FString::Printf(TEXT("%s at the place given: %s."), *Name, *Wrong);
                return false;
            }
            Flights.Add(&S);
            const int32 Cut = !Joined(Plan, S.From, Flights) ? S.From : !Joined(Plan, S.To, Flights) ? S.To : INDEX_NONE;
            if (Cut != INDEX_NONE)
            {
                Why = FString::Printf(TEXT("%s at the place given cuts '%s' apart: its doors and landings are no longer joined by a %.0f cm passage."), *Name, *Plan.Rooms[Cut].Name, Plan.Passage);
                return false;
            }
        }
        else
        {
            const FRect Lower = Plan.Rooms[S.From].Rect.Grown(-0.5 * Plan.Thickness);
            const FRect Upper = Plan.Rooms[S.To].Rect.Grown(-0.5 * Plan.Thickness);
            TArray<TTuple<double, FVector2D, int32>> Fits; // score, foot, way up
            FStair Try = S;
            // 10 cm steps, coarser in a big room so the search stays at most 200 x 200 feet a direction.
            const double Step = FMath::Max(10.0, (Lower.Max - Lower.Min).GetMax() / 200.0);
            for (int32 Dir = 0; Dir < 4; ++Dir)
            {
                Try.Dir = Dir;
                const FVector2D Up = UpOf(Dir), Across(-Up.Y, Up.X);
                for (double X = Lower.Min.X; X <= Lower.Max.X; X += Step)
                {
                    for (double Y = Lower.Min.Y; Y <= Lower.Max.Y; Y += Step)
                    {
                        Try.At = FVector2D(X, Y);
                        if (!Misfit(Plan, Try, Near).IsEmpty()) continue;
                        // Nearest a wall along its side, then the foot landing nearest the wall behind it.
                        const FRect Run = Band(Try.At, Up, Try.Length, Try.Width);
                        const double Side = FMath::Min(FMath::Min(Run.Min.X - FMath::Max(Lower.Min.X, Upper.Min.X), FMath::Min(Lower.Max.X, Upper.Max.X) - Run.Max.X) * FMath::Abs(Across.X)
                                                         + FMath::Min(Run.Min.Y - FMath::Max(Lower.Min.Y, Upper.Min.Y), FMath::Min(Lower.Max.Y, Upper.Max.Y) - Run.Max.Y) * FMath::Abs(Across.Y), 1e6);
                        const FRect Foot = Band(Try.At - Up * FMath::Max(100.0, Try.Width), Up, FMath::Max(100.0, Try.Width), Try.Width);
                        const double Back = Up.X > 0.5 ? Foot.Min.X - Lower.Min.X : Up.X < -0.5 ? Lower.Max.X - Foot.Max.X : Up.Y > 0.5 ? Foot.Min.Y - Lower.Min.Y : Lower.Max.Y - Foot.Max.Y;
                        Fits.Add(MakeTuple(Side + 0.01 * Back, Try.At, Dir));
                    }
                }
            }
            Fits.StableSort([](const TTuple<double, FVector2D, int32>& L, const TTuple<double, FVector2D, int32>& R) { return L.Get<0>() < R.Get<0>(); });
            Flights.Add(&S);
            const TTuple<double, FVector2D, int32>* Chosen = Fits.FindByPredicate([&](const TTuple<double, FVector2D, int32>& Fit) {
                S.At = Fit.Get<1>();
                S.Dir = Fit.Get<2>();
                return Joined(Plan, S.From, Flights) && Joined(Plan, S.To, Flights);
            });
            if (!Chosen)
            {
                Why = FString::Printf(TEXT("%s: a %s %.0f cm wide needs a %.0f cm run with a %.0f cm landing at each end, inside both rooms, clear of their doors and leaving each room joined by a %.0f cm passage, and no such place is free (%d places fit but cut a room off)."),
                                      *Name, S.bRamp ? TEXT("ramp") : TEXT("flight"), S.Width, S.Length, FMath::Max(100.0, S.Width), Plan.Passage, Fits.Num());
                return false;
            }
            // A flight short of the wall beside it leaves a strip of floor too thin to stand on (the grid's 10 cm, or a
            // landing's width): it is slid across onto that wall where it still fits and both rooms stay joined.
            const FVector2D Across(-UpOf(S.Dir).Y, UpOf(S.Dir).X);
            const FRect Run = Band(S.At, UpOf(S.Dir), S.Length, S.Width);
            const FVector2D Lo = FVector2D::Max(Lower.Min, Upper.Min), Hi = FVector2D::Min(Lower.Max, Upper.Max);
            const int32 Axis = FMath::Abs(Across.X) > 0.5 ? 0 : 1;
            for (const double Toward : {-1.0, 1.0})
            {
                const double Gap = Toward < 0.0 ? Run.Min[Axis] - Lo[Axis] : Hi[Axis] - Run.Max[Axis];
                if (Gap <= 0.01 || Gap >= FMath::Max(Plan.Passage, 100.0)) continue;
                const FVector2D Was = S.At;
                S.At[Axis] += Toward * Gap;
                if (Misfit(Plan, S, Near).IsEmpty() && Joined(Plan, S.From, Flights) && Joined(Plan, S.To, Flights)) break;
                S.At = Was;
            }
        }
        const FVector2D Up = UpOf(S.Dir);
        const double Land = FMath::Max(100.0, S.Width);
        Taken[K].Append({Band(S.At - Up * Land, Up, Land + S.Length, S.Width)});
        Taken[K + 1].Append({Band(S.At, Up, S.Length + Land, S.Width)});
    }
    return true;
}

void LayStairs(const FPlan& Plan, TArray<FPiece>& Out)
{
    for (const FStair& S : Plan.Stairs)
    {
        const int32 K = Plan.Rooms[S.From].Storey;
        const double Base = Plan.Elevation(K), H = Rise(Plan, S);
        const FVector2D Up = UpOf(S.Dir), At = FVector2D(Plan.Origin) + S.At;
        if (S.bRamp)
        {
            // One slab whose top runs from the lower floor at its foot to the upper floor at its head.
            const double Pitch = FMath::Atan2(H, S.Length), Slab = Plan.Thickness;
            const FVector TopMid(At + Up * (0.5 * S.Length), Base + 0.5 * H);
            const FVector Normal(-Up * FMath::Sin(Pitch), FMath::Cos(Pitch));
            FPiece& P = Out.AddDefaulted_GetRef();
            P.Kind = EKind::Stairs;
            P.Storey = K;
            P.Room = S.From;
            P.Center = TopMid - Normal * (0.5 * Slab);
            P.Size = FVector(FMath::Sqrt(S.Length * S.Length + H * H), S.Width, Slab);
            P.PitchDeg = FMath::RadiansToDegrees(Pitch);
            P.Dir = S.Dir;
            continue;
        }
        const int32 Steps = FMath::RoundToInt(S.Length / Plan.Tread);
        const double Riser = H / Steps;
        for (int32 Step = 1; Step <= Steps; ++Step)
        {
            const FRect R = Band(At + Up * ((Step - 1) * Plan.Tread), Up, Plan.Tread, S.Width);
            FPiece& P = Out.AddDefaulted_GetRef();
            P.Kind = EKind::Stairs;
            P.Storey = K;
            P.Room = S.From;
            P.Center = FVector(0.5 * (R.Min + R.Max), Base + 0.5 * Step * Riser);
            P.Size = FVector(R.Size(), Step * Riser);
        }
    }
}
} // namespace McpFloorPlan

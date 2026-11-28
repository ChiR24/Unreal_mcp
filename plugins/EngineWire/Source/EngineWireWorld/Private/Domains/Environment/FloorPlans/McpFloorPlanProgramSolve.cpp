// Copyright (c) 2025 EngineWire Contributors
// The room program laid by CP-SAT (McpFloorPlanProgram.h): the logic-based Benders loop that solves the model
// (McpFloorPlanProgramModel.cpp) and joins every room to the entrance through walls a door wide.
#include "Domains/Environment/FloorPlans/McpFloorPlanProgramModel.h"

#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"

namespace McpFloorPlan
{
namespace Program
{
namespace
{
// The length two laid rooms share along a wall, cells.
int32 Shared(const FIntRect& P, const FIntRect& Q)
{
    if (P.Max.X == Q.Min.X || Q.Max.X == P.Min.X) return FMath::Max(0, FMath::Min(P.Max.Y, Q.Max.Y) - FMath::Max(P.Min.Y, Q.Min.Y));
    if (P.Max.Y == Q.Min.Y || Q.Max.Y == P.Min.Y) return FMath::Max(0, FMath::Min(P.Max.X, Q.Max.X) - FMath::Max(P.Min.X, Q.Min.X));
    return 0;
}

// A pair asked a door, or the two rooms of a flight: joined whatever the layout.
bool Fixed(const FAsk& Ask, int32 I, int32 J)
{
    return Ask.Adjacent.Contains(FIntPoint(I, J)) || Ask.Adjacent.Contains(FIntPoint(J, I))
        || Ask.Stairs.ContainsByPredicate([&](const FAskStair& S) { return (S.From == I && S.To == J) || (S.From == J && S.To == I); });
}

// Rooms split into the parts that fixed joins hold together.
TArray<TArray<int32>> Components(const FAsk& Ask, const TArray<int32>& Rooms)
{
    TArray<TArray<int32>> Parts;
    TSet<int32> Seen;
    for (const int32 Start : Rooms)
    {
        if (Seen.Contains(Start)) continue;
        TArray<int32>& Part = Parts.AddDefaulted_GetRef();
        Part.Add(Start);
        Seen.Add(Start);
        for (int32 Head = 0; Head < Part.Num(); ++Head)
        {
            for (const int32 J : Rooms)
            {
                if (!Seen.Contains(J) && Fixed(Ask, Part[Head], J))
                {
                    Seen.Add(J);
                    Part.Add(J);
                }
            }
        }
    }
    return Parts;
}
} // namespace

double FAsk::Run(const FAskStair& S) const
{
    const double H = Heights[Rooms[S.From].Storey];
    return S.bRamp ? H / FMath::Tan(FMath::DegreesToRadians(S.SlopeDeg)) : (FMath::CeilToDouble(H / StepRise - 1e-6) + 1.0) * Tread;
}

FLaid Lay(const FAsk& Ask)
{
    FLaid Out;
    const double Began = FPlatformTime::Seconds();
    const int32 Wc = FMath::FloorToInt(Ask.Footprint.X / Ask.Grid + 1e-6), Hc = FMath::FloorToInt(Ask.Footprint.Y / Ask.Grid + 1e-6);
    const int32 Door = Ask.Cells(Ask.Door + 2.0 * Ask.Thickness);
    McpCpSat::FParams Params;
    Params.Seed = Ask.Seed;
    Params.Workers = FMath::Clamp(FPlatformMisc::NumberOfCoresIncludingHyperthreads(), 1, 8);
    TArray<TArray<int32>> Cuts;
    TArray<FIntRect> Hint;
    for (;;)
    {
        FBuild B = Build(Ask, Wc, Hc, Cuts, Hint);
        Params.Seconds = Began + Ask.Budget - FPlatformTime::Seconds();
        if (Params.Seconds < 0.05)
        {
            Out.Why = FString::Printf(TEXT("no layout joined every room within %.1f s (%d cuts)"), Ask.Budget, Out.Cuts);
            break;
        }
        const McpCpSat::FResult R = McpCpSat::Solve(B.M, Params);
        if (!R.HasSolution())
        {
            Out.bInfeasible = R.Status == McpCpSat::EStatus::Infeasible;
            Out.Why = Out.bInfeasible ? TEXT("the rooms cannot tile the footprint with every area, side, ratio, door, window and flight asked")
                                      : R.Status == McpCpSat::EStatus::Unknown ? FString::Printf(TEXT("no layout found within %.1f s"), Ask.Budget)
                                                                                : FString::Printf(TEXT("CP-SAT answered %s: %s"), McpCpSat::StatusName(R.Status), *R.Why);
            break;
        }
        Out.Rects.Reset();
        Out.OuterSide.Reset();
        for (int32 I = 0; I < B.R.Num(); ++I)
        {
            const FVars& V = B.R[I];
            Out.Rects.Add(FIntRect(R.Value(V.X), R.Value(V.Y), R.Value(V.X) + R.Value(V.W), R.Value(V.Y) + R.Value(V.H)));
            int32 Side = INDEX_NONE;
            for (int32 S = 3; S >= 0; --S) Side = R.True(B.Outer[I][S]) ? S : Side;
            if (I == Ask.Entrance)
            {
                Out.EntranceSide = INDEX_NONE;
                for (int32 S = 3; S >= 0; --S) Out.EntranceSide = R.True(B.Entry[S]) ? S : Out.EntranceSide;
                // The window on another outer side where it has one, else beside the door.
                for (int32 S = 3; S >= 0; --S) Side = S != Out.EntranceSide && R.True(B.Outer[I][S]) ? S : Side;
            }
            Out.OuterSide.Add(Side);
        }
        Hint = Out.Rects;
        // The doors: the pairs asked, then from the entrance out through walls a door wide (a flight joins its two).
        Out.Doors = Ask.Adjacent;
        TArray<bool> Joined;
        Joined.Init(false, Ask.Rooms.Num());
        TArray<int32> Queue = {Ask.Entrance};
        Joined[Ask.Entrance] = true;
        for (int32 Head = 0; Head < Queue.Num(); ++Head)
        {
            const int32 I = Queue[Head];
            for (int32 J = 0; J < Ask.Rooms.Num(); ++J)
            {
                if (Joined[J]) continue;
                const bool bFixed = Fixed(Ask, I, J), bWall = Ask.Rooms[J].Storey == Ask.Rooms[I].Storey && Shared(Out.Rects[I], Out.Rects[J]) >= Door;
                if (!bFixed && !bWall) continue;
                if (!bFixed) Out.Doors.Add(FIntPoint(I, J));
                Joined[J] = true;
                Queue.Add(J);
            }
        }
        // The cuts: the unjoined rooms as one set, and each of its parts the pairs and flights asked hold together.
        TArray<int32> Unjoined;
        for (int32 I = 0; I < Ask.Rooms.Num(); ++I)
        {
            if (!Joined[I]) Unjoined.Add(I);
        }
        int32 Added = 0;
        if (Unjoined.Num() > 0)
        {
            Cuts.Add(Unjoined);
            ++Added;
            TArray<TArray<int32>> Parts = Components(Ask, Unjoined);
            if (Parts.Num() > 1)
            {
                Added += Parts.Num();
                Cuts.Append(MoveTemp(Parts));
            }
        }
        if (Added == 0)
        {
            Out.bLaid = true;
            Out.bOptimal = R.Status == McpCpSat::EStatus::Optimal;
            Out.Objective = R.Objective * Ask.Grid * Ask.Grid / 10000.0;
            break;
        }
        Out.Cuts += Added;
    }
    Out.Seconds = FPlatformTime::Seconds() - Began;
    return Out;
}
} // namespace Program
} // namespace McpFloorPlan

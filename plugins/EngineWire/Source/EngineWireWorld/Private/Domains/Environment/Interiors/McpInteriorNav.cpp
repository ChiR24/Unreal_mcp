// Copyright (c) 2025 EngineWire Contributors
//
// The probe world of a room (McpInteriorNav.h): its walls cut at the doors, built for the level's nav agent, and the
// walks asked on it: from outside each door to a spot along the front (or any side) of each piece, the floor no door
// reaches, and audit_interior's reach rule on pieces as they stand.

#include "Domains/Environment/Interiors/McpInteriorNav.h"

#include "GameFramework/Actor.h"

namespace McpInterior
{
namespace
{
constexpr double WallCm = 20.0;
// How far a door's start may be from the nav mesh: close, so it is never found past what stands in the doorway.
const FVector StartExtent(20.0, 20.0, 60.0);
} // namespace

namespace Nav
{
// How far short of a solid the nav mesh may stop: the radius rounded up to whole cells, and the cell a solid touches.
double Standoff(const FRoom& Room) { return 0.5 * McpNavProbe::PassableGap(Room.Agent); }

// Where a person stands outside each door, a standoff clear of the wall, on the mesh.
TArray<FVector> DoorStarts(const McpNavProbe::FProbe& Probe, const FRoom& Room)
{
    // The doorway is the level's, not the layout's: a person comes in at it from outside the room, so a piece standing in
    // the way in shuts the room whatever floor lies beyond it.
    TArray<FVector> Out;
    for (const FDoor& Door : Room.Doors)
    {
        const FVector At(Door.Center - Door.Inward * (WallCm + Standoff(Room) + 10.0), Room.FloorZ + 40.0);
        if (Probe.OnMesh(At, StartExtent)) Out.Add(At);
    }
    return Out;
}


bool Begin(McpNavProbe::FProbe& Probe, const FRoom& Room, FNavCheck& Check)
{
    Check.AgentRadius = Room.Agent.Radius;
    Check.NarrowDoors.Reset();
    for (int32 I = 0; I < Room.Doors.Num(); ++I)
    {
        if (Room.Doors[I].Width < McpNavProbe::PassableGap(Room.Agent)) Check.NarrowDoors.Add(I);
    }
    // Floor all round the room, deep enough outside each door for the mesh to reach a person standing there.
    const double Outside = WallCm + 2.0 * Standoff(Room) + 40.0;
    const FBox Bounds(FVector(Room.Min - FVector2D(Outside), Room.FloorZ), FVector(Room.Max + FVector2D(Outside), Room.FloorZ + Room.Height));
    if (!Probe.Begin(Bounds, Room.Agent, Check.Why)) return false;
    // Four walls outside the room, each cut where a door in it opens.
    for (int32 Side = 0; Side < 4; ++Side)
    {
        const bool bAlongX = Side >= 2; // the -Y and +Y walls run along X
        const FVector2D Normal = Side == 0 ? FVector2D(1, 0) : Side == 1 ? FVector2D(-1, 0) : Side == 2 ? FVector2D(0, 1) : FVector2D(0, -1);
        const double Line = Side == 0 ? Room.Min.X : Side == 1 ? Room.Max.X : Side == 2 ? Room.Min.Y : Room.Max.Y;
        const double Lo = (bAlongX ? Room.Min.X : Room.Min.Y) - WallCm, Hi = (bAlongX ? Room.Max.X : Room.Max.Y) + WallCm;
        TArray<FVector2D> Gaps;
        for (const FDoor& Door : Room.Doors)
        {
            // Cut along its landing, at least a walkway wide (no narrower than the agent walks through), so a door
            // narrower than that (NarrowDoors) is reported as the door's, not blamed on the layout.
            const McpBoxSat::FFootprint Land = Room.Landing(Door);
            const double At = bAlongX ? Land.Center.X : Land.Center.Y;
            if (Door.Inward.Equals(Normal, 0.01)) Gaps.Add(FVector2D(At - Land.Half.Y, At + Land.Half.Y));
        }
        Gaps.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
        double From = Lo;
        Gaps.Add(FVector2D(Hi, Hi));
        for (const FVector2D& Gap : Gaps)
        {
            const double To = FMath::Min(Gap.X, Hi);
            if (To - From > 1.0)
            {
                const double Mid = 0.5 * (From + To), Out = Line - (bAlongX ? Normal.Y : Normal.X) * 0.5 * WallCm;
                const FVector Center = bAlongX ? FVector(Mid, Out, Room.FloorZ + 0.5 * Room.Height) : FVector(Out, Mid, Room.FloorZ + 0.5 * Room.Height);
                const FVector Half = bAlongX ? FVector(0.5 * (To - From), 0.5 * WallCm, 0.5 * Room.Height) : FVector(0.5 * WallCm, 0.5 * (To - From), 0.5 * Room.Height);
                Probe.AddBox(Center, Half, 0.0);
            }
            From = FMath::Max(From, Gap.Y);
        }
    }
    return true;
}

namespace
{
// Whether a person a door reaches stands at the front of Foot (or at any side): reached nav mesh on the floor, in the
// room, within a standoff and a cell of that face, along it or up to a standoff past its ends. The nav mesh keeps a
// standoff from every solid, so that is where a person against the face stands; the layout's walk asks the same, a
// walkway square sharing some length of the face.
bool Reaches(const McpNavProbe::FProbe& Probe, const FRoom& Room, const TSet<uint64>& Reached, const McpBoxSat::FFootprint& Foot, bool bFront)
{
    const double R = Standoff(Room), Depth = R + Room.Agent.CellSize;
    const FVector2D Front(FMath::Cos(Foot.Yaw), FMath::Sin(Foot.Yaw)), Side(-Front.Y, Front.X);
    for (int32 Face = 0; Face < (bFront ? 1 : 4); ++Face)
    {
        const FVector2D Out = Face == 0 ? Front : Face == 1 ? -Front : Face == 2 ? Side : -Side;
        McpBoxSat::FFootprint Band;
        Band.Center = Foot.Center + Out * ((Face < 2 ? Foot.Half.X : Foot.Half.Y) + 0.5 * Depth);
        Band.Half = FVector2D(0.5 * Depth, (Face < 2 ? Foot.Half.Y : Foot.Half.X) + R);
        Band.Yaw = FMath::Atan2(Out.Y, Out.X);
        const FVector2D Ext(Band.Half.X * FMath::Abs(Out.X) + Band.Half.Y * FMath::Abs(Out.Y), Band.Half.X * FMath::Abs(Out.Y) + Band.Half.Y * FMath::Abs(Out.X));
        const FBox Query(FVector(Band.Center - Ext, Room.FloorZ - 50.0), FVector(Band.Center + Ext, Room.FloorZ + Room.Agent.StepHeight + 50.0));
        for (const TArray<FVector>& Poly : Probe.PolysIn(Query, Reached))
        {
            // On the floor (not up on a low piece), and only the part of it inside the room.
            TArray<FVector2D> Corners;
            bool bFloor = true;
            for (const FVector& Vert : Poly)
            {
                bFloor &= Vert.Z <= Room.FloorZ + Room.Agent.StepHeight;
                Corners.Add(FVector2D(Vert));
            }
            for (int32 Edge = 0; Edge < 4 && bFloor && Corners.Num() > 0; ++Edge)
            {
                const auto Inside = [&](const FVector2D& P) { return Edge == 0 ? P.X >= Room.Min.X : Edge == 1 ? P.X <= Room.Max.X : Edge == 2 ? P.Y >= Room.Min.Y : P.Y <= Room.Max.Y; };
                const auto Cross = [&](const FVector2D& A, const FVector2D& B) {
                    const double T = Edge < 2 ? ((Edge == 0 ? Room.Min.X : Room.Max.X) - A.X) / (B.X - A.X) : ((Edge == 2 ? Room.Min.Y : Room.Max.Y) - A.Y) / (B.Y - A.Y);
                    return A + (B - A) * T;
                };
                TArray<FVector2D> Kept;
                for (int32 V = 0; V < Corners.Num(); ++V)
                {
                    const FVector2D& A = Corners[V];
                    const FVector2D& B = Corners[(V + 1) % Corners.Num()];
                    if (Inside(A)) Kept.Add(A);
                    if (Inside(A) != Inside(B)) Kept.Add(Cross(A, B));
                }
                Corners = MoveTemp(Kept);
            }
            if (bFloor && McpBoxSat::Overlaps(Band, Corners)) return true;
        }
    }
    return false;
}
} // namespace

// The room's floor, on a 10 cm grid, that no door reaches on the nav mesh of the room and its obstacles alone (all of
// it when no door start lies on that mesh), merged
// into rectangles (whole cm from the room's corner). A cell counts as reached when reached mesh lies within the standoff
// of it: the mesh stops up to that far short of every wall.
TArray<FIntRect> Unreached(const McpNavProbe::FProbe& Probe, const FRoom& Room)
{
    constexpr int32 Cell = 10;
    const double R = Standoff(Room), Z = Room.FloorZ + 40.0;
    const TArray<FVector> Starts = DoorStarts(Probe, Room);
    const TSet<uint64> Polys = Probe.Reachable(Starts, StartExtent);
    TArray<FIntRect> Out; // no door on the mesh: none of the floor is reached, so all of it is out
    const int32 W = FMath::FloorToInt(Room.Max.X - Room.Min.X + 1e-6), D = FMath::FloorToInt(Room.Max.Y - Room.Min.Y + 1e-6);
    TMap<FIntPoint, int32> Open; // a run's x span -> the rectangle it extends
    for (int32 Y = 0; Y < D; Y += Cell)
    {
        TMap<FIntPoint, int32> Next;
        for (int32 X = 0; X < W;)
        {
            const auto Far = [&](int32 At) {
                const FVector2D Mid = Room.Min + FVector2D(At + 0.5 * FMath::Min(Cell, W - At), Y + 0.5 * FMath::Min(Cell, D - Y));
                return !Probe.Over(FVector(Mid, Z), FVector(R + 5.0, R + 5.0, 200.0), Polys);
            };
            if (!Far(X))
            {
                X += Cell;
                continue;
            }
            int32 To = X;
            while (To < W && Far(To)) To += Cell;
            const FIntPoint Span(X, FMath::Min(To, W));
            const int32* Prior = Open.Find(Span);
            const int32 Index = Prior ? *Prior : Out.Add(FIntRect(Span.X, Y, Span.Y, Y));
            Out[Index].Max.Y = FMath::Min(Y + Cell, D);
            Next.Add(Span, Index);
            X = To;
        }
        Open = MoveTemp(Next);
    }
    return Out;
}

void Judge(const McpNavProbe::FProbe& Probe, const FRoom& Room, const TArray<McpBoxSat::FFootprint>& Feet, const TArray<bool>& Front,
           const TArray<bool>& Asked, FNavCheck& Check)
{
    Check.Reached.Init(true, Feet.Num());
    Check.Reasons.Init(TEXT("ok"), Feet.Num());
    const TArray<FVector> Starts = DoorStarts(Probe, Room);
    const TSet<uint64> Reached = Probe.Reachable(Starts, StartExtent);
    for (int32 I = 0; I < Feet.Num(); ++I)
    {
        if (!Asked[I]) continue;
        Check.Reached[I] = Reaches(Probe, Room, Reached, Feet[I], Front[I]);
        if (Check.Reached[I]) continue;
        Check.Reasons[I] = Room.Doors.Num() == 0 ? TEXT("the room has no door to walk in at")
            : Starts.Num() == 0                  ? TEXT("the way in at every door is blocked")
            : Front[I]                           ? TEXT("no floor a door reaches is at its front")
                                                 : TEXT("no floor a door reaches is beside it");
    }
}
} // namespace Nav

FNavCheck NavReach(const FRoom& Room, const TArray<AActor*>& Actors, const TArray<AActor*>& Obstacles, const TSet<AActor*>& FrontAccess)
{
    using namespace Nav;
    FNavCheck Check;
    McpNavProbe::FProbe Probe;
    if (!Begin(Probe, Room, Check)) return Check;
    TArray<McpBoxSat::FFootprint> Feet;
    TArray<bool> Front, Asked;
    TArray<McpBoxSat::FFootprint> Taken; // the floor stood on: pieces and obstacles
    for (AActor* Actor : Obstacles)
    {
        Probe.AddActor(*Actor);
        Taken.Add(PieceOf(*Actor).Foot);
    }
    for (AActor* Actor : Actors)
    {
        Probe.AddActor(*Actor);
        const FPiece Piece = PieceOf(*Actor);
        Feet.Add(Piece.Foot);
        Front.Add(FrontAccess.Contains(Actor));
        Asked.Add(FMath::Abs(Piece.Bottom - Room.FloorZ) <= 5.0); // a piece on another is not walked up to
    }
    if (!Probe.Build(Check.Why)) return Check;
    Judge(Probe, Room, Feet, Front, Asked, Check);
    Taken.Append(Feet);
    // The share of the free floor (10 cm cells no piece stands on) that the mesh a door reaches lies over, to within
    // the standoff: the mesh stops up to that far short of everything.
    const double R = Standoff(Room), Z = Room.FloorZ + 40.0;
    const TSet<uint64> Polys = Probe.Reachable(DoorStarts(Probe, Room), StartExtent);
    int32 Free = 0, Walked = 0;
    for (double Y = Room.Min.Y + 5.0; Y < Room.Max.Y; Y += 10.0)
    {
        for (double X = Room.Min.X + 5.0; X < Room.Max.X; X += 10.0)
        {
            const FVector2D At(X, Y);
            if (Taken.ContainsByPredicate([&](const McpBoxSat::FFootprint& Foot) { return Contains(Foot, At, 0.0); })) continue;
            ++Free;
            Walked += Probe.Over(FVector(At, Z), FVector(R + 5.0, R + 5.0, 200.0), Polys) ? 1 : 0;
        }
    }
    Check.WalkableShare = Free > 0 ? double(Walked) / Free : 0.0;
    Check.Rounds = 1;
    Check.BuildSeconds = Probe.BuildSeconds;
    return Check;
}
} // namespace McpInterior

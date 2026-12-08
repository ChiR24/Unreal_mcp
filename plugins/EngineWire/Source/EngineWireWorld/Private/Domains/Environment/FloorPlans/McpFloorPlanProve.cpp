// Copyright (c) 2025 EngineWire Contributors
//
// compile_floor_plan's proof (McpFloorPlan.h): no two boxes share volume (ramps aside, which sink into the slabs at their
// ends), and the shell stood in a nav probe world built for the level's own agent and cells: every room on every storey
// is walked to from outside the outer doors of the ground storey (from the first room when it has none), over the
// stairs and ramps. A room counts as reached when the nav mesh a person reaches lies on its floor, its stairwells aside.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

#include "Domains/Navigation/McpNavProbe.h"
#include "Engine/StaticMesh.h"

namespace McpFloorPlan
{
namespace
{
FBox BoxOf(const FPiece& P) { return FBox(P.Center - 0.5 * P.Size, P.Center + 0.5 * P.Size); }
} // namespace

TArray<FIntPoint> Overlapping(const TArray<FPiece>& Pieces)
{
    TArray<FIntPoint> Out;
    for (int32 A = 0; A < Pieces.Num(); ++A)
    {
        if (Pieces[A].PitchDeg != 0.0) continue;
        const FBox BoxA = BoxOf(Pieces[A]);
        for (int32 B = A + 1; B < Pieces.Num(); ++B)
        {
            if (Pieces[B].PitchDeg != 0.0) continue;
            const FBox BoxB = BoxOf(Pieces[B]);
            const FVector Lo = FVector::Max(BoxA.Min, BoxB.Min), Hi = FVector::Min(BoxA.Max, BoxB.Max);
            if (Hi.X - Lo.X > 0.5 && Hi.Y - Lo.Y > 0.5 && Hi.Z - Lo.Z > 0.5) Out.Add(FIntPoint(A, B));
        }
    }
    return Out;
}

FTransform FitMesh(const UStaticMesh& Mesh, const FPiece& Piece)
{
    const FBox Local = Mesh.GetBoundingBox();
    const FVector Extent = Local.GetSize();
    // A ramp is turned to its way up and pitched; every other box stands square.
    const double Yaw = Piece.Dir == 0 ? 0.0 : Piece.Dir == 1 ? 180.0 : Piece.Dir == 2 ? 90.0 : -90.0;
    const FQuat Frame = Piece.PitchDeg != 0.0 ? FRotator(Piece.PitchDeg, Yaw, 0.0).Quaternion() : FQuat::Identity;
    // A flat mesh (a plane) lays its flat side across the box's thinnest side; a box walked on (a floor, a roof, a step,
    // a ramp) or seen from below (a ceiling) is a face, not a side: the plane lies level on its top, facing up, or under
    // it, facing down. A step taller than its tread would otherwise stand on end as a riser and nothing could be climbed.
    int32 Flat = INDEX_NONE, Thin = 0;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        if (Extent[Axis] < 1.0) Flat = Axis;
        if (Piece.Size[Axis] < Piece.Size[Thin]) Thin = Axis;
    }
    const bool bLevel = Flat != INDEX_NONE && Piece.Kind != EKind::Wall;
    const double Face = !bLevel ? 0.0 : Piece.Kind == EKind::Ceiling ? -0.5 : 0.5;
    if (bLevel) Thin = 2;
    FQuat Turn = FQuat::Identity;
    if (Flat != INDEX_NONE && Flat != Thin)
    {
        FVector From = FVector::ZeroVector, To = FVector::ZeroVector;
        From[Flat] = 1.0;
        To[Thin] = 1.0;
        Turn = FQuat::FindBetweenNormals(From, To);
    }
    if (Face < 0.0) Turn = FQuat(FVector::ForwardVector, PI) * Turn;
    // Each of the mesh's axes scaled to the box's side it now lies along.
    FVector Scale(1.0);
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        FVector Unit = FVector::ZeroVector;
        Unit[Axis] = 1.0;
        const FVector Along = Turn.RotateVector(Unit).GetAbs();
        const int32 Side = Along.X > 0.5 ? 0 : Along.Y > 0.5 ? 1 : 2;
        Scale[Axis] = Axis == Flat ? 1.0 : Piece.Size[Side] / FMath::Max(Extent[Axis], 1e-3);
    }
    const FQuat Rotation = Frame * Turn;
    const FVector At = Piece.Center + Frame.RotateVector(FVector(0.0, 0.0, Face * Piece.Size.Z));
    return FTransform(Rotation, At - Rotation.RotateVector(Local.GetCenter() * Scale), Scale);
}

FReachProof Prove(UWorld* World, const FPlan& Plan, const TArray<FPiece>& Pieces, UStaticMesh& Mesh)
{
    FReachProof Out;
    Out.Reached.Init(false, Plan.Rooms.Num());
    const McpNavProbe::FAgent Agent = McpNavProbe::LevelAgent(World);
    Out.AgentRadius = Agent.Radius;
    const double Gap = McpNavProbe::PassableGap(Agent);
    for (int32 Index = 0; Index < Plan.Openings.Num(); ++Index)
    {
        if (!Plan.Openings[Index].bWindow && Plan.Openings[Index].Width < Gap) Out.Narrow.Add(Index);
    }
    // A probe world round the whole shell, its ground at the ground storey's floor.
    FBox Bounds(ForceInit);
    for (const FPiece& P : Pieces) Bounds += BoxOf(P);
    const double Margin = 2.0 * Gap + 300.0;
    Bounds = FBox(FVector(Bounds.Min.X - Margin, Bounds.Min.Y - Margin, Plan.Origin.Z), FVector(Bounds.Max.X + Margin, Bounds.Max.Y + Margin, Bounds.Max.Z + 300.0));
    McpNavProbe::FProbe Probe;
    if (!Probe.Begin(Bounds, Agent, Out.Why)) return Out;
    for (const FPiece& P : Pieces) Probe.AddMesh(Mesh, FitMesh(Mesh, P));
    if (!Probe.Build(Out.Why)) return Out;
    Out.BuildSeconds = Probe.BuildSeconds;
    Probe.Layers(Out.Layers, Out.LayerTiles);
    // Outside each outer door of the ground storey, a standoff past the wall.
    const FVector2D At(Plan.Origin);
    TArray<FVector> Starts;
    for (const FOpening& O : Plan.Openings)
    {
        if (O.bWindow || O.B != INDEX_NONE || Plan.Rooms[O.A].Storey != 0) continue;
        const FVector2D Out2 = O.Side == 0 ? FVector2D(1, 0) : O.Side == 1 ? FVector2D(-1, 0) : O.Side == 2 ? FVector2D(0, 1) : FVector2D(0, -1);
        const FVector2D Mid = O.Axis == 0 ? FVector2D(0.5 * (O.Lo + O.Hi), O.Line) : FVector2D(O.Line, 0.5 * (O.Lo + O.Hi));
        Starts.Add(FVector(At + Mid + Out2 * (0.5 * Plan.Thickness + Gap + 60.0), Plan.Origin.Z + 40.0));
    }
    if (Starts.Num() == 0)
    {
        const int32 First = Plan.Rooms.IndexOfByPredicate([](const FRoom& R) { return R.Storey == 0; });
        Starts.Add(FVector(At + 0.5 * (Plan.Rooms[First].Rect.Min + Plan.Rooms[First].Rect.Max), Plan.Origin.Z + 40.0));
        Out.bFromDoors = false;
    }
    Out.Start = Starts[0];
    const TSet<uint64> Walked = Probe.Reachable(Starts, FVector(60.0, 60.0, 120.0));
    // Each room's floor, less its stairwells and the flights standing in it, where the agent's middle can stand: a
    // radius in from the faces of its walls (no further, or a room under two walkways deep is never found reached).
    for (int32 R = 0; R < Plan.Rooms.Num(); ++R)
    {
        const FRoom& Room = Plan.Rooms[R];
        TArray<FRect> Flights;
        for (const FStair& S : Plan.Stairs)
        {
            if (S.From != R && S.To != R) continue;
            const FVector2D Up = S.Dir == 0 ? FVector2D(1, 0) : S.Dir == 1 ? FVector2D(-1, 0) : S.Dir == 2 ? FVector2D(0, 1) : FVector2D(0, -1);
            const FVector2D Across(-Up.Y, Up.X), A = S.At - Across * (0.5 * S.Width), B = S.At + Up * S.Length + Across * (0.5 * S.Width);
            Flights.Add(FRect{FVector2D::Min(A, B), FVector2D::Max(A, B)});
        }
        const double Floor = Plan.Elevation(Room.Storey);
        for (const FRect& Part : Subtract(Room.Rect.Grown(-0.5 * Plan.Thickness - Agent.Radius), Flights))
        {
            const FBox Box(FVector(At + Part.Min, Floor - 30.0), FVector(At + Part.Max, Floor + 60.0));
            if (Probe.PolysIn(Box, Walked).Num() > 0)
            {
                Out.Reached[R] = true;
                break;
            }
        }
    }
    return Out;
}
} // namespace McpFloorPlan

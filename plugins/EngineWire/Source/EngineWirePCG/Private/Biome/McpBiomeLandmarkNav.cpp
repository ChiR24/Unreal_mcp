// Copyright (c) 2025 EngineWire Contributors
//
// The landmarks' walk with the engine in the loop (McpBiomeLandmarks.h): a laid layout is walked on a Recast nav mesh
// built in a probe world for the level's own agent, on the ground as compile_biome read it (a transient mesh of its
// samples, the agent's steepest slope set to WalkSlopeDeg) with each landmark's own mesh standing at its pose. Walked
// from the roads (or WalkFrom), a landmark is reached when polygons the walk reaches lie beside its footprint. A layout
// the nav mesh does not reach every landmark in is ruled out whole (the walk ran on its annealed poses, not the grid
// spots the cut names), and the layout is solved again; the grid walk is the fast first answer, the nav mesh the one the
// level's pawns will walk.

#include "Biome/McpBiomeLandmarks.h"

#include "Dom/JsonObject.h"
#include "Domains/Navigation/McpNavProbe.h"
#include "Engine/StaticMesh.h"
#include "Foundation/Solvers/CpSat/McpCpSat.h"
#include "HAL/PlatformTime.h"

namespace McpBiome
{
void Cut(const FLandmarkPlan& Plan, McpCpSat::FModel& M, const TArray<FVector2D>& At, const TArray<int32>& Chosen, const TArray<bool>& Reached, int32& Count)
{
    for (int32 L = 0; L < Chosen.Num(); ++L)
    {
        if (Reached.IsValidIndex(L) && Reached[L]) continue;
        TArray<int32> Clause = {McpCpSat::Not(Chosen[L])};
        for (const int32 Wall : Walling(Plan, At, L)) Clause.Add(McpCpSat::Not(Chosen[Wall]));
        M.BoolOr(Clause);
        ++Count;
    }
    M.ClearHints();
}

namespace
{
// Whether At lies on a road (within its clearance of the centre line), with Z the line's height at the nearest point.
bool OnRoad(const FLandmarkPlan& Plan, const FVector2D& At, double& Z)
{
    double Best = TNumericLimits<double>::Max();
    for (const FRoad& Road : Plan.Roads)
    {
        for (int32 P = 0; P + 1 < Road.Points.Num(); ++P)
        {
            const FVector2D A(Road.Points[P]), B(Road.Points[P + 1]);
            const double Length2 = FVector2D::DistSquared(A, B);
            const double T = Length2 > 0.0 ? FMath::Clamp(FVector2D::DotProduct(At - A, B - A) / Length2, 0.0, 1.0) : 0.0;
            const double D = FVector2D::Distance(At, A + T * (B - A));
            if (D <= Road.ClearanceCm && D < Best)
            {
                Best = D;
                Z = FMath::Lerp(Road.Points[P].Z, Road.Points[P + 1].Z, T);
            }
        }
    }
    return Best < TNumericLimits<double>::Max();
}
} // namespace

ENavStep NavStep(const FLandmarkPlan& Plan, McpCpSat::FModel& M, const TArray<int32>& Chosen, int32 Round, double Ends, FLandmarkSolve& Out)
{
    if (!Plan.NavReach || Round >= Plan.NavRounds) return ENavStep::Done;
    TArray<bool> Reached;
    ++Out.NavRounds;
    if (!Plan.NavReach(Out.Poses, Reached, Out.NavWhy)) return ENavStep::Done;
    // Only the landmarks that must be reached count.
    for (int32 L = 0; L < Reached.Num() && L < Plan.Landmarks.Num(); ++L) Reached[L] |= !Plan.Landmarks[L].bReachable;
    Out.NavUnreached.Reset();
    for (int32 L = 0; L < Reached.Num(); ++L)
    {
        if (!Reached[L]) Out.NavUnreached.Add(Plan.Landmarks[L].Name);
    }
    Out.bNavReached = Out.NavUnreached.Num() == 0;
    if (Out.bNavReached) return ENavStep::Done;
    if (Round + 1 >= Plan.NavRounds || FPlatformTime::Seconds() >= Ends)
    {
        Out.Why = FString::Printf(TEXT("the nav mesh reaches no ground beside %s after %d nav round(s) (%d nav cuts)"), *FString::Join(Out.NavUnreached, TEXT(", ")), Out.NavRounds, Out.NavCuts);
        return ENavStep::Fail;
    }
    // The nav mesh walked the annealed layout, which every landmark's grid spot moved to: no part of the grid choice is
    // known to wall the landmark off on its own (the grid walk reached it there), so the cut is the whole choice, never
    // a spot alone. A layout ruled out is one that was walked and failed, so an answer with none left is true.
    TArray<int32> Clause;
    for (const int32 Spot : Chosen) Clause.Add(McpCpSat::Not(Spot));
    M.BoolOr(Clause);
    M.ClearHints();
    ++Out.NavCuts;
    return ENavStep::Next;
}

bool NavReachOnGround(UWorld* World, const FLandmarkPlan& Plan, const TArray<FLandmarkPose>& Poses, TArray<bool>& OutReached, FString& OutWhy, const TSharedPtr<FJsonObject>& Report)
{
    const FGround& G = Plan.Ground;
    // The ground as triangles: two to each cell whose four samples were read.
    TArray<FVector> Vertices;
    TArray<int32> Index, Triangles;
    Index.Init(INDEX_NONE, G.Width * G.Height);
    FBox Box(ForceInit);
    for (int32 I = 0; I < G.Width * G.Height; ++I)
    {
        const FVector2D At = G.Origin + FVector2D(I % G.Width, I / G.Width) * G.Cell;
        double Z = G.Z[I];
        // A road reads as an obstacle over the ground, but it is walked: under one, the surface is the road's own line.
        if (!G.Valid[I] && !OnRoad(Plan, At, Z)) continue;
        Index[I] = Vertices.Add(FVector(At, Z));
        Box += Vertices.Last();
    }
    for (int32 Y = 0; Y + 1 < G.Height; ++Y)
    {
        for (int32 X = 0; X + 1 < G.Width; ++X)
        {
            const int32 A = Index[Y * G.Width + X], B = Index[Y * G.Width + X + 1], C = Index[(Y + 1) * G.Width + X + 1], D = Index[(Y + 1) * G.Width + X];
            if (A == INDEX_NONE || B == INDEX_NONE || C == INDEX_NONE || D == INDEX_NONE) continue;
            Triangles.Append({A, B, C, A, C, D});
        }
    }
    if (Triangles.Num() == 0)
    {
        OutWhy = TEXT("no ground was read to build a nav mesh on");
        return false;
    }
    double Top = 0.0;
    for (const FLandmark& L : Plan.Landmarks) Top = FMath::Max(Top, L.TopCm);
    McpNavProbe::FAgent Agent = McpNavProbe::LevelAgent(World);
    Agent.MaxSlopeDeg = Plan.WalkSlopeDeg;
    // The probe's own floor lies far under the ground, out of reach of every start.
    const FBox Bounds(Box.Min - FVector(0, 0, 1000.0), Box.Max + FVector(0, 0, Top + 300.0));
    McpNavProbe::FProbe Probe;
    if (!Probe.Begin(Bounds, Agent, OutWhy) || Probe.AddSurface(Vertices, Triangles) == INDEX_NONE)
    {
        OutWhy = OutWhy.IsEmpty() ? FString(TEXT("the ground could not be made a surface the nav mesh walks")) : OutWhy;
        return false;
    }
    for (int32 L = 0; L < Poses.Num() && L < Plan.Landmarks.Num(); ++L)
    {
        UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Plan.Landmarks[L].MeshPath);
        if (Mesh) Probe.AddMesh(*Mesh, FTransform(FRotator(0.0, Poses[L].Yaw, 0.0), Poses[L].Location));
    }
    if (!Probe.Build(OutWhy)) return false;
    // Starts where the grid walk starts: WalkFrom, else the ground beside every point of every road (the road itself is
    // read as an obstacle, not ground), each found within its reach of the nav mesh.
    TArray<FVector> Starts;
    TArray<double> Reaches;
    for (const FVector& At : Plan.WalkFrom)
    {
        Starts.Add(At);
        Reaches.Add(3.0 * Agent.CellSize);
    }
    for (const FRoad& Road : Plan.Roads)
    {
        for (int32 P = 0; Plan.WalkFrom.Num() == 0 && P < Road.Points.Num(); ++P)
        {
            Starts.Add(Road.Points[P]);
            Reaches.Add(Road.ClearanceCm + G.Cell);
        }
    }
    TSet<uint64> Polys;
    for (int32 S = 0; S < Starts.Num(); ++S)
    {
        double Z = Starts[S].Z;
        FVector Normal;
        if (G.Sample(FVector2D(Starts[S]), Z, Normal)) Starts[S].Z = Z;
        const FVector Extent(Reaches[S], Reaches[S], 150.0);
        if (!Probe.Over(Starts[S], Extent, Polys)) Polys.Append(Probe.Reachable({Starts[S]}, Extent)); // one flood per region
    }
    const double Beside = 0.5 * McpNavProbe::PassableGap(Agent) + 2.0 * Agent.CellSize;
    OutReached.Init(false, Poses.Num());
    for (int32 L = 0; L < Poses.Num() && L < Plan.Landmarks.Num(); ++L)
    {
        const double Reach = Plan.Landmarks[L].RadiusCm + Beside;
        const FBox Near(Poses[L].Location - FVector(Reach, Reach, 200.0), Poses[L].Location + FVector(Reach, Reach, Plan.Landmarks[L].TopCm + 200.0));
        OutReached[L] = Probe.PolysIn(Near, Polys).Num() > 0;
    }
    if (Report.IsValid())
    {
        Report->SetNumberField(TEXT("agentRadiusCm"), Agent.Radius);
        Report->SetNumberField(TEXT("maxSlopeDeg"), Agent.MaxSlopeDeg);
        Report->SetNumberField(TEXT("starts"), Starts.Num());
        Report->SetNumberField(TEXT("polysReached"), Polys.Num());
        Report->SetNumberField(TEXT("buildSeconds"), FMath::RoundToDouble(Probe.BuildSeconds * 100.0) / 100.0);
    }
    return true;
}
} // namespace McpBiome

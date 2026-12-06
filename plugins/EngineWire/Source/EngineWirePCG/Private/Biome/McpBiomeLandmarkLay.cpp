// Copyright (c) 2025 EngineWire Contributors
//
// compile_biome's landmarks before its plants: the layout solved over the ground just read (McpBiomeLandmarkSolve.cpp),
// then the plants made to keep it: no plant on a landmark's footprint nor on the walk to it, and each view a
// landmark must be seen in kept open as a sightline the plants stay out of. Each layout is walked on a Recast nav mesh of
// the ground with the level's agent (McpBiomeLandmarkNav.cpp) before it is kept.

#include "Biome/McpBiomeWorld.h"

#include "Dom/JsonValue.h"

namespace McpBiome
{
TArray<FSightline> SeenLines(const FSpec& Spec, const TArray<FLandmarkPose>& Poses, TArray<FString>* OutNames)
{
    TArray<FSightline> Lines;
    for (int32 L = 0; L < Poses.Num() && L < Spec.Landmarks.Num(); ++L)
    {
        for (const FVector& Eye : Spec.Landmarks[L].SeenFrom)
        {
            FSightline Line;
            Line.From = Eye;
            Line.To = Poses[L].Location + FVector(0, 0, Spec.Landmarks[L].TopCm);
            Line.RadiusCm = 25.0;
            Lines.Add(Line);
            if (OutNames)
            {
                OutNames->Add(FString::Printf(TEXT("(%.0f, %.0f, %.0f) -> %s"), Eye.X, Eye.Y, Eye.Z, *Spec.Landmarks[L].Name));
            }
        }
    }
    return Lines;
}

bool LayLandmarks(UWorld* World, const FSpec& Spec, FRequest& InOutRequest, FLandmarkSolve& Out, const TSharedPtr<FJsonObject>& Report)
{
    FLandmarkPlan Plan;
    Plan.Ground = InOutRequest.Ground;
    Plan.Roads = Spec.Roads;
    Plan.Sightlines = Spec.Sightlines;
    Plan.Landmarks = Spec.Landmarks;
    Plan.WalkFrom = Spec.WalkFrom;
    Plan.WalkSlopeDeg = Spec.WalkSlopeDeg;
    Plan.GapCm = Spec.LandmarkGapCm;
    Plan.Seconds = Spec.LandmarkSeconds;
    Plan.Seed = Spec.Seed;
    Plan.AnnealSteps = Spec.LandmarkAnnealSteps;
    // The engine in the loop: each layout walked on a Recast nav mesh of the level's agent on this ground.
    const TSharedPtr<FJsonObject> Nav = MakeShared<FJsonObject>();
    Plan.NavRounds = Spec.NavRounds;
    if (World && Spec.NavRounds > 0)
    {
        Plan.NavReach = [World, &Plan, Nav](const TArray<FLandmarkPose>& Poses, TArray<bool>& Reached, FString& Why) { return NavReachOnGround(World, Plan, Poses, Reached, Why, Nav); };
    }
    Out = PlaceLandmarks(Plan);
    Nav->SetNumberField(TEXT("rounds"), Out.NavRounds);
    Nav->SetNumberField(TEXT("cuts"), Out.NavCuts);
    Nav->SetBoolField(TEXT("reached"), Out.bNavReached);
    TArray<TSharedPtr<FJsonValue>> Unreached;
    for (const FString& Name : Out.NavUnreached) Unreached.Add(MakeShared<FJsonValueString>(Name));
    Nav->SetArrayField(TEXT("unreached"), Unreached);
    if (!Out.NavWhy.IsEmpty()) Nav->SetStringField(TEXT("why"), Out.NavWhy);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 L = 0; L < Spec.Landmarks.Num(); ++L)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Spec.Landmarks[L].Name);
        Row->SetNumberField(TEXT("candidates"), Out.Candidates.IsValidIndex(L) ? Out.Candidates[L] : 0);
        if (Out.Poses.IsValidIndex(L))
        {
            const FVector At = Out.Poses[L].Location;
            Row->SetArrayField(TEXT("location"), {MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.X)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.Y)),
                                                  MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.Z))});
            Row->SetNumberField(TEXT("yaw"), FMath::RoundToDouble(Out.Poses[L].Yaw * 10.0) / 10.0);
            Row->SetNumberField(TEXT("walkSamples"), Out.Paths.IsValidIndex(L) ? Out.Paths[L].Num() : 0);
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    const TSharedPtr<FJsonObject> Layout = MakeShared<FJsonObject>();
    Layout->SetArrayField(TEXT("landmarks"), Rows);
    Layout->SetStringField(TEXT("solver"), Out.Solver);
    Layout->SetBoolField(TEXT("placed"), Out.bPlaced);
    Layout->SetBoolField(TEXT("gridOptimal"), Out.bOptimal); // of the grid choice CP-SAT made; annealing moves it after
    Layout->SetNumberField(TEXT("walkCuts"), Out.WalkCuts);
    Layout->SetNumberField(TEXT("stride"), Out.Stride);
    Layout->SetNumberField(TEXT("refinements"), Out.Refinements);
    Layout->SetBoolField(TEXT("localGrid"), Out.bLocalGrid);
    if (Spec.NavRounds > 0) Layout->SetObjectField(TEXT("navmesh"), Nav);
    Layout->SetNumberField(TEXT("solverCost"), Out.SolverCost);
    Layout->SetNumberField(TEXT("cost"), Out.Cost);
    Layout->SetNumberField(TEXT("annealAccepted"), Out.Accepted);
    Layout->SetNumberField(TEXT("ms"), FMath::RoundToDouble(Out.Seconds * 1000.0));
    if (!Out.Why.IsEmpty())
    {
        Layout->SetStringField(TEXT("why"), Out.Why);
    }
    Report->SetObjectField(TEXT("layout"), Layout);
    if (!Out.bPlaced)
    {
        return false;
    }
    // The plants keep off each footprint and off each walk as they keep off a road's verge: footprint to footprint, and
    // a walkway along the walk's samples, so the walk the layout proved is still there once they have grown.
    const FGround& Ground = InOutRequest.Ground;
    for (int32 L = 0; L < Out.Poses.Num(); ++L)
    {
        FRoad Keep;
        Keep.Points = {Out.Poses[L].Location};
        Keep.ClearanceCm = Spec.Landmarks[L].RadiusCm;
        InOutRequest.Roads.Add(Keep);
        if (Out.Paths.IsValidIndex(L) && Out.Paths[L].Num() > 0)
        {
            FRoad Path;
            Path.ClearanceCm = 0.5 * Spec.WalkwayCm;
            for (const int32 Index : Out.Paths[L])
            {
                Path.Points.Add(FVector(Ground.Origin + FVector2D(Index % Ground.Width, Index / Ground.Width) * Ground.Cell, Ground.Z[Index]));
            }
            InOutRequest.Roads.Add(Path);
        }
    }
    InOutRequest.Sightlines.Append(SeenLines(Spec, Out.Poses, nullptr));
    return true;
}
} // namespace McpBiome

// Copyright (c) 2025 EngineWire Contributors
//
// verify_biome's landmarks: each found by its mesh where the generation spawned it and judged there, on the ground read
// again: one of it, no plant on it, its own rules (footprint ground, slope, height, roads, sightlines, the views it must be seen in over
// the ground, its road and point relations), every pair's (room between, their relations), facing what it faces, the
// walk to it from the roads with every plant's footprint in the way, and each view traced through the level and past
// the plants' mesh bounds.

#include "Biome/McpBiomeVerify.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"

namespace McpBiome
{
TArray<TSharedPtr<FJsonValue>> VerifyLandmarks(UWorld* World, const FSpec& Spec, AActor* Actor, const TArray<FTransform>& Plants, const TArray<int32>& SpeciesOf,
                                               TMap<FString, int32>& Checked, TMap<FString, int32>& Failed, TArray<TSharedPtr<FJsonValue>>& Violations,
                                               TArray<TSharedPtr<FJsonValue>>& OutViews)
{
    TArray<TArray<FTransform>> Found;
    Found.SetNum(Spec.Landmarks.Num());
    TArray<UInstancedStaticMeshComponent*> Components;
    Actor->GetComponents<UInstancedStaticMeshComponent>(Components);
    for (const UInstancedStaticMeshComponent* Component : Components)
    {
        const int32 L = FindLandmark(Spec, Component->GetStaticMesh());
        for (int32 Index = 0; L != INDEX_NONE && Index < Component->GetInstanceCount(); ++Index)
        {
            Component->GetInstanceTransform(Index, Found[L].AddDefaulted_GetRef(), true);
        }
    }
    const auto Judge = [&](const FString& Name, const FString& Rule, bool bHolds, const FString& Detail)
    {
        Checked.FindOrAdd(Rule)++;
        if (!bHolds)
        {
            Failed.FindOrAdd(Rule)++;
            const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
            Entry->SetStringField(TEXT("rule"), Rule);
            Entry->SetStringField(TEXT("landmark"), Name);
            Entry->SetStringField(TEXT("detail"), Detail);
            Violations.Add(MakeShared<FJsonValueObject>(Entry));
        }
    };
    int32 Obstacles = 0;
    FLandmarkPlan Plan;
    Plan.Ground = ReadGround(World, Spec, Actor, Obstacles);
    Plan.Roads = Spec.Roads;
    Plan.Sightlines = Spec.Sightlines;
    Plan.Landmarks = Spec.Landmarks;
    Plan.WalkFrom = Spec.WalkFrom;
    Plan.WalkSlopeDeg = Spec.WalkSlopeDeg;
    Plan.GapCm = Spec.LandmarkGapCm;
    TArray<FVector2D> At;
    TArray<FLandmarkPose> Poses;
    for (int32 L = 0; L < Spec.Landmarks.Num(); ++L)
    {
        const FString& Name = Spec.Landmarks[L].Name;
        Judge(Name, TEXT("landmark_placed"), Found[L].Num() == 1, FString::Printf(TEXT("%d instance(s) of %s, one wanted"), Found[L].Num(), *Spec.LandmarkMeshes[L]->GetName()));
        const FTransform Where = Found[L].Num() > 0 ? Found[L][0] : FTransform::Identity;
        At.Add(FVector2D(Where.GetLocation()));
        Poses.Add({Where.GetLocation(), Where.Rotator().Yaw});
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 L = 0; L < Spec.Landmarks.Num(); ++L)
    {
        if (Found[L].Num() != 1)
        {
            continue;
        }
        const FLandmark& Mark = Spec.Landmarks[L];
        double Z = 0.0, Slope = 0.0;
        const TCHAR* Why = nullptr;
        const bool bFits = LandmarkFits(Plan, L, At[L], Z, Slope, &Why);
        Judge(Mark.Name, TEXT("landmark_rules"), bFits, FString::Printf(TEXT("its %s rule fails where it stands"), Why ? Why : TEXT("")));
        Judge(Mark.Name, TEXT("landmark_on_ground"), FMath::Abs(Poses[L].Location.Z - Z) <= 15.0, FString::Printf(TEXT("%.0f cm off the ground"), Poses[L].Location.Z - Z));
        for (int32 Other = L + 1; Other < Spec.Landmarks.Num(); ++Other)
        {
            if (Found[Other].Num() == 1)
            {
                Judge(Mark.Name, TEXT("landmark_pair"), PairHolds(Plan, L, At[L], Other, At[Other]),
                      FString::Printf(TEXT("%.0f cm from '%s': too near, or a relation between them fails"), FVector2D::Distance(At[L], At[Other]), *Spec.Landmarks[Other].Name));
            }
        }
        int32 On = 0;
        for (int32 P = 0; P < Plants.Num(); ++P)
        {
            On += FVector2D::Distance(FVector2D(Plants[P].GetLocation()), At[L]) < Mark.RadiusCm + Spec.Species[SpeciesOf[P]].RadiusCm * Plants[P].GetScale3D().X - 1.0;
        }
        Judge(Mark.Name, TEXT("landmark_clear"), On == 0, FString::Printf(TEXT("%d plant(s) on its footprint"), On));
        if (Mark.bFaces)
        {
            const double Want = FacingYaw(Plan, L, At), Off = FMath::Abs(FMath::FindDeltaAngleDegrees(Want, Poses[L].Yaw));
            Judge(Mark.Name, TEXT("landmark_faces"), Off <= 2.0, FString::Printf(TEXT("faces %.1f degrees off what it faces"), Off));
        }
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Mark.Name);
        Row->SetNumberField(TEXT("slopeDeg"), FMath::RoundToDouble(Slope * 10.0) / 10.0);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    // The walk with the plants in it: every sample under a plant's footprint is in the way.
    TArray<uint8> Blocked;
    Blocked.Init(0, Plan.Ground.Valid.Num());
    for (int32 P = 0; P < Plants.Num(); ++P)
    {
        const double Radius = Spec.Species[SpeciesOf[P]].RadiusCm * Plants[P].GetScale3D().X;
        const FVector2D Center(Plants[P].GetLocation());
        const FGround& G = Plan.Ground;
        const int32 X0 = FMath::FloorToInt((Center.X - Radius - G.Origin.X) / G.Cell), X1 = FMath::CeilToInt((Center.X + Radius - G.Origin.X) / G.Cell);
        const int32 Y0 = FMath::FloorToInt((Center.Y - Radius - G.Origin.Y) / G.Cell), Y1 = FMath::CeilToInt((Center.Y + Radius - G.Origin.Y) / G.Cell);
        for (int32 Y = FMath::Max(0, Y0); Y <= FMath::Min(G.Height - 1, Y1); ++Y)
        {
            for (int32 X = FMath::Max(0, X0); X <= FMath::Min(G.Width - 1, X1); ++X)
            {
                Blocked[Y * G.Width + X] |= FVector2D::Distance(G.Origin + FVector2D(X, Y) * G.Cell, Center) < Radius;
            }
        }
    }
    TArray<bool> Reached;
    Walk(Plan, At, Blocked, Reached);
    for (int32 L = 0; L < Spec.Landmarks.Num(); ++L)
    {
        if (Found[L].Num() == 1 && Spec.Landmarks[L].bReachable)
        {
            Judge(Spec.Landmarks[L].Name, TEXT("landmark_reach"), Reached[L], TEXT("no walk reaches it from the roads (or walkFrom), plants and landmarks in the way"));
        }
    }
    // Each view it must be seen in: past the plants' mesh bounds and through the level.
    FSpec Views = Spec;
    Views.Sightlines = SeenLines(Spec, Poses, &Views.SightlineNames);
    if (Views.Sightlines.Num() > 0)
    {
        Views.SightlineNames.RemoveAt(0, Views.SightlineNames.Num() - Views.Sightlines.Num());
        int32 Blocks = 0;
        OutViews = VerifySightlines(World, Views, Actor, Plants, SpeciesOf, Blocks);
        Checked.FindOrAdd(TEXT("landmark_seen")) += Views.Sightlines.Num();
        Failed.FindOrAdd(TEXT("landmark_seen")) += Blocks;
    }
    return Rows;
}
} // namespace McpBiome

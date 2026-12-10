// Copyright (c) 2025 EngineWire Contributors
//
// verify_biome: every placed instance judged against the biome's rules on the level itself, independently of how it was
// placed: the ground under each one traced again where it stands, its spacing to every neighbour, its distance to each
// road's own spline, and each sightline cut by the instances' oriented mesh bounds and traced through the scene.

#include "Biome/McpBiomeVerify.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Dom/JsonValue.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include MCP_HIT_RESULT_HEADER

namespace McpBiome
{
namespace
{
struct FPlaced
{
    const UInstancedStaticMeshComponent* Component = nullptr;
    int32 Index = 0;
    int32 Species = INDEX_NONE;
    FTransform Transform;
};

double BiomeRound(double Value) { return FMath::RoundToDouble(Value * 10.0) / 10.0; }

TSharedPtr<FJsonObject> BiomeViolation(const FPlaced& Placed, const FSpec& Spec, const TCHAR* Rule, const FString& Detail)
{
    TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("rule"), Rule);
    Entry->SetStringField(TEXT("species"), Spec.Species[Placed.Species].Name);
    Entry->SetStringField(TEXT("component"), Placed.Component->GetName());
    Entry->SetNumberField(TEXT("instance"), Placed.Index);
    const FVector At = Placed.Transform.GetLocation();
    Entry->SetArrayField(TEXT("location"), {MakeShared<FJsonValueNumber>(BiomeRound(At.X)), MakeShared<FJsonValueNumber>(BiomeRound(At.Y)), MakeShared<FJsonValueNumber>(BiomeRound(At.Z))});
    Entry->SetStringField(TEXT("detail"), Detail);
    return Entry;
}

} // namespace

// The ground under one instance as the level itself has it (the actor Ignore passed through), judged by its species' rules
// with 2 degrees and 15 cm of slack: the solve blends the ground between samples a cell apart, the trace reads one face.
FGroundUnder TraceGroundUnder(UWorld* World, const FVector& At, const AActor* Ignore)
{
    FCollisionObjectQueryParams Solids;
    Solids.AddObjectTypesToQuery(ECC_WorldStatic);
    Solids.AddObjectTypesToQuery(ECC_WorldDynamic);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpBiomeVerify), true);
    Params.AddIgnoredActor(Ignore);
    FHitResult Hit;
    FGroundUnder Out;
    Out.bHit = World->LineTraceSingleByObjectType(Hit, FVector(At.X, At.Y, At.Z + 100000.0), FVector(At.X, At.Y, At.Z - 100000.0), Solids, Params);
    Out.Z = Hit.ImpactPoint.Z;
    Out.SlopeDeg = Out.bHit ? SlopeDeg(Hit.ImpactNormal) : 0.0;
    Out.bOnGround = Out.bHit && FMath::Abs(At.Z - Out.Z) <= 15.0;
    return Out;
}
bool SlopeHolds(const FSpecies& Species, const FGroundUnder& Ground) { return Ground.SlopeDeg >= Species.SlopeDeg.X - 2.0 && Ground.SlopeDeg <= Species.SlopeDeg.Y + 2.0; }
bool HeightHolds(const FSpecies& Species, const FGroundUnder& Ground) { return Ground.Z >= Species.HeightCm.X - 15.0 && Ground.Z <= Species.HeightCm.Y + 15.0; }

void KeepOnGround(UWorld* World, const FSpec& Spec, const FString& ActorName, FResult& Solved)
{
    // The biome's own actor (compiled again, its old instances still stand) is passed through, as verify_biome does.
    const AActor* Own = World ? FindActorByNameInWorldForMcp(World, ActorName, true) : nullptr;
    TArray<FInstance> Kept;
    Kept.Reserve(Solved.Instances.Num());
    for (const FInstance& Each : Solved.Instances)
    {
        const FGroundUnder Ground = World ? TraceGroundUnder(World, Each.Location, Own) : FGroundUnder();
        if (!World || (Ground.bOnGround && SlopeHolds(Spec.Species[Each.Species], Ground) && HeightHolds(Spec.Species[Each.Species], Ground)))
        {
            Kept.Add(Each);
            continue;
        }
        --Solved.Species[Each.Species].Placed;
        ++Solved.Species[Each.Species].OffGround;
    }
    Solved.Instances = MoveTemp(Kept);
}

TSharedPtr<FJsonObject> Verify(UWorld* World, const FSpec& Spec, AActor* Actor, FString& OutVerdict, FString& OutSummary)
{
    TArray<FPlaced> Placed;
    int32 Unlisted = 0;
    TArray<UInstancedStaticMeshComponent*> Components;
    Actor->GetComponents<UInstancedStaticMeshComponent>(Components);
    for (const UInstancedStaticMeshComponent* Component : Components)
    {
        const int32 Species = FindSpecies(Spec, Component->GetStaticMesh());
        for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
        {
            FPlaced Each{Component, Index, Species};
            Component->GetInstanceTransform(Index, Each.Transform, true);
            Unlisted += Species == INDEX_NONE && FindLandmark(Spec, Component->GetStaticMesh()) == INDEX_NONE ? 1 : 0;
            if (Species != INDEX_NONE)
            {
                Placed.Add(Each);
            }
        }
    }
    TMap<FString, int32> Failed;
    TMap<FString, int32> Checked;
    TArray<TSharedPtr<FJsonValue>> Violations;
    int32 Unjudged = 0;
    const auto Judge = [&](const FPlaced& Each, const TCHAR* Rule, bool bHolds, const FString& Detail)
    {
        Checked.FindOrAdd(Rule)++;
        if (!bHolds)
        {
            Failed.FindOrAdd(Rule)++;
            if (Violations.Num() < 50)
            {
                Violations.Add(MakeShared<FJsonValueObject>(BiomeViolation(Each, Spec, Rule, Detail)));
            }
        }
    };

    // The ground where each one stands, traced past the biome's own instances.
    // Each road measured in plan, as the solve measures it (the spline's 3D-closest point on a raised or sloping road is
    // not the nearest in plan): the live spline read again every 50 cm.
    TArray<TArray<FVector>> RoadLines;
    for (int32 Road = 0; Road < Spec.Roads.Num(); ++Road)
    {
        const AActor* RoadActor = FindActorByNameInWorldForMcp(World, Spec.RoadActors[Road], true);
        const USplineComponent* Spline = RoadActor ? RoadActor->FindComponentByClass<USplineComponent>() : nullptr;
        const double Length = Spline ? Spline->GetSplineLength() : 0.0;
        const int32 Steps = FMath::Clamp(FMath::CeilToInt(Length / 50.0), 1, 20000);
        TArray<FVector>& Line = RoadLines.AddDefaulted_GetRef();
        for (int32 Step = 0; Spline && Step <= Steps; ++Step)
        {
            Line.Add(Spline->GetLocationAtDistanceAlongSpline(Length * Step / Steps, ESplineCoordinateSpace::World));
        }
    }
    for (const FPlaced& Each : Placed)
    {
        const FSpecies& Species = Spec.Species[Each.Species];
        const FVector At = Each.Transform.GetLocation();
        const FGroundUnder Ground = TraceGroundUnder(World, At, Actor);
        if (!Ground.bHit)
        {
            ++Unjudged;
            continue;
        }
        Judge(Each, TEXT("on_ground"), Ground.bOnGround, FString::Printf(TEXT("%.0f cm %s the ground"), FMath::Abs(At.Z - Ground.Z), At.Z > Ground.Z ? TEXT("above") : TEXT("below")));
        Judge(Each, TEXT("slope"), SlopeHolds(Species, Ground), FString::Printf(TEXT("ground at %.1f degrees, rule %.0f-%.0f"), Ground.SlopeDeg, Species.SlopeDeg.X, Species.SlopeDeg.Y));
        Judge(Each, TEXT("height"), HeightHolds(Species, Ground), FString::Printf(TEXT("ground at %.0f cm"), Ground.Z));
        for (int32 Road = 0; Road < Spec.Roads.Num(); ++Road)
        {
            const double Distance = RoadLines[Road].Num() > 0 ? DistanceToPolyline2D(FVector2D(At), RoadLines[Road]) : 0.0;
            const double Need = Spec.Roads[Road].ClearanceCm + Species.RadiusCm * Each.Transform.GetScale3D().X;
            Judge(Each, TEXT("road"), Distance >= Need - 1.0, FString::Printf(TEXT("%.0f cm from %s, %.0f needed"), Distance, *Spec.RoadActors[Road], Need));
        }
    }
    // Spacing: each pair within the widest reach, bucketed by it.
    double Reach = 1.0;
    for (const FSpecies& Each : Spec.Species)
    {
        Reach = FMath::Max3(Reach, Each.SpacingCm, 2.0 * Each.RadiusCm * Each.Scale.Y);
    }
    TMap<FIntPoint, TArray<int32>> Buckets;
    for (int32 Index = 0; Index < Placed.Num(); ++Index)
    {
        const FVector At = Placed[Index].Transform.GetLocation();
        Buckets.FindOrAdd(FIntPoint(FMath::FloorToInt(At.X / Reach), FMath::FloorToInt(At.Y / Reach))).Add(Index);
    }
    static const TArray<int32> NoneNear;
    for (int32 Index = 0; Index < Placed.Num(); ++Index)
    {
        const FPlaced& Each = Placed[Index];
        const FVector2D At(Each.Transform.GetLocation());
        double Nearest = TNumericLimits<double>::Max();
        FString With;
        bool bHolds = true;
        for (int32 DY = -1; DY <= 1; ++DY)
        {
            for (int32 DX = -1; DX <= 1; ++DX)
            {
                const TArray<int32>* Bucket = Buckets.Find(FIntPoint(FMath::FloorToInt(At.X / Reach) + DX, FMath::FloorToInt(At.Y / Reach) + DY));
                for (int32 Other : Bucket ? *Bucket : NoneNear)
                {
                    if (Other == Index)
                    {
                        continue;
                    }
                    const FPlaced& Near = Placed[Other];
                    const double Distance = FVector2D::Distance(At, FVector2D(Near.Transform.GetLocation()));
                    const double Need = Near.Species == Each.Species ? Spec.Species[Each.Species].SpacingCm
                                      : Spec.Species[Each.Species].RadiusCm * Each.Transform.GetScale3D().X + Spec.Species[Near.Species].RadiusCm * Near.Transform.GetScale3D().X;
                    if (Distance < Need - 1.0 && Distance < Nearest)
                    {
                        bHolds = false;
                        Nearest = Distance;
                        With = FString::Printf(TEXT("%.0f cm from a %s, %.0f needed"), Distance, *Spec.Species[Near.Species].Name, Need);
                    }
                }
            }
        }
        Judge(Each, TEXT("spacing"), bHolds, With);
    }
    TArray<FTransform> Transforms;
    TArray<int32> SpeciesOf;
    for (const FPlaced& Each : Placed)
    {
        Transforms.Add(Each.Transform);
        SpeciesOf.Add(Each.Species);
    }
    int32 Blocked = 0;
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetArrayField(TEXT("sightlines"), VerifySightlines(World, Spec, Actor, Transforms, SpeciesOf, Blocked));
    if (Spec.Sightlines.Num() > 0)
    {
        Checked.Add(TEXT("sightline"), Spec.Sightlines.Num());
        Failed.Add(TEXT("sightline"), Blocked);
    }
    if (Spec.Landmarks.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> Views;
        Result->SetArrayField(TEXT("landmarks"), VerifyLandmarks(World, Spec, Actor, Transforms, SpeciesOf, Checked, Failed, Violations, Views));
        Result->SetArrayField(TEXT("landmarkViews"), Views);
    }
    int32 FailedTotal = 0;
    TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
    for (const TPair<FString, int32>& Rule : Checked)
    {
        TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetNumberField(TEXT("checked"), Rule.Value);
        Entry->SetNumberField(TEXT("failed"), Failed.FindRef(Rule.Key));
        Rules->SetObjectField(Rule.Key, Entry);
        FailedTotal += Failed.FindRef(Rule.Key);
    }
    Result->SetObjectField(TEXT("rules"), Rules);
    Result->SetArrayField(TEXT("violations"), Violations);
    Result->SetNumberField(TEXT("instances"), Placed.Num());
    Result->SetNumberField(TEXT("unlistedInstances"), Unlisted);
    Result->SetNumberField(TEXT("unjudged"), Unjudged);
    OutVerdict = FailedTotal > 0 ? TEXT("fail") : Placed.Num() == 0 || Unjudged > 0 ? TEXT("inconclusive") : TEXT("pass");
    OutSummary = FailedTotal > 0 ? FString::Printf(TEXT("%d rule failure(s) across %d instance(s)"), FailedTotal, Placed.Num())
               : Placed.Num() == 0 ? FString(TEXT("no instance of a listed species to judge"))
               : Unjudged > 0 ? FString::Printf(TEXT("%d of %d instance(s) had no ground under them to judge"), Unjudged, Placed.Num())
                              : FString::Printf(TEXT("all %d instance(s) hold every rule"), Placed.Num());
    Result->SetStringField(TEXT("verdict"), OutVerdict);
    return Result;
}
} // namespace McpBiome

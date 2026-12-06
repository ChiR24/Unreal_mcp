// Copyright (c) 2025 EngineWire Contributors

#include "Biome/McpBiomeVerify.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include MCP_HIT_RESULT_HEADER

namespace McpBiome
{
namespace
{
// Whether the line, a cylinder of its radius, meets the instance's mesh bounds, in the instance's own frame: what it
// draws, not its collision, since grass with no collision still hides what is behind it. The segment's own distance to
// the box against the radius; growing the box by the radius on each axis instead reached past its corners by up to
// 1.4 radii and failed plants the solve had rightly kept clear.
bool BiomeCuts(const FSightline& Line, const FTransform& Transform, const UStaticMesh* Mesh)
{
    const FVector Scale = Transform.GetScale3D().GetAbs();
    const FVector Start = Transform.InverseTransformPosition(Line.From);
    const FVector End = Transform.InverseTransformPosition(Line.To);
    return SegmentToBoxDistance(Mesh->GetBoundingBox(), Start, End) <= Line.RadiusCm / FMath::Max(Scale.GetMin(), 0.01);
}
} // namespace

TArray<TSharedPtr<FJsonValue>> VerifySightlines(UWorld* World, const FSpec& Spec, AActor* Actor, const TArray<FTransform>& Transforms,
                                                const TArray<int32>& SpeciesOf, int32& OutBlocked)
{
    OutBlocked = 0;
    TArray<TSharedPtr<FJsonValue>> Out;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpBiomeSightline), true);
    Params.AddIgnoredActor(Actor);
    for (int32 LineIndex = 0; LineIndex < Spec.Sightlines.Num(); ++LineIndex)
    {
        const FSightline& Line = Spec.Sightlines[LineIndex];
        TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("name"), Spec.SightlineNames[LineIndex]);
        TArray<TSharedPtr<FJsonValue>> By;
        for (int32 Index = 0; Index < Transforms.Num() && By.Num() < 20; ++Index)
        {
            if (BiomeCuts(Line, Transforms[Index], Spec.Meshes[SpeciesOf[Index]]))
            {
                const FVector At = Transforms[Index].GetLocation();
                By.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s at (%.0f, %.0f, %.0f)"), *Spec.Species[SpeciesOf[Index]].Name, At.X, At.Y, At.Z)));
            }
        }
        // The rest of the level, the biome's own actor and the line's end actors passed through: a wall or hill there is not
        // the biome's doing, and the pillar looked from is not in its own way.
        FCollisionQueryParams LineParams = Params;
        for (int32 End = 2 * LineIndex; End <= 2 * LineIndex + 1 && End < Spec.SightlineEnds.Num(); ++End)
        {
            if (Spec.SightlineEnds[End])
            {
                LineParams.AddIgnoredActor(Spec.SightlineEnds[End]);
            }
        }
        FHitResult Hit;
        const bool bScene = World->LineTraceSingleByChannel(Hit, Line.From, Line.To, ECC_Visibility, LineParams);
        if (By.Num() > 0)
        {
            Entry->SetStringField(TEXT("status"), TEXT("blocked_by_biome"));
            Entry->SetArrayField(TEXT("blockedBy"), By);
            ++OutBlocked;
        }
        else if (bScene && Hit.GetActor())
        {
            Entry->SetStringField(TEXT("status"), TEXT("blocked_by_scene"));
            Entry->SetStringField(TEXT("sceneActor"), Hit.GetActor()->GetActorLabel());
        }
        else
        {
            Entry->SetStringField(TEXT("status"), TEXT("clear"));
        }
        Out.Add(MakeShared<FJsonValueObject>(Entry));
    }
    return Out;
}
} // namespace McpBiome

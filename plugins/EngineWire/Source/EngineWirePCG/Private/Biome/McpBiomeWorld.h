// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Biome/McpBiomeLandmarks.h"
#include "Dom/JsonObject.h"

class AActor;
class UStaticMesh;
class UWorld;

// What compile_biome and verify_biome read from the call and the level (McpBiomeSpec.cpp, McpBiomeGround.cpp).
namespace McpBiome
{
struct FSpec
{
    FBox2D Bounds = FBox2D(ForceInit);
    TArray<FSpecies> Species;
    TArray<UStaticMesh*> Meshes;     // Species[i]'s mesh
    TArray<FRoad> Roads;
    TArray<FString> RoadActors;
    TArray<FSightline> Sightlines;
    TArray<FString> SightlineNames;  // "from -> to", as the reply names them
    TArray<const AActor*> SightlineEnds; // each line's from and to actor (null for a point): the scene check passes through them
    TSet<const AActor*> GroundActors;
    TArray<FLandmark> Landmarks;     // laid before the plants, by relations (McpBiomeLandmarks.h)
    TArray<UStaticMesh*> LandmarkMeshes;
    TArray<FVector> WalkFrom;
    double WalkSlopeDeg = 30.0;
    double LandmarkGapCm = 200.0;
    double WalkwayCm = 120.0;        // the walk to each landmark, kept bare of plants this wide
    double LandmarkSeconds = 5.0;
    int32 LandmarkAnnealSteps = 400;
    int32 NavRounds = 4;             // layouts walked on a Recast nav mesh of the ground (0: the grid walk alone)
    double CellCm = 0.0;             // 0: chosen from the bounds
    int32 Seed = 0;
    int32 MaxInstances = 20000;
};

/** The call's bounds, species, roads, sightlines and ground; false with OutError and OutCode (INVALID_ARGUMENT,
    ASSET_NOT_FOUND, ACTOR_NOT_FOUND) when any of it does not read. */
bool ReadSpec(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FSpec& OutSpec, FString& OutError, FString& OutCode);

/** The ground under the bounds, one vertical trace per sample: a landscape (or a named ground actor) is ground, anything
    else solid an obstacle no plant stands on, nothing at all a gap. Ignore is passed through (the biome's own instances).
    OutObstacleSamples counts the samples an obstacle covers. */
FGround ReadGround(UWorld* World, const FSpec& Spec, const AActor* Ignore, int32& OutObstacleSamples);

/** The call's landmarks and the walk's settings (McpBiomeLandmarkSpec.cpp); false with OutError and OutCode. */
bool ReadLandmarks(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FSpec& OutSpec, FString& OutError, FString& OutCode);

/** The landmarks laid over InOutRequest's ground (McpBiomeLandmarkLay.cpp), walked on a nav mesh of World's agent, its
    roads and sightlines then made to keep them: footprints, walks and views. Report gains layout; false when no layout holds (layout.why). */
bool LayLandmarks(UWorld* World, const FSpec& Spec, FRequest& InOutRequest, FLandmarkSolve& Out, const TSharedPtr<FJsonObject>& Report);
/** Each view a landmark must be seen in, from its eye to its top where it stands; OutNames "eye -> landmark". */
TArray<FSightline> SeenLines(const FSpec& Spec, const TArray<FLandmarkPose>& Poses, TArray<FString>* OutNames);

/** The landmark whose mesh this is, or INDEX_NONE. */
int32 FindLandmark(const FSpec& Spec, const UStaticMesh* Mesh);

/** The species whose mesh this is, or INDEX_NONE. */
int32 FindSpecies(const FSpec& Spec, const UStaticMesh* Mesh);
} // namespace McpBiome

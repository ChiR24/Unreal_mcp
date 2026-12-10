// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Biome/McpBiomeWorld.h"
#include "Dom/JsonValue.h"

// verify_biome's judgement (McpBiomeVerify.cpp, McpBiomeSightlines.cpp), shared with compile_biome's proof.
namespace McpBiome
{
struct FGroundUnder
{
    bool bHit = false;
    bool bOnGround = false; // within 15 cm of the point traced from
    double Z = 0.0;
    double SlopeDeg = 0.0;
};
/** The first solid thing under At (Ignore passed through), as verify_biome judges each instance's ground. */
FGroundUnder TraceGroundUnder(UWorld* World, const FVector& At, const AActor* Ignore);
/** compile_biome, before writing: each solved instance whose ground in the level breaks its species' on_ground, slope or
    height rule (a fold or lip between the samples the solve read) is dropped, counted in Solved.Species[].OffGround. */
void KeepOnGround(UWorld* World, const FSpec& Spec, const FString& ActorName, FResult& Solved);

/** Every instance of a listed species on Actor's instanced static mesh components judged against Spec: verdict pass,
    fail or inconclusive (OutVerdict), rules {checked, failed}, violations (50 at most), sightlines. */
TSharedPtr<FJsonObject> Verify(UWorld* World, const FSpec& Spec, AActor* Actor, FString& OutVerdict, FString& OutSummary);

/** Each sightline: blocked_by_biome (an instance's mesh bounds stand in it, named), blocked_by_scene (something else
    in the level blocks the visibility trace first) or clear. OutBlocked counts the ones the biome blocks. */
TArray<TSharedPtr<FJsonValue>> VerifySightlines(UWorld* World, const FSpec& Spec, AActor* Actor, const TArray<FTransform>& Transforms,
                                                const TArray<int32>& SpeciesOf, int32& OutBlocked);
/** The landmarks on Actor judged where they stand (McpBiomeLandmarkVerify.cpp), Plants (each of species SpeciesOf) in
    their way: rules counted into Checked and Failed, each failure added to Violations; a row per landmark, and each view
    a landmark must be seen in (as VerifySightlines rows) in OutViews. */
TArray<TSharedPtr<FJsonValue>> VerifyLandmarks(UWorld* World, const FSpec& Spec, AActor* Actor, const TArray<FTransform>& Plants, const TArray<int32>& SpeciesOf,
                                               TMap<FString, int32>& Checked, TMap<FString, int32>& Failed, TArray<TSharedPtr<FJsonValue>>& Violations,
                                               TArray<TSharedPtr<FJsonValue>>& OutViews);
} // namespace McpBiome

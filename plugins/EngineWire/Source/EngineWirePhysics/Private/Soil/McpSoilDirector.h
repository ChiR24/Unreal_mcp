// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Soil/McpSoil.h"

// The soil's director Blueprint (McpSoilRecipe.cpp), plain engine nodes. BeginPlay: kc, kphi and n drawn once from the
// box for the Play; the ground hidden (the cells show the soil). Each body passes through the ground's own collision
// by a joint placed with it, free on every axis with collision between its two ends off (<prefix>_Pass<k>): the soil
// holds it up instead, everything else in the level still stops it, and a bedrock slab under the soil's depth too.
// Tick, per body: its sinkage below the soil's top; while it is in the soil, Bekker's force (the same formula,
// McpSoilModel.h) less a settling damping, pushed up through its centre; and the cells under it lowered to the rut it
// leaves (deepest so far: the soil does not spring back). SoilSink<k> and SoilRut<k> keep the body's sinkage and the
// rut's depth under its centre for the Play test.
namespace McpSoil
{
namespace Vars
{
constexpr const TCHAR* Lo = TEXT("SoilLo");
constexpr const TCHAR* Hi = TEXT("SoilHi");
constexpr const TCHAR* Kc = TEXT("SoilKc");
constexpr const TCHAR* Kphi = TEXT("SoilKphi");
constexpr const TCHAR* N = TEXT("SoilN");
constexpr const TCHAR* Bodies = TEXT("SoilBodies");
constexpr const TCHAR* Cells = TEXT("SoilCells");
constexpr const TCHAR* Ground = TEXT("SoilGround");
constexpr const TCHAR* Depth = TEXT("SoilDepth");
constexpr const TCHAR* SinkPrefix = TEXT("SoilSink");
constexpr const TCHAR* RutPrefix = TEXT("SoilRut");
} // namespace Vars

constexpr double CellThicknessCm = 20.0;
constexpr double CellLiftCm = 0.5; // the cells' top stands this far over the ground's, which the game hides

/** A cell's centre height for the rut Depth (cm) under it. */
inline double CellZ(const FSpec& Spec, double Depth) { return Spec.Top + CellLiftCm - 0.5 * CellThicknessCm - Depth; }

TSharedPtr<FJsonObject> DirectorRecipe(const FSpec& Spec, const TArray<FSinkage>& Sink);

/** compile_soil_sinkage's names and paths (McpSoilCompile.cpp), every refusal made before its first write. */
struct FSoilPlan
{
    FString Prefix, Name, BlueprintPath, Folder, MaterialPath; // Name: the director's label, Prefix_Director
};
bool PlanSoil(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, FSoilPlan& Out, FString& Why, FString& Code);
/** The proven soil written and the reply sent: the assets first (the director Blueprint, the soil's material, each
 *  saved), then the level's edits as one undo step, taken back on a failure. */
void CompileSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload, UWorld& World,
                 const FSoilPlan& Plan, const FSpec& Spec, const TArray<FSinkage>& Sink, const TSharedPtr<FJsonObject>& Report);

/** The soil-coloured material's asset name for a soil. */
FString SoilMaterialName(const FString& Soil);
/** The material at Plan.MaterialPath (made once with the material tools and kept), checked saved when made now. */
class UMaterial* SoilMaterial(UEngineWireSubsystem& Bridge, const FString& RequestId, const FSoilPlan& Plan, const FString& Soil, FString& Why, FString& Code);

struct FBuilt
{
    AActor* Cells = nullptr;
    class UInstancedStaticMeshComponent* Ism = nullptr;
    AActor* Bedrock = nullptr;
    TArray<TSharedPtr<FJsonObject>> Before; // per body: what the compile changed, as it was
};
/** Inside the compile's undo step: the last build of Plan.Prefix taken away (its own actors: the soil tag and its exact
 *  labels, in levels the caller may see), the heightfield's cells (Prefix_Cells), the bedrock slab under the soil's
 *  depth (Prefix_Bedrock) and each body's pass through the ground (Prefix_Pass<k>) placed, and the bodies set to
 *  simulate at their mass. */
bool BuildSoil(UWorld& World, const FSpec& Spec, const FSoilPlan& Plan, class UMaterial& Material, FBuilt& Out, FString& Why, FString& Code);
} // namespace McpSoil

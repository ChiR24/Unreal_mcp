// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Soil/McpSoil.h"

// The soil's director Blueprint (McpSoilRecipe.cpp), plain engine nodes. BeginPlay: kc, kphi and n drawn from the box; the ground hidden (the cells show the soil);
// each body set to pass through the ground's own collision (the soil holds it up instead; a bedrock slab under the
// soil's depth still stops it). Tick, per body: its sinkage below the soil's top; while it is in the soil, Bekker's
// force (the same formula, McpSoilModel.h) less a settling damping, pushed up through its centre; and the cells under
// it lowered to the rut it leaves (deepest so far: the soil does not spring back). SoilSink<k> and SoilRut<k> keep the
// body's sinkage and the rut's depth under its centre for the Play test.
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

struct FBuilt
{
    AActor* Cells = nullptr;
    class UInstancedStaticMeshComponent* Ism = nullptr;
    AActor* Bedrock = nullptr;
    FString Material;
};
/** The heightfield's cells (Prefix_Cells, a soil-coloured material made with the material tools in Folder), the bedrock
 *  slab under the soil's depth (Prefix_Bedrock) and the bodies set to simulate at their mass. */
bool BuildSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, UWorld& World, const FSpec& Spec, const FString& Prefix, const FString& Folder, FBuilt& Out,
               FString& Why, FString& Code);
} // namespace McpSoil

// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Fire/McpFire.h"

class UInstancedStaticMeshComponent;
class UMaterialParameterCollection;

// The fire director: an Actor Blueprint of plain engine nodes (McpFireRecipe.cpp) whose class defaults hold the grid.
// When Play starts it draws each weather axis uniformly from the box, computes every fuel's state and every step's
// rate by McpFireModel.h's formulas, then burns: each tick the cells whose arrival is due relax their steps (as
// Dijkstra's edges, repeated until nothing changes, so every arrival recorded is the least travel time exactly) and
// light their instance in the cells' instanced mesh; the fire clock (game seconds since the start) goes to the look's
// parameter collection. FireWatch<i> is the arrival (fire minutes) of watched cell i once it burns, -1 before.
namespace McpFire
{
namespace Vars
{
inline const TCHAR* const Cells = TEXT("FireCells");
inline const TCHAR* const Clock = TEXT("FireClockCollection");
inline const TCHAR* const TimeScale = TEXT("FireTimeScale");  // fire minutes per game second
inline const TCHAR* const Nx = TEXT("FireNx");
inline const TCHAR* const Ny = TEXT("FireNy");
inline const TCHAR* const CellCm = TEXT("FireCellCm");
inline const TCHAR* const MaxSlope = TEXT("FireMaxSlope");
inline const TCHAR* const Lo = TEXT("FireWeatherLo");
inline const TCHAR* const Hi = TEXT("FireWeatherHi");
inline const TCHAR* const Drawn = TEXT("FireWeather");      // the weather this Play drew, by axis
inline const TCHAR* const StepX = TEXT("FireStepX");
inline const TCHAR* const StepY = TEXT("FireStepY");
inline const TCHAR* const Run = TEXT("FireStepRunCm");
inline const TCHAR* const StepDx = TEXT("FireStepDX");      // the stencil as doubles
inline const TCHAR* const StepDy = TEXT("FireStepDY");
inline const TCHAR* const FuelB = TEXT("FireFuelB");
inline const TCHAR* const CoverF = TEXT("FireFuelCoverF");
inline const TCHAR* const InvB = TEXT("FireFuelInvB");
inline const TCHAR* const FoverC = TEXT("FireFuelFoverC");
inline const TCHAR* const BedK = TEXT("FireFuelBed");     // each fuel's FuelState coefficients, BedStride a fuel
inline const TCHAR* const R0 = TEXT("FireFuelR0");
inline const TCHAR* const PhiCap = TEXT("FireFuelPhiCap");
inline const TCHAR* const Midflame = TEXT("FireFuelMidflame");
inline const TCHAR* const Fuel = TEXT("FireCellFuel");
inline const TCHAR* const Z = TEXT("FireCellZ");
inline const TCHAR* const Gx = TEXT("FireCellGx");
inline const TCHAR* const Gy = TEXT("FireCellGy");
inline const TCHAR* const PhiS = TEXT("FireCellPhiS");
inline const TCHAR* const Ux = TEXT("FireCellUx");
inline const TCHAR* const Uy = TEXT("FireCellUy");
inline const TCHAR* const Uz = TEXT("FireCellUz");
inline const TCHAR* const Rate = TEXT("FireStepRate");
inline const TCHAR* const Half = TEXT("FireStepHalfFt");
inline const TCHAR* const Nb = TEXT("FireStepTo");
inline const TCHAR* const Arrival = TEXT("FireArrival");
inline const TCHAR* const Relaxed = TEXT("FireRelaxed");
inline const TCHAR* const Start = TEXT("FireStart");
inline const TCHAR* const Now = TEXT("FireNow");
inline const TCHAR* const Changed = TEXT("FireChanged");
inline const TCHAR* const Sweeps = TEXT("FireSweepsPerTick");
inline const TCHAR* const WatchCells = TEXT("FireWatchCells");
inline const TCHAR* const ClockName = TEXT("FireClock");     // the collection's scalar
inline const TCHAR* const WatchPrefix = TEXT("FireWatch");
inline const TCHAR* const M[5] = {TEXT("FireM1"), TEXT("FireM10"), TEXT("FireM100"), TEXT("FireHerb"), TEXT("FireWoody")};
inline const TCHAR* const Wind = TEXT("FireWindFtMin");
inline const TCHAR* const ToX = TEXT("FireToX");
inline const TCHAR* const ToY = TEXT("FireToY");
} // namespace Vars

/** The recipe that writes Grid and Box into a director Blueprint, watching Watch. */
TSharedPtr<FJsonObject> DirectorRecipe(const FGrid& Grid, const FWeatherBox& Box, double TimeScale, const TArray<int32>& Watch);

/** The look (McpFireLook.cpp): the fire clock's parameter collection and the cells' material, made through the
 *  material tools in Folder; the cells' actor (Label) placed with an instance per cell, its custom data the cell's
 *  ignition on the fire clock (Preview: arrivals in fire minutes, shown at PreviewSeconds of the clock). False with
 *  Why, Code. */
struct FLook
{
    AActor* Actor = nullptr;
    UInstancedStaticMeshComponent* Cells = nullptr;
    UMaterialParameterCollection* Clock = nullptr;
    FString Material;
};
bool ApplyLook(UEngineWireSubsystem& Bridge, const FString& RequestId, UWorld& World, const FGrid& Grid, const FString& Folder, const FString& Label,
               const TArray<double>& Preview, double TimeScale, double PreviewSeconds, FLook& Out, FString& Why, FString& Code);
} // namespace McpFire

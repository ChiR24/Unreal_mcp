// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/Solvers/Validated/McpInterval.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// animation_physics audit_soil_sinkage and compile_soil_sinkage: soft ground that bodies sink into, after Bekker's
// pressure-sinkage law p = (kc / b + kphi) z^n with Wong's soil values. A flat plate of least side b sinks until
// p times its area carries its weight; a rigid wheel resting on the soil until the pressure over its contact arc,
// integrated, does (W = 2 b R k Int_0^theta0 (R (cos t - cos theta0))^n cos t dt). With the soil a box of ranges
// (kc, kphi, n), each body's sinkage is proven to lie in an interval: outward-rounded interval arithmetic over the box,
// the wheel's integral bounded by the left and right sums of its decreasing integrand, the root bracketed by
// bisection. The compile lays a runtime heightfield over the ground (instanced cells a director Blueprint lowers under
// each body: the rut) and runs the law in game as the force that holds each body up, so the body comes to rest where
// the law says; a kept Play test checks each body's sinkage and the rut under it against the proven interval, once
// the slowest of the box's centre and corners has settled as the game runs it.
namespace McpSoil
{
using McpValidated::FInterval;

constexpr const TCHAR* Tag = TEXT("EngineWire physics soil");
constexpr int32 WheelSteps = 16; // the wheel integral's rectangles, in the proof and in game alike
constexpr double FrameSeconds = 1.0 / 30.0, MaxOmegaDt = 0.5, Zeta = 0.7;
constexpr double SettleCm = 0.05;       // the Play test's slack around a proven sinkage
constexpr double MaxHoldSeconds = 60.0; // the longest a Play test holds
constexpr int32 MaxCells = 6400;

/** The Play test's hold for bodies whose slowest sampled soil settles in Seconds: half as long again and a second,
 *  at least 6 and at most MaxHoldSeconds. A body that takes more than (MaxHoldSeconds - 1) / 1.5 does not settle in
 *  game (FSinkage::SettleSeconds -1). */
inline double HoldFor(double Seconds) { return FMath::Clamp(FMath::CeilToDouble(1.5 * Seconds + 1.0), 6.0, MaxHoldSeconds); }
inline double SettleHorizon() { return (MaxHoldSeconds - 1.0) / 1.5; }

/** Bekker's soil values: kc kN/m^(n+1), kphi kN/m^(n+2), n; each a range. */
struct FSoil
{
    FString Name;
    FInterval Kc = FInterval(0.0), Kphi = FInterval(0.0), N = FInterval(1.0);
};
/** Wong (2008, Theory of Ground Vehicles, Table 2.3) soils by name; false when Name is not one. */
bool NamedSoil(const FString& Name, FSoil& Out);
const TArray<FString>& SoilNames();

enum class EShape : uint8 { Plate, Wheel };

struct FBody
{
    FString Name;
    AActor* Actor = nullptr;
    EShape Shape = EShape::Plate;
    double MassKg = 0.0;
    double LowCm = 0.0;                          // centre to the lowest point
    FVector2D Half = FVector2D::ZeroVector;      // plate: half extents along X and Y (cm)
    double RadiusCm = 0.0, WidthCm = 0.0;        // wheel
    FVector2D Axle = FVector2D(0.0, 1.0);        // wheel: its axle in plan
    FVector Start = FVector::ZeroVector;
    double SurfaceZ = 0.0;                        // the soil's top under it
};

struct FSpec
{
    FSoil Soil;
    TArray<FBody> Bodies;
    AActor* Ground = nullptr;
    FVector2D Min = FVector2D::ZeroVector;
    double Top = 0.0, CellCm = 25.0, DepthCm = 100.0, Gravity = 980.0;
    int32 Nx = 0, Ny = 0;
    int32 Samples = 64;
};

struct FSinkage
{
    FInterval Z = FInterval(0.0);   // proven, cm
    double SeenLo = 0.0, SeenHi = 0.0; // the sampled soils' range
    double Nominal = 0.0;           // at the box's centre
    double PressureKPa = 0.0;       // the weight over the plate's area, or over the wheel's contact at the nominal sinkage
    double Damping = 0.0;           // kg/s: the director's settling damping
    double Omega = 0.0;             // rad/s, the stiffest soil's settle rate
    double DeepestCm = 0.0;         // the most it can sink on the way down (energy: the soil's work cannot pass the weight's)
    double BekkerRollingCm = -1.0;  // wheels: Bekker's closed form for a rolling wheel's sinkage, for comparison (-1: none, n of 3 or more)
    double SettleSeconds = -1.0;    // the slowest of the box's centre and corners to stay within SettleCm of its rest, in game (-1: not by SettleHorizon)
    int32 Outside = 0;              // sampled soils whose sinkage fell outside Z (an error of this action)
    bool bBounded = true;           // false: it may sink past its axle or through the soil's depth
    FString Why;
};

/** Whether the game's per-frame force makes the body ring instead of settling. */
inline bool Rings(const FSinkage& S) { return S.Omega * FrameSeconds > MaxOmegaDt; }

/** The heightfield over a ground of SizeCm at CellCm: false with Why past MaxCells (counted as doubles, so no size wraps). */
bool SoilGrid(const FVector2D& SizeCm, double CellCm, int32& Nx, int32& Ny, FString& Why);

/** The soil's force on the body at sinkage Z (cm), in engine units (kg cm/s^2), for one soil (Offset 0.5: the
 *  midpoint rule the game runs). */
double ForceAt(const FBody& B, double Z, double Kc, double Kphi, double N);
FSinkage Prove(const FSpec& Spec, const FBody& B);

bool ReadSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& Why, FString& Code);
TSharedPtr<FJsonObject> Report(const FSpec& Spec, const TArray<FSinkage>& Sink);

bool HandleAuditSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpSoil

// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Environment/Zones/McpZones.h"

class AActor;
class ADecalActor;
class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// Weathering by exposure and the decals it leaves: build_environment compile_weathering and audit_decals. Exposure is
// gamma-ton tracing (Chen et al. 2005, "Visual simulation of weathering by gamma-ton tracing"): particles carrying a
// weathering agent are shot from the sky or the ground at the actors asked, and where they land on one the agent is
// deposited; rain then runs down a face it cannot sit on (a streak under every ledge, nothing under an overhang's
// shelter), dust settles on what faces up, splash rises a short way up from the ground. Each layer's decals go where
// its agent gathered most, spaced, and the decals are proved by audit_decals. Bins and Pick are pure.
namespace McpWeathering
{
enum class EAgent : uint8
{
    Rain,
    Dust,
    Splash,
};

// Deposits gathered on cells of a surface: a cell is a cube of space and the axis its surface faces.
struct FBin
{
    FVector SumPosition = FVector::ZeroVector;
    FVector SumNormal = FVector::ZeroVector;
    double Amount = 0.0;
    int32 Hits = 0;
    const AActor* Actor = nullptr;

    FVector Position() const { return Hits > 0 ? SumPosition / Hits : FVector::ZeroVector; }
    FVector Normal() const { return SumNormal.GetSafeNormal(); }
};

struct FBins
{
    double CellCm = 50.0;
    TMap<uint64, FBin> Cells;
    int32 Shot = 0, Landed = 0, Sheltered = 0;   // particles shot, landing on a target, stopped by something else first
    bool bTimedOut = false;

    /** The cell Position falls in on the face its Normal is nearest (one of six). */
    uint64 Key(const FVector& Position, const FVector& Normal) const;
    void Deposit(const FVector& Position, const FVector& Normal, double Amount, const AActor* Actor);
    double MaxAmount() const;
};

/** Down the surface whose normal is Normal: the way water runs on it, zero on a face level enough to hold it. */
FVector Downhill(const FVector& Normal, double HoldsAboveZ = 0.7);

struct FSpot
{
    FVector Position = FVector::ZeroVector;
    FVector Normal = FVector::UpVector;
    double Share = 0.0;   // its amount over the most any cell gathered
    const AActor* Actor = nullptr;
};

/** Up to Count cells, most gathered first, holding at least MinShare of the most, none within Spacing of another. */
TArray<FSpot> Pick(const FBins& Bins, double MinShare, double Spacing, int32 Count);

struct FTraceSpec
{
    EAgent Agent = EAgent::Rain;
    int32 Particles = 4000;
    FVector RainDirection = FVector(0.2, 0.0, -1.0);
    int32 Seed = 1;
    double CellCm = 50.0;
    int32 FlowSteps = 12;
    double Deadline = 0.0;   // FPlatformTime::Seconds() past which no more are shot
};

/** Particles of Spec's agent shot at the union of Targets' bounds, deposited where they land on one of them
    (McpWeatherTrace.cpp). */
FBins Trace(UWorld* World, const TArray<AActor*>& Targets, const FTraceSpec& Spec);

// Wear laid as a map (the plan's E3 for wear placement): the traced cells of each face plane are one grid, and each
// cell is given a layer or left clean by the zoning collapse (McpZones::SolveAllowed): a layer only where its agent
// gathered at least its minShare, clean only where no layer's requireShare is reached, and layers kept apart never in
// side by side cells (a layer kept from itself never abuts). One decal goes on each cell given a layer.
struct FWearLayer
{
    EAgent Agent = EAgent::Rain;
    FString Name;
    double MinShare = 0.3, RequireShare = 2.0;   // a share over 1 is never reached: never required
};

struct FWearSpec
{
    TArray<FWearLayer> Layers;
    McpZones::FZoneSpec Zones;   // one zone per layer, then the clean zone; apart pairs by layer index
    double CellCm = 150.0;
};

struct FWearPlan
{
    TArray<TArray<FSpot>> Spots;   // per layer, a spot for each cell given it
    int32 Planes = 0, Cells = 0, Required = 0, Backtracks = 0, Laid = 0;
    bool bSolved = false;
    FString Why;
};

/** The wear asked: payload wear {cellCm, seed, maxBacktracks, cleanWeight, apart: [[layer, layer]]} over its layers
    [{name, agent, minShare, requireShare, weight}]; false without wear (bAsked false) or with why at a bad field. */
bool ReadWear(const TSharedPtr<FJsonObject>& Payload, FWearSpec& Out, bool& bAsked, FString& OutWhy);
/** Each face plane's cells laid by the collapse from Traced (each layer's agent binned at Spec.CellCm). */
FWearPlan LayWear(const FWearSpec& Spec, const TMap<EAgent, FBins>& Traced, double Deadline);

/** A face cell's place: X, Y, Z cell coordinates and the face (axis * 2, + 1 facing down the axis), as FBins::Key. */
FIntVector4 CellOf(const FVector& Position, const FVector& Normal, double CellCm);

/** audit_decals' wear rule on decals as they stand: with wear and layers in Payload, no two decals of layers kept
    apart in side by side cells of one face plane of one surface. Checked counts the decals of a wear layer. */
int32 JudgeWear(const TArray<const ADecalActor*>& Decals, const TArray<const AActor*>& Surfaces, const TSharedPtr<FJsonObject>& Payload, int32& OutChecked,
                TArray<FString>& OutViolations);

/** audit_decals' rules on Decals (McpDecalAudit.cpp): verdict pass, fail or inconclusive with each rule's tally. */
TSharedPtr<FJsonObject> AuditDecals(UWorld* World, const TArray<ADecalActor*>& Decals, const TSharedPtr<FJsonObject>& Payload);

/** The angle in degrees between where a decal projects (its +X) and into the surface it lands on (Normal reversed). */
double FacingDeg(const FVector& Projects, const FVector& Normal);

bool HandleAuditDecals(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileWeathering(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpWeathering

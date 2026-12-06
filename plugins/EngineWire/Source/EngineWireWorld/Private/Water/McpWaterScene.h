// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "Water/McpBuoyancy.h"

class AActor;
class UPrimitiveComponent;
class USplineComponent;
class UWorld;

// The open level's water as the Water plugin holds it, read by reflection (the World pack links no Water module): its
// water bodies with their splines and spline metadata, the water zones that render them, and the actors floated by a
// buoyancy component. Shared by verify_water, generate_rivers, fit_buoyancy and the underwater actions.
namespace McpWater
{
enum class EKind : uint8
{
	River,
	Lake,
	Ocean,
	Custom,
};

const TCHAR* KindName(EKind Kind);

struct FBody
{
	AActor* Actor = nullptr;
	EKind Kind = EKind::Custom;
	USplineComponent* Spline = nullptr;
	UObject* Component = nullptr;  // the UWaterBodyComponent
	UObject* Metadata = nullptr;   // the UWaterSplineMetadata (Depth, RiverWidth, WaterVelocityScalar per spline point)
};

struct FFloater
{
	AActor* Actor = nullptr;
	UObject* Buoyancy = nullptr;            // the UBuoyancyComponent
	UPrimitiveComponent* Body = nullptr;    // the component it floats (the actor's root primitive)
	TArray<McpBuoyancy::FPontoon> Pontoons; // relative to the estimated centre of mass
	TArray<FVector> PontoonWorld;           // the pontoons' centres in the level
	double Coefficient = 0.0;
	double MaxForce = 0.0;
	double MassKg = 0.0;
	FVector CentreOfMass = FVector::ZeroVector;  // world
	bool bSimulates = false;
};

struct FScene
{
	TArray<FBody> Bodies;
	TArray<AActor*> Zones;
	bool bHasZoneClass = false;  // the engine's water renders only inside a water zone (UE 5.1 on)
	TArray<FFloater> Floaters;
	double GravityCm = 980.0;  // the world's gravity pulling down, cm/s2 (its WorldSettings' GravityZ, negated)
};

/** Reads the level's water; false when the Water plugin's classes are not loaded. */
bool Read(UWorld* World, FScene& Out);

/** The body's spline metadata value (Depth, RiverWidth, WaterVelocityScalar) at a spline input key, else Default. */
double MetadataAt(const FBody& Body, FName Curve, float InputKey, double Default);

/** The water surface's height near Location: the spline's height at its closest point (lakes and oceans are level). */
double SurfaceZ(const FBody& Body, const FVector& Location);

/** Whether a point lies over the body's water: inside a lake's or custom body's shore, within a river's half width,
 *  anywhere for an ocean (which reaches out to its zone's edge). */
bool Covers(const FBody& Body, const FVector& Location);

/** The water a point floats on: of the bodies covering it, the one whose surface is highest, as the buoyancy component
 *  takes the body it is most immersed in (an ocean around a lake does not win over the lake above it). */
const FBody* Under(const FScene& Scene, const FVector& Location);

/** The shoreline or centre line sampled every StepCm in the level, in spline order. */
TArray<FVector> Sample(const USplineComponent* Spline, double StepCm, bool bClosed);

/** How a floater's body meets a water body's collision. The Water plugin tells a buoyancy component it is in water only
 *  from an overlap event between the two (AWaterBody::NotifyActorBeginOverlap), so a pair that blocks or ignores each
 *  other never floats. Response is the lower of each one's response to the other's object type, on the water's collider
 *  that comes closest to overlapping. */
struct FContact
{
	UPrimitiveComponent* Collider = nullptr;
	ECollisionResponse Response = ECR_Ignore;
	bool bWaterOverlapEvents = false;
	bool bBodyQueries = false;  // the body's collision takes part in queries (overlaps need it)
};
FContact Contact(const UPrimitiveComponent* Body, const FBody& Water);

/** Makes Body overlap the water: object type PhysicsBody where the water overlaps that and not the body's own type, an
 *  Overlap response where the body ignores the water's type, queries on, and overlap events. Returns what changed. */
TArray<FString> MakeOverlap(UPrimitiveComponent* Body, const FBody& Water);

/** The zone whose extent holds Location in plan, or null. */
AActor* ZoneAt(const FScene& Scene, const FVector& Location);
} // namespace McpWater

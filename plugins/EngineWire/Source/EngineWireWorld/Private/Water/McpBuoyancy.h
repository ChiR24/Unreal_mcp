// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// Whether a body with the Water plugin's buoyancy floats, the part of verify_water and fit_buoyancy that never touches
// the engine. It follows UBuoyancyComponent::ComputeBuoyancy: each pontoon is a sphere whose force is the submerged
// cap's volume pi/3 h^2 (3r - h) times BuoyancyCoefficient, capped at MaxBuoyantForce, then times the pontoon's share of
// a unit mass spread over the pontoons so their moments balance about the centre of mass (the plugin's sprung masses;
// here the least-norm solution of those balance equations, which is the same split for any symmetric layout). At rest
// on still water the forces balance the weight m g; the water line that does it is found by bisection.
namespace McpBuoyancy
{
struct FPontoon
{
	FVector Local = FVector::ZeroVector;  // centre relative to the centre of mass, cm, in the body's frame
	double Radius = 100.0;
};

/** The volume of a sphere of Radius under a water line Depth above its bottom (0 to 2 Radius), cm3. */
double CapVolume(double Radius, double Depth);

/** Each pontoon's share of the weight: shares sum to 1 and balance pitch and roll about the centre of mass. */
TArray<double> Shares(const TArray<FPontoon>& Pontoons);

struct FRest
{
	bool bFloats = false;
	double MaxForce = 0.0;      // with every pontoon under, the units of m g (kg cm/s2)
	double Weight = 0.0;        // m g
	double WaterLineZ = 0.0;    // above the centre of mass, where the body rests (when it floats)
	double Submerged = 0.0;     // share of the pontoons' height under water at rest (0-1)
	bool bStable = true;        // every share is positive: the pontoons surround the centre of mass
	double CoefficientToFloat = 0.0;  // the BuoyancyCoefficient that would float it at half the pontoons' height
};

FRest Rest(const TArray<FPontoon>& Pontoons, double Coefficient, double MaxBuoyantForce, double MassKg, double GravityCm = 980.0);

/** The BuoyancyCoefficient that rests the body with its water line Draft cm above the pontoons' lowest point. */
double CoefficientForDraft(const TArray<FPontoon>& Pontoons, double MassKg, double Draft, double GravityCm = 980.0);
} // namespace McpBuoyancy

// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Flight/McpFlight.h"

class AActor;
class UPrimitiveComponent;
class UWorld;

// compile_flight's request (McpFlightSpec.cpp).
namespace McpFlight
{
struct FSpec
{
    AActor* Aircraft = nullptr;
    UPrimitiveComponent* Body = nullptr;
    FAircraft Model;          // mass and inertia from the body, or the overrides below
    double Speed = 0.0;       // trim speed, cm/s
    TCHAR Category = TEXT('B');
    bool bTune = false;
    double GustCms = 0.0;
    double MassKg = 0.0;      // > 0: the body's mass is set to it
    FVector Inertia = FVector::ZeroVector; // > 0: the body's inertia is scaled to it (kg cm^2 about x, y, z)
    double ProductRatio = 0.0;
};

/** The whole request; false with Why and Code (ACTOR_NOT_FOUND, NO_PHYSICS_BODY, INVALID_ARGUMENT). */
bool ReadFlightSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& Why, FString& Code);

/** Makes the body one Chaos flies as the model assumes: movable, simulating, gravity on, no damping, no inertia
 *  conditioning, and the mass and inertia overrides applied; then reads its mass and inertia back into Spec.Model. */
bool PrepareBody(FSpec& Spec, FString& Why);
} // namespace McpFlight

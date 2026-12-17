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

/** Where compile_flight writes and places its director, settled before anything is written (McpFlightDirectors.cpp). */
struct FPlacement
{
    FString Name;               // the director's label: actorName, else <aircraft label>_Flight
    FString Path;               // blueprintPath, else a Blueprint of its own under /Game/Flight/<level>/
    AActor* Director = nullptr; // the placed director of that name, of that Blueprint, when there is one (before it is compiled)
};

/** False with Why and Code, writing nothing: NOT_AN_ACTOR_BLUEPRINT or a path code (ENGINE_CONTENT, PATH_NOT_PERMITTED,
 *  INVALID_PATH, ASSET_ALREADY_EXISTS) for the Blueprint, ACTOR_NAME_TAKEN when another actor answers to the name,
 *  DIRECTOR_IN_USE when the director of that name flies another aircraft, BLUEPRINT_IN_USE when the Blueprint serves
 *  another actor (McpPhysicsDirector::Claim). */
bool PlaceDirector(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, FPlacement& Out, FString& Why, FString& Code);

/** The kept Play test's facts (at windows, judged in the running game only): steady level flight at game times 1, 2
 *  and 3 s: the height held within ToleranceCm, the pitch within a tenth of a degree, and the distance flown along the
 *  heading within ToleranceCm plus two frames of flight (the Play test steps at 20 fps). */
TArray<FString> PlayFacts(const AActor& Aircraft, const FTrim& Trimmed, double ToleranceCm);

/** Makes the body one Chaos flies as the model assumes: movable, simulating, gravity on, no damping, no inertia
 *  conditioning, and the mass and inertia overrides applied; then reads its mass and inertia back into Spec.Model. */
bool PrepareBody(FSpec& Spec, FString& Why);
} // namespace McpFlight

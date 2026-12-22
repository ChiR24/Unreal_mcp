// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Flight/McpFlight.h"
#include "McpPhysicsDirector.h"

#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UWorld;

// compile_flight's request (McpFlightSpec.cpp).
namespace McpFlight
{
struct FSpec
{
    /** The aircraft, held weakly and never its body: an undo or a construction script rerun of a Blueprint aircraft
     *  makes its root anew, so the body is read from the aircraft whenever it is needed (BodyOf). */
    TWeakObjectPtr<AActor> Aircraft;
    FString AircraftLabel;    // to find it again by name (a Blueprint compile reinstances placed actors)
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

/** Plans the compile's director before anything is written (McpFlightDirectors.cpp): McpPhysicsDirector::PlanDirector
 *  for the director named actorName, else <aircraft label>_Flight, running blueprintPath, else a Blueprint of its own
 *  under /Game/Flight/<level>/, standing in the aircraft's level (a placed one running another Blueprint, or standing
 *  in another level, is replaced there). False with Why and Code: PlanDirector's codes
 *  (ACTOR_NAME_TAKEN, BLUEPRINT_IN_USE, PATH_NOT_PERMITTED, NOT_AN_ACTOR_BLUEPRINT and the path codes), DIRECTOR_IN_USE
 *  when the director of that name flies another aircraft, AIRCRAFT_FLOWN when another placed flight director already
 *  flies this aircraft, one the editor has not loaded among them (McpPhysicsDirector::UnloadedReferrer; named only when
 *  the caller may see it). */
bool PlanFlightDirector(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, McpPhysicsDirector::FDirectorPlan& Out, FString& Why,
                        FString& Code);

/** The kept Play test's facts (at windows, judged in the running game only): steady level flight at game times 1, 2
 *  and 3 s: the height held within ToleranceCm, the pitch within a tenth of a degree, and the distance flown along the
 *  heading within ToleranceCm plus two frames of flight (the Play test steps at 20 fps). */
TArray<FString> PlayFacts(const AActor& Aircraft, const FTrim& Trimmed, double ToleranceCm);

/** Makes the body of Aircraft (the primitive at its root, read now) one Chaos flies as the model assumes: movable,
 *  simulating, gravity on, no damping, no inertia conditioning, and the mass and inertia overrides applied; then reads
 *  its mass and inertia back into Spec.Model. False with Why when it has no such body. */
bool PrepareBody(AActor& Aircraft, FSpec& Spec, FString& Why);
} // namespace McpFlight

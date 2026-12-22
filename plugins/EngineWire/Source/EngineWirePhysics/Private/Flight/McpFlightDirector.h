// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Flight/McpFlight.h"

class AActor;
class UClass;
class UPrimitiveComponent;

// The flight director: an Actor Blueprint whose graph (McpFlightRecipe.cpp) applies the aerodynamic forces and
// moments of the model to the aircraft's physics body every tick, and whose variables hold the aircraft it flies. The
// body is never held across the editor: it is the primitive at the aircraft's root, read when Play begins (and by the
// audit when it runs), since a Blueprint aircraft's construction script makes its root anew whenever it reruns
// (moving it in the editor, an undo, reopening the level).
// Chaos integrates the rigid body and applies gravity; the director adds lift, drag, side force, thrust and the three
// moments, so the game flies the model the proofs are about. compile_flight writes it; audit_flight reads the aircraft
// back from the placed director and its body, so the audit judges what the game will run.
namespace McpFlight
{
inline const TCHAR* const Tag = TEXT("EngineWire flight");

namespace Vars
{
inline const TCHAR* const Aircraft = TEXT("FlightAircraft");
inline const TCHAR* const Body = TEXT("FlightBody"); // set at BeginPlay from the aircraft's root
inline const TCHAR* const Elevator = TEXT("FlightElevator");
inline const TCHAR* const Aileron = TEXT("FlightAileron");
inline const TCHAR* const Rudder = TEXT("FlightRudder");
inline const TCHAR* const Throttle = TEXT("FlightThrottle");
inline const TCHAR* const TrimSpeed = TEXT("FlightTrimSpeed");
inline const TCHAR* const TrimAlpha = TEXT("FlightTrimAlpha");
inline const TCHAR* const StartInTrim = TEXT("FlightStartInTrim");
inline const TCHAR* const Build = TEXT("Flight"); // FlightBuild and FlightLevelBuild (McpPhysicsDirector::AddBuildVariables)
} // namespace Vars

/** One number of the aircraft: its key in the request's derivatives (or geometry) and its director variable. */
struct FField
{
    const TCHAR* Key;
    const TCHAR* Var;
    double FAircraft::*Member;
};
/** Every aircraft number the director holds (mass, inertia and gravity come from the body and the world instead). */
TConstArrayView<FField> Fields();

/** The recipe that writes Aircraft, trimmed by Trim, into a director Blueprint. */
TSharedPtr<FJsonObject> DirectorRecipe(const FAircraft& Aircraft, const FTrim& Trim);

/** Whether Actor is a flight director (its class holds the director's FlightAircraft and FlightBody), whatever
 *  Blueprint it runs; the class alone for an actor the editor has not loaded. */
bool IsFlightDirector(const AActor& Actor);
bool IsFlightDirector(const UClass& Class);

/** The aircraft a director's FlightAircraft names, if any is live. */
AActor* FlownBy(const AActor& Director);

/** The aircraft a placed director flies: its numbers from the director's variables, mass and inertia from the body of
 *  the aircraft it flies (BodyOf, MassOf), gravity from the world; the trim speed it starts at in OutSpeed. False with
 *  Why when the director holds no aircraft or its body is not one Chaos can simulate. */
bool ReadDirector(const AActor& Director, FAircraft& Out, double& OutSpeed, double& OutProductRatio, FString& Why);

/** The aircraft's body: the primitive at the root of Actor; null when it has none. */
UPrimitiveComponent* BodyOf(const AActor& Actor);

/** Body's mass (kg) and principal inertia (kg cm^2) into Out, and the largest product of inertia about the body's own
 *  axes relative to its moments; false with Why when it has none (no collision that counts toward mass). */
bool MassOf(const UPrimitiveComponent& Body, FAircraft& Out, double& OutProductRatio, FString& Why);
} // namespace McpFlight

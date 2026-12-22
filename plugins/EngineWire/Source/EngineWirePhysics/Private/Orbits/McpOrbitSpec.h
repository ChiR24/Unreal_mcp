// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "McpPhysicsDirector.h"
#include "Orbits/McpOrbit.h"

class AActor;
class UClass;
class UWorld;

// compile_orbits' request (McpOrbitSpec.cpp, McpOrbitElements.cpp) and its director (McpOrbitPlace.cpp).
namespace McpOrbit
{
/** A Lambert transfer as solved: the craft's departure burn and how close it arrives. */
struct FTransfer
{
    FString Craft, From, To;
    double DepartSeconds = 0.0;
    double FlightSeconds = 0.0;
    double DeltaVCmS = 0.0;   // the craft's speed change at departure, against the body it leaves
    double ArrivalMissCm = 0.0; // the craft's distance from the target at arrival, by the elements written
    int32 Iterations = 0;
};

/** Sets Why and Code and answers false, for the readers below. */
inline bool Refuse(FString& Why, FString& Code, const FString& Message, const TCHAR* InCode)
{
    Why = Message;
    Code = InCode;
    return false;
}

struct FSpec
{
    FSystem System;
    AActor* Centre = nullptr;
    TArray<AActor*> Actors; // the bodies' actors, in System.Bodies' order
    TArray<FTransfer> Transfers;
};

/** The whole request; false with Why and Code (ACTOR_NOT_FOUND, INVALID_ARGUMENT, NO_SOLUTION). */
bool ReadOrbitSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& Why, FString& Code);

/** Body's orbit into Out.System.Bodies[Slot].El: elements, the actor's own placement, or a transfer. */
bool ReadOrbitOf(const TSharedPtr<FJsonObject>& Body, const TArray<AActor*>& Actors, int32 Slot, FSpec& Out, FString& Why, FString& Code);

/** The director the compile writes, settled before anything is written: McpPhysicsDirector::PlanDirector for actorName
 *  (default <centre>_Orbits, or Orbits about a fixed point) and blueprintPath, any orbit director being of this kind,
 *  then false with Why and Code BODY_IN_USE when another placed orbit director (not the one this compile reuses or
 *  replaces) already moves one of Spec's bodies, or one the editor has not loaded refers to it as a body or its centre
 *  (McpPhysicsDirector::UnloadedReferrer); besides PlanDirector's own codes. */
bool PlanOrbitDirector(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, McpPhysicsDirector::FDirectorPlan& Out, FString& Why,
                       FString& Code);

/** The level's one undo step, after the director Blueprint compiled to Class and was saved: the director placed,
 *  reused or replaced (McpPhysicsDirector::PlaceDirector), set to the class defaults just written and handed the bodies
 *  and the centre, each body set Movable where its orbit starts, and the system it then holds read into Held, which
 *  must be the one asked for. Null with Why and Code SPAWN_FAILED or READBACK_FAILED, the step taken back. */
AActor* PlaceSystem(UWorld& World, const McpPhysicsDirector::FDirectorPlan& Plan, UClass* Class, const FSpec& Spec, FSystem& Held,
                    const TSharedPtr<FJsonObject>& Report, FString& Why, FString& Code);
} // namespace McpOrbit

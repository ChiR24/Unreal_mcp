// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Orbits/McpOrbit.h"

class AActor;
class UWorld;

// compile_orbits' request (McpOrbitSpec.cpp, McpOrbitElements.cpp).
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
} // namespace McpOrbit

// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class AActor;
class UBlueprint;
class UClass;
class UWorld;

// The director actors the Physics pack's compilers write and place (orbits, flight): an Actor Blueprint made where
// none is yet, and the placed instance of it.
namespace McpPhysicsDirector
{
/** The Actor Blueprint at Path, made when nothing is there and bMake; Role names it in errors ("orbit director"). */
UBlueprint* ActorBlueprint(const FString& Path, bool bMake, const TCHAR* Role, FString& Why, FString& Code);

/** The placed director: the actor named, else the first of Class. */
AActor* Placed(UWorld& World, UClass* Class, const FString& Name);
} // namespace McpPhysicsDirector

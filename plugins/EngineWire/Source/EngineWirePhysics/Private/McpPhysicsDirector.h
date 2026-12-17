// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

class AActor;
class UBlueprint;
class UClass;
class UWorld;

namespace McpBlueprintBehaviour
{
struct FAuthorResult;
}

// The director actors the Physics pack's compilers write and place (orbits, flight, fire, puzzle, soil, the vehicle
// driver, the weather probes): an Actor Blueprint made where none is yet, and the placed instance of it.
//
// A compile writes what it compiled (a grid, an aircraft, a plan) as its Blueprint's class defaults and graph, which
// every instance of the class reads. So one class serves one compile's actors: by default each director gets a
// Blueprint of its own (OwnBlueprintPath), and a compile refuses to write a class that already serves an actor it does
// not own (Claim), since writing it would silently change that actor's game too.
namespace McpPhysicsDirector
{
/** The Actor Blueprint at Path, made when nothing is there and bMake; Role names it in errors ("orbit director"). */
UBlueprint* ActorBlueprint(const FString& Path, bool bMake, const TCHAR* Role, FString& Why, FString& Code);

/** Whether ActorBlueprint(Path, true) would give one, making and writing nothing: an Actor Blueprint at Path, or room
 *  for a new one (McpCheckNewAssetPath); false with Why and Code, so a compiler refuses before its first write. */
bool CanHoldActorBlueprint(const FString& Path, const TCHAR* Role, FString& Why, FString& Code);

/** Whether Author left a compile's recipe in its Blueprint AND on disk: false with Why and Code otherwise, the recipe's
 *  own code, or SAVE_FAILED when it was applied but not saved (the level would run a class the disk does not hold). */
bool AuthoredAndSaved(const McpBlueprintBehaviour::FAuthorResult& Authored, const UBlueprint& Blueprint, FString& Why, FString& Code);

/** The Blueprint one director gets when the call names none: <Root>/<level>/BP_<Name>, Name made a valid asset name. */
FString OwnBlueprintPath(const UWorld& World, const FString& Root, const FString& Name);

/** False with Why and Code BLUEPRINT_IN_USE when Blueprint's class already serves an actor this compile does not own:
 *  a placed instance in any level loaded in World that IsOwn turns down, or a saved level that places one and is not
 *  loaded in World (the asset registry's referencers of the Blueprint). Instances and levels the caller may not see
 *  are counted, never named. True for a Blueprint not yet compiled to a class. PathParam is the input the refusal tells
 *  the caller to change. */
bool Claim(const UBlueprint& Blueprint, UWorld& World, TFunctionRef<bool(const AActor&)> IsOwn, const TCHAR* Role, FString& Why, FString& Code,
           const TCHAR* PathParam = TEXT("blueprintPath"));

/** The placed actor of Class whose label (or object name) is Name, in a level the caller may see; null when none. */
AActor* Placed(UWorld& World, UClass* Class, const FString& Name);

/** The placed director a read means: the one named, else the only one of Class the caller may see. Null with Why and
 *  Code ACTOR_NOT_FOUND (none), or AMBIGUOUS_DIRECTOR (more than one and no name: the labels are listed). */
AActor* Find(UWorld& World, UClass* Class, const FString& Name, const TCHAR* Role, FString& Why, FString& Code);
} // namespace McpPhysicsDirector

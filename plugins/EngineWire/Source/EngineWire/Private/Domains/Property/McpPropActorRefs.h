// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

class FProperty;
class UObject;

namespace McpPropertyTarget
{
// An actor reference given by the name every other call gives an actor (its label or object name) becomes that actor's
// path in the written object's world, for a property holding an actor, softly or not, an array of them (a scene capture's
// ShowOnlyActors) or a structure with one (a camera's LookatTrackingSettings). Such a reference loaded only from a full
// path, and a label inside an array was imported as None while the write reported success. Strings naming no actor there, paths, and every other
// property's value come back unchanged. For a path-restricted caller an actor in a level outside its prefixes is no
// actor (as every name lookup holds it), so its name comes back unchanged too and its path never reaches the caller.
TSharedPtr<FJsonValue> ActorNamesToPaths(const UObject* Root, const FProperty* Property, const TSharedPtr<FJsonValue>& Value);
}

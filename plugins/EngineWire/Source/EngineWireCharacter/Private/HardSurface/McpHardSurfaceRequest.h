// Copyright (c) 2025 EngineWire Contributors
#pragma once

// compile_hard_surface's and audit_hard_surface's requests: the audit options a payload sets, and placeActor, which
// places the written asset in the level or reuses the actor an earlier compile of that asset placed there.

#include "HardSurface/McpHardSurface.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AStaticMeshActor;
class ULevel;
class UStaticMesh;
class UWorld;

namespace McpHardSurface
{
/** The audit options a payload sets (the program's hard angle unless hardAngle is given). */
FAuditOptions ReadAuditOptions(const TSharedPtr<FJsonObject>& Payload, const FProgram* Program);

/** placeActor's request: the label (default the asset's name) and, only when given, where the actor goes. */
struct FPlaceRequest
{
	bool bPlace = false;
	bool bLocation = false;
	FVector Location = FVector::ZeroVector;
	FString Label;
	/** The editor level open when the call began, and the level in it that takes new actors: the actor goes there or
	 *  nowhere. */
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<ULevel> Level;
	FString WorldName;
};

/** placeActor, location and actorLabel as the payload gives them, for the asset at AssetPath (a package path). */
FPlaceRequest ReadPlaceRequest(const TSharedPtr<FJsonObject>& Payload, const FString& AssetPath);

/** Whether placeActor may use the request's label: no actor answers to it (OutActor null: one is spawned), or the one
 *  that does is in a level this caller may touch and was placed by a compile of AssetPath (its tag) or shows that asset
 *  (OutActor: it is reused). Any other actor is left as it is: ACTOR_NAME_TAKEN. */
bool FindPlacedActor(const FPlaceRequest& Request, const FString& AssetPath, AStaticMeshActor*& OutActor, FString& OutError, FString& OutCode);

/** Places Written as one undo step: a static mesh actor spawned at the location (the origin when none is given) and
 *  tagged with the asset, or the reused one given the mesh and moved only when a location is given. Result gets
 *  actorName and actorSpawned. Only in the level the request was read in: WORLD_CHANGED, nothing placed, when another
 *  map or current level is open now. */
bool PlaceActor(const FPlaceRequest& Request, UStaticMesh* Written, const FString& RequestId, const TSharedPtr<FJsonObject>& Result, FString& OutError, FString& OutCode);
} // namespace McpHardSurface

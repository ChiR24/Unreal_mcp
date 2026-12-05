#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

class UObject;
class USkeleton;

namespace McpSkeletonHandlers
{
// Overwrites only the components present in the payload: location, rotation
// and scale (a bare number is a uniform scale). Returns how many were applied.
int32 ApplyTransformFieldsFromJson(const TSharedPtr<FJsonObject>& Payload, FTransform& InOutTransform);
// Writes location {x,y,z}, rotation {pitch,yaw,roll} and scale {x,y,z} onto Target.
void WriteTransformToJson(const FTransform& Transform, const TSharedPtr<FJsonObject>& Target);
// Saves Asset unless the request sent save:false. The default is true: an edit
// left only in memory is silently lost when the editor restarts. True when the
// save succeeded or was not requested.
bool SaveIfRequested(UObject* Asset, const TSharedPtr<FJsonObject>& Payload);
// SaveIfRequested for a reply: saved is true only for a save that wrote the file, and the asset fields
// (assetPath ...) let the receipt list the asset as changed. These edits used to say neither.
void SaveAndReport(UObject* Asset, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result);
// Saves Skeleton when it has unsaved changes, for an action that has just saved an asset bound to it (a skinned mesh,
// an animation). Saved alone, that asset pointed at bones only the editor's memory held: on the next start the
// skeleton loaded without them and every mesh and clip on it drew the reference pose. Writes skeletonSaved (and a
// warning when the save failed) into Result; does nothing when the skeleton was already saved.
void SaveSkeletonWithDependent(USkeleton* Skeleton, const TSharedPtr<FJsonObject>& Result);
}

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class AActor;
class FJsonValue;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpPropertyActorAccess
{
// ActorLocation / ActorRotation / ActorScale / ActorScale3D: the actor transform, which a Blueprint CDO does not have.
bool IsActorTransformProperty(const FString& PropertyName);

bool TryHandleSetActorProperty(
    UEngineWireSubsystem& Subsystem,
    const FString& RequestId,
    const FString& PropertyName,
    const TSharedPtr<FJsonObject>& Payload,
    const TSharedPtr<FJsonValue>& ValueField,
    AActor* Actor,
    bool bIsClassDefaultObject,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);

// A field of a Blueprint node was written: the nodes that read theirs only as they are made anew (an input action, a
// Property Access node) are, inside the caller's undo step. Nothing for any other object.
void RefreshNodeAfterEdit(UObject* Edited);

// A material expression (or any object inside a material or material function) was written: tells the
// material or function it lives in that it changed, as compile_material does, so the parameter lists every
// instance reads are rebuilt and the material recompiled now. False when the object is in neither.
bool RefreshMaterialHostAfterEdit(UObject* Edited);
// A write inside a Niagara system re-initializes the placed components that run it; false when Edited is in none.
bool RefreshNiagaraHostAfterEdit(UObject* Edited);
}

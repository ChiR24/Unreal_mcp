#include "Domains/Volume/McpVolumeAttachment.h"

#include "Components/BrushComponent.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Brush.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Domains/LevelStructure/McpLevelStructureEditorWorld.h"
#include "Domains/Volume/McpVolumeRequestParsing.h"
#include "Domains/Volume/McpVolumeWorldResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Misc/EngineVersionComparison.h"

namespace VolumeHelpers
{
bool ResolveAttachmentTarget(UEngineWireSubsystem* Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, const FVector& DefaultExtent, FVolumeAttachmentArgs& OutArgs)
{
    const FString ActorPath = GetJsonStringField(Payload, TEXT("actorPath"), TEXT(""));
    if (ActorPath.IsEmpty())
    {
        Subsystem->SendAutomationError(Socket, RequestId, TEXT("actorPath is required"), TEXT("MISSING_PARAMETER"));
        return false;
    }
    if (ActorPath.Contains(TEXT("..")) || ActorPath.Contains(TEXT("\\")))
    {
        Subsystem->SendAutomationResponse(Socket, RequestId, false, TEXT("actorPath contains invalid characters"), nullptr, TEXT("SECURITY_VIOLATION"));
        return false;
    }
    FVolumeCreateArgs Given;
    if (!ReadNamedTransform(Subsystem, RequestId, Payload, Socket, Given) ||
        !ReadExtent(Subsystem, RequestId, Payload, Socket, TEXT("extent"), DefaultExtent, OutArgs.Extent) ||
        !ResolveEditorWorld(Subsystem, RequestId, Socket, OutArgs.World))
    {
        return false;
    }
    OutArgs.TargetActor = FindActorByNameInWorldForMcp(OutArgs.World, ActorPath, true);
    if (!OutArgs.TargetActor)
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Actor not found: %s"), *ActorPath), TEXT("NOT_FOUND"));
        return false;
    }
    // On the target, unless the call gives a place or a name of its own (these were dropped without a word); attached, the
    // volume keeps its place in the world.
    OutArgs.VolumeName = Given.VolumeName;
    OutArgs.Location = Payload->HasField(TEXT("location")) ? Given.Location : OutArgs.TargetActor->GetActorLocation();
    OutArgs.Rotation = Payload->HasField(TEXT("rotation")) ? Given.Rotation : OutArgs.TargetActor->GetActorRotation();
    return true;
}

bool AttachVolumeToTarget(AActor* VolumeActor, AActor* TargetActor)
{
    if (!VolumeActor || !TargetActor)
    {
        return false;
    }
    if (USceneComponent* TargetRootComponent = TargetActor->GetRootComponent())
    {
        if (TargetRootComponent->Mobility != EComponentMobility::Static)
        {
            if (ABrush* BrushVolume = Cast<ABrush>(VolumeActor))
            {
                if (UBrushComponent* BrushComp = BrushVolume->GetBrushComponent())
                {
                    BrushComp->SetMobility(EComponentMobility::Movable);
                }
            }
        }
    }
#if MCP_HAS_ACTOR_ATTACH_RESULT // AttachToActor returned void before it said whether it attached
    return VolumeActor->AttachToActor(TargetActor, FAttachmentTransformRules::KeepWorldTransform);
#else
    VolumeActor->AttachToActor(TargetActor, FAttachmentTransformRules::KeepWorldTransform);
    return true;
#endif
}

void SendAttachedVolumeResponse(UEngineWireSubsystem* Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload, AActor* TargetActor, AActor* VolumeActor, TSharedPtr<FJsonObject> ResponseJson, const FString& DisplayName, bool bAttachmentSucceeded)
{
    ResponseJson->SetStringField(TEXT("attachedTo"), TargetActor->GetActorLabel());
    ResponseJson->SetBoolField(TEXT("attachmentSucceeded"), bAttachmentSucceeded);
    McpHandlerUtils::AddVerification(ResponseJson, VolumeActor);
    const FString ResponseMessage = bAttachmentSucceeded
        ? FString::Printf(TEXT("Added %s to actor: %s"), *DisplayName, *TargetActor->GetActorLabel())
        : FString::Printf(TEXT("%s created but attachment to '%s' failed (volume is static, target may be movable)"), *DisplayName, *TargetActor->GetActorLabel());
    if (bAttachmentSucceeded)
    {
        LevelStructureHelpers::SendLevelEditResult(Subsystem, RequestId, Socket, Payload, VolumeActor->GetLevel(), ResponseMessage, ResponseJson);
        return;
    }
    Subsystem->SendAutomationResponse(Socket, RequestId, false, ResponseMessage, ResponseJson, TEXT("ATTACHMENT_FAILED"));
}
}

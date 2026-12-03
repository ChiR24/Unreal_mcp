#include "Domains/Skeleton/Assets/McpSkeletonAssetLoading.h"
#include "Domains/Skeleton/Assets/McpSkeletonPayload.h"

#include "Safety/McpSafeOperations.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "PhysicsAssetUtils.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#if __has_include("PhysicsEngine/SkeletalBodySetup.h")
#include "PhysicsEngine/SkeletalBodySetup.h"
#endif

bool UEngineWireSubsystem::HandleRemovePhysicsBody(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString PhysicsAssetPath = GetJsonStringField(Payload, TEXT("physicsAssetPath"));
    FString BoneName = GetJsonStringField(Payload, TEXT("boneName"));

    if (PhysicsAssetPath.IsEmpty() || BoneName.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId,
            TEXT("physicsAssetPath and boneName are required"), TEXT("MISSING_PARAMETER"));
        return true;
    }

    // LoadPhysicsAssetFromPath sanitizes the path (this loaded the raw input before).
    FString Error;
    UPhysicsAsset* PhysAsset = McpSkeletonHandlers::LoadPhysicsAssetFromPath(PhysicsAssetPath, Error);
    if (!PhysAsset)
    {
        SendAutomationError(RequestingSocket, RequestId, Error, TEXT("PHYSICS_ASSET_NOT_FOUND"));
        return true;
    }

    const int32 BodyIndex = PhysAsset->FindBodyIndex(FName(*BoneName));

    if (BodyIndex == INDEX_NONE)
    {
        SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("No physics body found for bone: %s"), *BoneName),
            TEXT("BODY_NOT_FOUND"));
        return true;
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    {
        // Modify with no transaction open recorded nothing: Ctrl+Z undid the edit before this one.
        const FMcpAssetEdit Edit(TEXT("Remove Physics Body"), {PhysAsset}, Result);
        // The engine's own removal: the collision-disable table is keyed by body index pairs, and removed by hand every
        // pair after the body named the wrong bodies. Its constraints, the index map and the bounds bodies go with it.
        FPhysicsAssetUtils::DestroyBody(PhysAsset, BodyIndex);
    }

    Result->SetStringField(TEXT("physicsAssetPath"), PhysicsAssetPath);
    Result->SetStringField(TEXT("boneName"), BoneName);
    Result->SetNumberField(TEXT("remainingBodies"), PhysAsset->SkeletalBodySetups.Num());
    McpSkeletonHandlers::SaveAndReport(PhysAsset, Payload, Result);

    SendAutomationResponse(RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Physics body for bone '%s' removed"), *BoneName), Result);
    return true;
}


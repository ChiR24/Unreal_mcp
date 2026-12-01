#include "Domains/Skeleton/Assets/McpSkeletonAssetLoading.h"
#include "Domains/Skeleton/Assets/McpSkeletonPayload.h"

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMeshSocket.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

bool UEngineWireSubsystem::HandleListSockets(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    USkeleton* Skeleton = McpSkeletonHandlers::LoadPayloadSkeletonOrReply(*this, RequestId, RequestingSocket, Payload);
    if (!Skeleton)
    {
        return true;
    }

    TArray<TSharedPtr<FJsonValue>> SocketArray;
    for (USkeletalMeshSocket* Socket : Skeleton->Sockets)
    {
        if (!Socket) continue;

        TSharedPtr<FJsonObject> SocketObj = McpHandlerUtils::CreateResultObject();
        SocketObj->SetStringField(TEXT("name"), Socket->SocketName.ToString());
        SocketObj->SetStringField(TEXT("boneName"), Socket->BoneName.ToString());

        SocketObj->SetObjectField(TEXT("relativeLocation"), McpHandlerUtils::VectorToJson(Socket->RelativeLocation));
        SocketObj->SetObjectField(TEXT("relativeRotation"), McpHandlerUtils::RotatorToJson(Socket->RelativeRotation));
        SocketObj->SetObjectField(TEXT("relativeScale"), McpHandlerUtils::VectorToJson(Socket->RelativeScale));

        SocketArray.Add(MakeShared<FJsonValueObject>(SocketObj));
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("sockets"), SocketArray);
    Result->SetNumberField(TEXT("count"), SocketArray.Num());

    SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Sockets listed"), Result);
    return true;
}

bool UEngineWireSubsystem::HandleCreateSocket(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString SocketName = GetJsonStringField(Payload, TEXT("socketName"));
    FString BoneName = GetJsonStringField(Payload, TEXT("attachBoneName"));
    if (BoneName.IsEmpty())
    {
        BoneName = GetJsonStringField(Payload, TEXT("boneName"));
    }

    if (SocketName.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("socketName is required"), TEXT("MISSING_PARAMETER"));
        return true;
    }

    if (BoneName.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("attachBoneName or boneName is required"), TEXT("MISSING_PARAMETER"));
        return true;
    }

    USkeleton* Skeleton = McpSkeletonHandlers::LoadPayloadSkeletonOrReply(*this, RequestId, RequestingSocket, Payload);
    if (!Skeleton)
    {
        return true;
    }

    if (Skeleton->GetReferenceSkeleton().FindBoneIndex(FName(*BoneName)) == INDEX_NONE)
    {
        // A socket on a bone that does not exist is silently dead; refuse it.
        SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Bone %s not found on skeleton %s (use list_bones)"), *BoneName, *Skeleton->GetPathName()),
            TEXT("BONE_NOT_FOUND"));
        return true;
    }
    if (Skeleton->FindSocket(FName(*SocketName)))
    {
        SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Socket '%s' already exists"), *SocketName),
            TEXT("SOCKET_EXISTS"));
        return true;
    }

    USkeletalMeshSocket* NewSocket = NewObject<USkeletalMeshSocket>(Skeleton, NAME_None, RF_Transactional);
    if (!NewSocket)
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("Failed to create socket object"), TEXT("CREATION_FAILED"));
        return true;
    }
    NewSocket->SocketName = FName(*SocketName);
    NewSocket->RelativeLocation = ExtractVectorField(Payload, TEXT("relativeLocation"), FVector::ZeroVector);
    NewSocket->RelativeRotation = ExtractRotatorField(Payload, TEXT("relativeRotation"), FRotator::ZeroRotator);
    NewSocket->RelativeScale = ExtractVectorField(Payload, TEXT("relativeScale"), FVector::OneVector);
    NewSocket->BoneName = FName(*BoneName);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    {
        // Modify alone, with no transaction open, recorded nothing: Ctrl+Z undid the edit before this one.
        const FMcpAssetEdit Edit(TEXT("Add Socket"), {Skeleton}, Result);
        Skeleton->Sockets.Add(NewSocket);
    }
    Result->SetStringField(TEXT("socketName"), SocketName);
    Result->SetStringField(TEXT("boneName"), BoneName);
    Result->SetStringField(TEXT("skeletonPath"), Skeleton->GetPathName());

    McpSkeletonHandlers::SaveAndReport(Skeleton, Payload, Result);
    SendAutomationResponse(RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Socket '%s' created on bone '%s'"), *SocketName, *BoneName), Result);
    return true;
}

bool UEngineWireSubsystem::HandleConfigureSocket(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString SocketName = GetJsonStringField(Payload, TEXT("socketName"));
    if (SocketName.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("socketName is required"), TEXT("MISSING_PARAMETER"));
        return true;
    }
    const FString NewBoneName = GetJsonStringField(Payload, TEXT("attachBoneName"));
    // A call naming nothing to change saved the skeleton and answered "configured".
    if (NewBoneName.IsEmpty() && !Payload->HasField(TEXT("relativeLocation")) && !Payload->HasField(TEXT("relativeRotation")) &&
        !Payload->HasField(TEXT("relativeScale")))
    {
        SendAutomationError(RequestingSocket, RequestId,
            TEXT("Nothing to change: send attachBoneName, relativeLocation, relativeRotation or relativeScale."), TEXT("INVALID_ARGUMENT"));
        return true;
    }

    USkeleton* Skeleton = McpSkeletonHandlers::LoadPayloadSkeletonOrReply(*this, RequestId, RequestingSocket, Payload);
    if (!Skeleton)
    {
        return true;
    }

    USkeletalMeshSocket* Socket = Skeleton->FindSocket(FName(*SocketName));

    if (!Socket)
    {
        SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Socket '%s' not found"), *SocketName),
            TEXT("SOCKET_NOT_FOUND"));
        return true;
    }

    if (!NewBoneName.IsEmpty() &&
        Skeleton->GetReferenceSkeleton().FindBoneIndex(FName(*NewBoneName)) == INDEX_NONE)
    {
        // create_socket refuses an unknown bone for exactly this reason ("a
        // socket on a bone that does not exist is silently dead"); moving an
        // existing socket onto one was still accepted and reported success.
        SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Bone %s not found on skeleton %s (use list_bones)"), *NewBoneName, *Skeleton->GetPathName()),
            TEXT("BONE_NOT_FOUND"));
        return true;
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    {
        // The socket is an object of its own: Modify on the skeleton alone left its fields out of the undo step.
        Socket->SetFlags(RF_Transactional);
        const FMcpAssetEdit Edit(TEXT("Configure Socket"), {Skeleton, Socket}, Result);
        if (!NewBoneName.IsEmpty())
        {
            Socket->BoneName = FName(*NewBoneName);
        }
        if (Payload->HasField(TEXT("relativeLocation")))
        {
            Socket->RelativeLocation = ExtractVectorField(Payload, TEXT("relativeLocation"), FVector::ZeroVector);
        }
        if (Payload->HasField(TEXT("relativeRotation")))
        {
            Socket->RelativeRotation = ExtractRotatorField(Payload, TEXT("relativeRotation"), FRotator::ZeroRotator);
        }
        if (Payload->HasField(TEXT("relativeScale")))
        {
            Socket->RelativeScale = ExtractVectorField(Payload, TEXT("relativeScale"), FVector::OneVector);
        }
    }
    Result->SetStringField(TEXT("socketName"), SocketName);
    Result->SetStringField(TEXT("skeletonPath"), Skeleton->GetPathName());

    McpSkeletonHandlers::SaveAndReport(Skeleton, Payload, Result);
    SendAutomationResponse(RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Socket '%s' configured"), *SocketName), Result);
    return true;
}

bool UEngineWireSubsystem::HandleDeleteSocket(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString SocketName = GetJsonStringField(Payload, TEXT("socketName"));
    if (SocketName.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("socketName is required"), TEXT("MISSING_PARAMETER"));
        return true;
    }

    USkeleton* Skeleton = McpSkeletonHandlers::LoadPayloadSkeletonOrReply(*this, RequestId, RequestingSocket, Payload);
    if (!Skeleton)
    {
        return true;
    }
    int32 SocketIndex = INDEX_NONE;
    if (!Skeleton->FindSocketAndIndex(FName(*SocketName), SocketIndex))
    {
        SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Socket '%s' not found"), *SocketName), TEXT("SOCKET_NOT_FOUND"));
        return true;
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    {
        const FMcpAssetEdit Edit(TEXT("Delete Socket"), {Skeleton}, Result);
        Skeleton->Sockets.RemoveAt(SocketIndex);
    }
    Result->SetStringField(TEXT("socketName"), SocketName);
    Result->SetStringField(TEXT("skeletonPath"), Skeleton->GetPathName());
    Result->SetNumberField(TEXT("remainingSockets"), Skeleton->Sockets.Num());
    McpSkeletonHandlers::SaveAndReport(Skeleton, Payload, Result);

    SendAutomationResponse(RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Socket '%s' deleted"), *SocketName), Result);
    return true;
}


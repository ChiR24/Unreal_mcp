#include "Domains/LevelStructure/McpLevelStructureActions.h"
#include "Domains/LevelStructure/McpLevelStructureEditorWorld.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "WorldPartition/WorldPartition.h"

namespace McpLevelStructure
{

bool HandleEnableWorldPartition(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace LevelStructureHelpers;

    bool bEnable = GetJsonBoolField(Payload, TEXT("bEnableWorldPartition"), true);

    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Subsystem->SendAutomationResponse(Socket, RequestId, false,
            TEXT("No editor world available"), nullptr, TEXT("NO_WORLD"));
        return true;
    }

    UWorldPartition* WorldPartition = World->GetWorldPartition();
    // bUseExternalActors moves the level's actors into one-file-per-actor packages, the same conversion the World
    // Settings "Use External Actors" toggle performs. True when it moved them.
    const auto MoveActorsToExternalPackages = [&Payload, World]()
    {
        if (!GetJsonBoolField(Payload, TEXT("bUseExternalActors"), false) || !World->PersistentLevel ||
            World->PersistentLevel->IsUsingExternalActors())
        {
            return false;
        }
        World->PersistentLevel->SetUseExternalActors(true);
        World->PersistentLevel->ConvertAllActorsToPackaging(true);
        return true;
    };

    TSharedPtr<FJsonObject> ResponseJson = McpHandlerUtils::CreateResultObject();
    ResponseJson->SetBoolField(TEXT("worldPartitionEnabled"), WorldPartition != nullptr);
    ResponseJson->SetBoolField(TEXT("requested"), bEnable);

    if (bEnable && !WorldPartition)
    {
        // Best effort in-place enable: create the world partition object on the
        // world settings the way a new partitioned level does. Existing actors stay non-external;
        // a full conversion still needs the WorldPartitionConvertCommandlet.
        AWorldSettings* WorldSettings = World->GetWorldSettings();
        UWorldPartition* Created = WorldSettings ? UWorldPartition::CreateOrRepairWorldPartition(WorldSettings) : nullptr;
        if (!Created)
        {
            ResponseJson->SetStringField(TEXT("note"), TEXT("World Partition must be enabled when creating the level. Convert existing level via Edit > Convert Level"));
            Subsystem->SendAutomationResponse(Socket, RequestId, false,
                TEXT("World Partition could not be created on this level; use Edit > Convert Level or create a new level with World Partition enabled"), ResponseJson, TEXT("NOT_SUPPORTED"));
            return true;
        }
        WorldSettings->MarkPackageDirty();
        World->MarkPackageDirty();
        const bool bExternalize = GetJsonBoolField(Payload, TEXT("bUseExternalActors"), false);
        MoveActorsToExternalPackages();
        ResponseJson->SetBoolField(TEXT("worldPartitionEnabled"), true);
        ResponseJson->SetBoolField(TEXT("usesExternalActors"), World->PersistentLevel && World->PersistentLevel->IsUsingExternalActors());
        ResponseJson->SetBoolField(TEXT("requiresSaveAndReload"), true);
        ResponseJson->SetStringField(TEXT("note"), bExternalize
            ? TEXT("World Partition object created and actors moved to external packages; save and reload the level.")
            : TEXT("World Partition object created on the world settings; save and reload the level. Existing actors were not converted to external actors (pass bUseExternalActors true, or run the WorldPartitionConvertCommandlet)."));
        SendLevelEditResult(Subsystem, RequestId, Socket, Payload, World->PersistentLevel, TEXT("World Partition enabled on the current level (save and reload required)"), ResponseJson);
        return true;
    }

    // Turning World Partition off used to answer success while changing nothing.
    if (!bEnable && WorldPartition)
    {
        Subsystem->SendAutomationResponse(Socket, RequestId, false,
            TEXT("Disabling World Partition on a partitioned level is not supported; create a non-partitioned level with create_level (bCreateWorldPartition false) instead."),
            ResponseJson, TEXT("NOT_SUPPORTED"));
        return true;
    }

    FString Message;
    bool bMoved = false;
    if (WorldPartition)
    {
        Message = TEXT("World Partition is enabled for this level");
        bMoved = MoveActorsToExternalPackages();
        if (bMoved)
        {
            Message = TEXT("World Partition is enabled for this level; actors moved to external packages");
        }
        ResponseJson->SetBoolField(TEXT("usesExternalActors"), World->PersistentLevel && World->PersistentLevel->IsUsingExternalActors());
    }
    else
    {
        Message = TEXT("World Partition is not enabled for this level");
    }

    // A call that changed nothing answers so, without the save note a change carries.
    if (!bMoved)
    {
        Subsystem->SendAutomationResponse(Socket, RequestId, true, Message, ResponseJson);
        return true;
    }
    SendLevelEditResult(Subsystem, RequestId, Socket, Payload, World->PersistentLevel, Message, ResponseJson);
    return true;
}

}

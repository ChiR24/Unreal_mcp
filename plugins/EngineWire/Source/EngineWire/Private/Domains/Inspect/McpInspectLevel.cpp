#include "Domains/Inspect/McpInspectShared.h"
#include "Domains/Level/World/McpLevelFileRead.h"
#include "Core/Security/McpReplyJudge.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"

namespace McpInspectHandlers {

namespace {
int32 McpCountLevelActors(const ULevel *Level)
{
    int32 Count = 0;
    if (Level)
    {
        for (const AActor *Actor : Level->Actors)
        {
            if (Actor)
            {
                ++Count;
            }
        }
    }
    return Count;
}
} // namespace

// Level/world summary shared by get_level_details (dedicated inspect action)
// and get_world_settings, so both expose the same level fields.
void McpAppendLevelDetails(UWorld *World, TSharedPtr<FJsonObject> Resp)
{
    if (!World || !Resp.IsValid())
    {
        return;
    }
    Resp->SetStringField(TEXT("worldName"), World->GetName());
    Resp->SetBoolField(TEXT("open"), true);
    Resp->SetStringField(TEXT("worldType"), McpGetWorldTypeName(World));
    Resp->SetStringField(TEXT("levelPath"), World->GetPathName());
    Resp->SetStringField(TEXT("packageName"), World->GetOutermost()->GetName());
    Resp->SetBoolField(TEXT("isPlayInEditor"), World->IsPlayInEditor());

    ULevel *Persistent = World->PersistentLevel;
    Resp->SetStringField(TEXT("persistentLevel"), Persistent ? Persistent->GetName() : TEXT(""));
    Resp->SetNumberField(TEXT("persistentLevelActorCount"), McpCountLevelActors(Persistent));
    // Counted, listed and told as a caller held to paths may see them: another team's level streamed into its world adds
    // no actor, sublevel or unbuilt light to what it is told.
    int32 TotalActors = 0;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        TotalActors += McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) ? 1 : 0;
    }
    Resp->SetNumberField(TEXT("actorCount"), TotalActors);

    TArray<TSharedPtr<FJsonValue>> StreamingLevels;
    int32 LoadedCount = 0;
    for (ULevelStreaming *Streaming : World->GetStreamingLevels())
    {
        if (!Streaming || !McpHandlerUtils::HeldPackage(McpReplyJudge::AnswersTo(Streaming->GetWorldAssetPackageName())))
        {
            continue;
        }
        TSharedPtr<FJsonObject> Entry = McpHandlerUtils::CreateResultObject();
        Entry->SetStringField(TEXT("name"), Streaming->GetName());
        Entry->SetStringField(TEXT("packageName"), Streaming->GetWorldAssetPackageName());
        Entry->SetBoolField(TEXT("isLoaded"), Streaming->IsLevelLoaded());
        Entry->SetBoolField(TEXT("isVisible"), Streaming->IsLevelVisible());
        Entry->SetBoolField(TEXT("shouldBeLoaded"), Streaming->ShouldBeLoaded());
        Entry->SetBoolField(TEXT("shouldBeVisible"), Streaming->ShouldBeVisible());
        Entry->SetStringField(TEXT("class"), Streaming->GetClass()->GetName());
        if (const ULevel *Loaded = Streaming->GetLoadedLevel())
        {
            ++LoadedCount;
            Entry->SetNumberField(TEXT("actorCount"), McpCountLevelActors(Loaded));
        }
        StreamingLevels.Add(MakeShared<FJsonValueObject>(Entry));
    }
    Resp->SetArrayField(TEXT("streamingLevels"), StreamingLevels);
    Resp->SetNumberField(TEXT("streamingLevelCount"), StreamingLevels.Num());
    Resp->SetNumberField(TEXT("loadedStreamingLevelCount"), LoadedCount);

    const bool bWorldPartition = World->GetWorldPartition() != nullptr;
    TSharedPtr<FJsonObject> Settings = McpHandlerUtils::CreateResultObject();
    Settings->SetBoolField(TEXT("worldPartitionEnabled"), bWorldPartition);
    if (AWorldSettings *WorldSettings = World->GetWorldSettings())
    {
        UClass *GameMode = WorldSettings->DefaultGameMode.Get();
        Settings->SetStringField(TEXT("class"), WorldSettings->GetClass()->GetPathName());
        Settings->SetStringField(TEXT("gameModeOverride"), GameMode ? GameMode->GetPathName() : TEXT(""));
        Settings->SetNumberField(TEXT("killZ"), WorldSettings->KillZ);
        Settings->SetNumberField(TEXT("worldGravityZ"), WorldSettings->GetGravityZ());
        Settings->SetNumberField(TEXT("timeDilation"), WorldSettings->TimeDilation);
        Settings->SetBoolField(TEXT("enableWorldBoundsChecks"), WorldSettings->bEnableWorldBoundsChecks);
        Settings->SetBoolField(TEXT("forceNoPrecomputedLighting"), WorldSettings->bForceNoPrecomputedLighting);
    }
    Resp->SetObjectField(TEXT("worldSettings"), Settings);
    // NumLightingUnbuiltObjects is the counter behind the "LIGHTING NEEDS TO BE
    // REBUILT" viewport warning; zero means the static lighting build is current.
    // It counts every level loaded in the world, another team's streamed levels included, and cannot be split by level,
    // so a caller held to paths is never told it: told it only while every level was its own, whether it was there said
    // whether another team's level was loaded.
    if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        const int32 UnbuiltLighting = static_cast<int32>(World->NumLightingUnbuiltObjects);
        Resp->SetNumberField(TEXT("unbuiltLightingObjects"), UnbuiltLighting);
        Resp->SetBoolField(TEXT("lightingBuilt"), UnbuiltLighting == 0);
    }
}

bool HandleInspectLevelDetailsAction(
    UEngineWireSubsystem &Bridge, const FString &RequestId,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // A level named by objectPath that is not the open one is read without opening it: the open world's details
    // answered for a map the caller had named.
    FString Named;
    if (Payload.IsValid())
    {
        Payload->TryGetStringField(TEXT("objectPath"), Named);
    }
    Named.TrimStartAndEndInline();
    // Rooted as the reader roots it, so Game/Maps/L_City names the open /Game/Maps/L_City too.
    const UWorld *Open = McpHandlerUtils::GetEditorWorld();
    const FString Rooted = Named.IsEmpty() ? FString() : SanitizeProjectRelativePath(Named);
    const bool bNamesOpen = Open && !Rooted.IsEmpty() && Open->GetOutermost()->GetName().Equals(
        FPackageName::ObjectPathToPackageName(Rooted), ESearchCase::IgnoreCase);
    if (!Named.IsEmpty() && !bNamesOpen)
    {
        double Offset = 0;
        double Limit = 100;
        Payload->TryGetNumberField(TEXT("offset"), Offset);
        Payload->TryGetNumberField(TEXT("limit"), Limit);
        TSharedPtr<FJsonObject> Read = McpHandlerUtils::CreateResultObject();
        FString Code;
        FString Message;
        // Bounded before the cast: a number past int32 (1e20) has no int32 value.
        const int32 Page = static_cast<int32>(FMath::Clamp(Limit, 1.0, 500.0));
        const int32 From = static_cast<int32>(FMath::Clamp(Offset, 0.0, static_cast<double>(MAX_int32)));
        if (!McpLevelHandlers::McpReadLevelNotOpen(Named, From, Page, Read, Code, Message))
        {
            Bridge.SendAutomationError(RequestingSocket, RequestId, Message, Code);
            return true;
        }
        const FString Said = FString::Printf(TEXT("Level %s read without opening it: %d actor(s)"),
                                             *Read->GetStringField(TEXT("packageName")),
                                             static_cast<int32>(Read->GetNumberField(TEXT("actorCount"))));
        Bridge.SendAutomationResponse(RequestingSocket, RequestId, true, Said, Read, FString());
        return true;
    }
    UWorld *World = McpHandlerUtils::GetPlayOrEditorWorld();
    if (!World)
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId,
                                   TEXT("No world available"),
                                   TEXT("WORLD_NOT_FOUND"));
        return true;
    }
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    McpAppendLevelDetails(World, Resp);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                  TEXT("Level details retrieved"), Resp, FString());
    return true;
}

} // namespace McpInspectHandlers

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Lighting/McpLightingPrivate.h"

#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Components/SkyLightComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Level.h"
#include "Engine/SkyLight.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"

namespace McpLightingHandlers
{

bool HandleSpawnSkyLight(
    UEngineWireSubsystem& Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // Either vector spelling: a location sent as an array was dropped for the default.
    const FVector Location = ExtractVectorField(Payload, TEXT("location"), FVector(0.0, 0.0, 500.0));
    const FRotator Rotation = ExtractRotatorField(Payload, TEXT("rotation"), FRotator::ZeroRotator);

    // cubemapPath alone selects the specified-cubemap source: it used to apply only under an
    // undeclared sourceType, so a declared cubemap was never set. A bad path fails before spawning.
    const FString CubemapPath = GetJsonStringField(Payload, TEXT("cubemapPath"));
    UTextureCube* Cubemap = nullptr;
    if (!CubemapPath.IsEmpty())
    {
        const FString SanitizedCubemapPath = SanitizeProjectRelativePath(CubemapPath);
        Cubemap = SanitizedCubemapPath.IsEmpty() ? nullptr : Cast<UTextureCube>(
            StaticLoadObject(UTextureCube::StaticClass(), nullptr, *SanitizedCubemapPath));
        if (!Cubemap)
        {
            Subsystem.SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("No cube texture at cubemapPath: %s"), *CubemapPath), TEXT("ASSET_NOT_FOUND"));
            return true;
        }
    }

    // One undo step for the spawn and its settings. During Play the sky light goes into the running game, whose
    // objects never reach the undo buffer, so no step is opened there.
    TOptional<FMcpScopedEditorTransaction> Transaction;
    if (!McpHandlerUtils::IsPlaySessionRunning())
    {
        Transaction.Emplace(FText::FromString(TEXT("Spawn Sky Light")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    }
    AActor* SkyLight = SpawnActorInActiveWorld<ASkyLight>(ASkyLight::StaticClass(), Location, Rotation);
    if (!SkyLight)
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId, TEXT("Failed to spawn SkyLight"), TEXT("SPAWN_FAILED"));
        return true;
    }

    FString Name;
    if (Payload->TryGetStringField(TEXT("name"), Name) && !Name.IsEmpty())
    {
        SkyLight->SetActorLabel(Name);
    }

    USkyLightComponent* SkyComp = SkyLight->FindComponentByClass<USkyLightComponent>();
    if (SkyComp)
    {
        if (Cubemap)
        {
            SkyComp->SourceType = ESkyLightSourceType::SLS_SpecifiedCubemap;
            SkyComp->SetCubemap(Cubemap);
        }

        double Intensity;
        if (Payload->TryGetNumberField(TEXT("intensity"), Intensity))
        {
            SkyComp->SetIntensity(static_cast<float>(Intensity));
        }

        bool bRecapture;
        if (Payload->TryGetBoolField(TEXT("recapture"), bRecapture) && bRecapture)
        {
            SkyComp->RecaptureSky();
        }
    }

    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("actorName"), McpActorRef(SkyLight));
    McpHandlerUtils::AddVerification(Resp, SkyLight);
    if (Transaction.IsSet())
    {
        Transaction->DescribeInto(Resp);
    }
    Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("SkyLight spawned"), Resp);
    return true;
}

bool HandleEnsureSingleSkyLight(
    UEngineWireSubsystem& Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // The level's actors are not listed during Play, so a second sky light was spawned into the running game.
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId,
            TEXT("ensure_single_sky_light works on the edited level; stop Play first"), TEXT("PIE_ACTIVE"));
        return true;
    }

    FString TargetName;
    Payload->TryGetStringField(TEXT("name"), TargetName);
    if (TargetName.IsEmpty())
    {
        TargetName = TEXT("SkyLight");
    }

    // The level is the caller's to keep a sky light in only when it is given it.
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId, TEXT("No editor level to keep one sky light in."), TEXT("NO_WORLD"));
        return true;
    }
    // A caller that may see the whole level counts every sky light in it, since their light adds up. A caller held to
    // paths is told of, keeps and changes only those in levels inside them: how many another team's level streamed into
    // its world holds moves each time that team adds or deletes one, so nothing this call says or does depends on them,
    // and every reply says so in the same words.
    TArray<AActor*> SkyLights;
    for (AActor* Actor : McpHandlerUtils::GetAllLevelActors())
    {
        if (Actor && Actor->IsA<ASkyLight>())
        {
            SkyLights.Add(Actor);
        }
    }
    const bool bHeld = McpCapabilityPrincipal::ActiveRequestIsPathRestricted();

    // Removing the extra sky lights deletes actors, which is the destructive delete's work, with its consent: this
    // write destroyed every other sky light without either. It names the one to keep and the ones to delete.
    if (SkyLights.Num() > 1)
    {
        AActor* Keep = SkyLights[0];
        for (AActor* SkyLight : SkyLights)
        {
            if (SkyLight->GetActorLabel() == TargetName)
            {
                Keep = SkyLight;
                break;
            }
        }
        TArray<FString> Others;
        for (AActor* SkyLight : SkyLights)
        {
            if (SkyLight != Keep)
            {
                Others.Add(McpActorRef(SkyLight));
            }
        }
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        Details->SetStringField(TEXT("keep"), McpActorRef(Keep));
        Details->SetArrayField(TEXT("remove"), McpHandlerUtils::ToJsonStringArray(Others));
        const FString Message = FString::Printf(TEXT("The level has %d sky lights, and their light adds up. Delete all but %s with "
            "control_actor delete (actorNames: %s), then call this again.%s"), SkyLights.Num(), *McpActorRef(Keep),
            *FString::Join(Others, TEXT(", ")), bHeld ? TEXT(" Sky lights in levels outside this caller's paths are not counted.") : TEXT(""));
        Subsystem.SendAutomationResponse(RequestingSocket, RequestId, false, Message, Details, TEXT("MULTIPLE_SKY_LIGHTS"));
        return true;
    }

    AActor* Kept = SkyLights.Num() == 1 ? SkyLights[0] : nullptr;
    bool bRecapture = false;
    Payload->TryGetBoolField(TEXT("recapture"), bRecapture);
    const bool bSpawned = Kept == nullptr;
    const bool bRelabelled = Kept && Kept->GetActorLabel() != TargetName;
    // Only a spawn or a relabel opens an undo step: capturing the sky light when nothing changes dirtied the level.
    TOptional<FMcpScopedEditorTransaction> Transaction;
    if (bSpawned || bRelabelled)
    {
        Transaction.Emplace(FText::FromString(TEXT("Ensure Single Sky Light")), EMcpMutationDurability::EditorStateOnly,
                            Kept ? TArray<UObject*>{Kept} : TArray<UObject*>());
    }
    if (bSpawned)
    {
        // Into the current level, or the open map itself where another team's streamed level is the current one: that team
        // chose it, and its level is not this caller's to add to.
        ULevel* const Current = World->GetCurrentLevel();
        Kept = McpSpawnActorInWorld<ASkyLight>(World, ASkyLight::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, TargetName,
                                               McpCapabilityPrincipal::ActiveRequestPermitsObject(Current) ? Current : World->PersistentLevel.Get());
        if (!Kept)
        {
            Subsystem.SendAutomationError(RequestingSocket, RequestId, TEXT("Failed to spawn SkyLight"), TEXT("SPAWN_FAILED"));
            return true;
        }
    }
    else if (bRelabelled)
    {
        Kept->SetActorLabel(TargetName);
    }

    if (bRecapture)
    {
        if (USkyLightComponent* Comp = Kept->FindComponentByClass<USkyLightComponent>())
        {
            Comp->RecaptureSky();
        }
    }

    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("actorName"), McpActorRef(Kept));
    Resp->SetBoolField(TEXT("spawned"), bSpawned);
    Resp->SetBoolField(TEXT("relabelled"), bRelabelled);
    McpHandlerUtils::AddVerification(Resp, Kept);
    if (Transaction.IsSet())
    {
        Transaction->DescribeInto(Resp);
    }
    Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true,
        FString(bSpawned ? TEXT("The level had no sky light; one was spawned") : TEXT("The level has one sky light")) +
            (bHeld ? TEXT(" (sky lights in levels outside this caller's paths are neither counted nor changed)") : TEXT("")), Resp);
    return true;
}

}

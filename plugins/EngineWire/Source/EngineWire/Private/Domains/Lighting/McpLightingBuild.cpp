#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Lighting/McpLightingBuildRun.h"
#include "Domains/Lighting/McpLightingPrivate.h"

#include "Components/LightComponent.h"
#include "Engine/RendererSettings.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Domains/Volume/McpVolumeGeometry.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Lightmass/LightmassImportanceVolume.h"
#include "Misc/App.h"

#include "EngineUtils.h"

namespace McpLightingHandlers
{
namespace
{

bool TryParseLightingQuality(
    const FString& Quality,
    ELightingBuildQuality& OutQuality,
    FString& OutQualityName)
{
    // Each quality by name (any case) or by number; no quality is Production.
    static const struct
    {
        const TCHAR* Name;
        const TCHAR* Number;
        ELightingBuildQuality Value;
    } Rows[] = {
        {TEXT("Preview"), TEXT("0"), ELightingBuildQuality::Quality_Preview},
        {TEXT("Medium"), TEXT("1"), ELightingBuildQuality::Quality_Medium},
        {TEXT("High"), TEXT("2"), ELightingBuildQuality::Quality_High},
        {TEXT("Production"), TEXT("3"), ELightingBuildQuality::Quality_Production}};
    const FString Wanted = Quality.IsEmpty() ? FString(TEXT("Production")) : Quality;
    for (const auto& Row : Rows)
    {
        if (Wanted == Row.Name || Wanted == Row.Number)
        {
            OutQuality = Row.Value;
            OutQualityName = Row.Name;
            return true;
        }
    }
    return false;
}

// What the build ended as. A failure says why a build can fail instead of a bare BUILD_FAILED.
void ReplyBuildLighting(UEngineWireSubsystem& Subsystem, const FString& RequestId,
    const TSharedPtr<FMcpBridgeWebSocket>& RequestingSocket, UWorld* World, const FString& QualityName,
    const McpLightingBuildRun::FEnded& Ended)
{
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetBoolField(TEXT("success"), Ended.bApplied);
    Resp->SetStringField(TEXT("quality"), QualityName);
    Resp->SetBoolField(TEXT("applied"), Ended.bApplied);
    Resp->SetNumberField(TEXT("durationSeconds"), Ended.Seconds);
    if (Ended.bApplied)
    {
        Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true,
            FString::Printf(TEXT("Lighting build (%s) completed and applied in %.0f s."), *QualityName, Ended.Seconds), Resp);
        return;
    }
    if (Ended.bCancelled)
    {
        Subsystem.SendAutomationResponse(RequestingSocket, RequestId, false,
            FString::Printf(TEXT("Lighting build (%s) cancelled after %.0f s; the level keeps the lighting it had."), *QualityName, Ended.Seconds),
            Resp, TEXT("CANCELLED"));
        return;
    }
    if (Ended.bBuilt)
    {
        Subsystem.SendAutomationResponse(RequestingSocket, RequestId, false,
            FString::Printf(TEXT("Lighting was built (%s) but not applied: the editor waits for Apply Now on its lighting notification, ")
                TEXT("because auto-apply is off (Editor Preferences > Level Editor > Miscellaneous) or Play is running."), *QualityName),
            Resp, TEXT("LIGHTING_NOT_APPLIED"));
        return;
    }
    TArray<FString> Reasons;
    int32 StaticLights = 0;
    int32 ImportanceVolumes = 0;
    if (!GetDefault<URendererSettings>()->bAllowStaticLighting)
    {
        Reasons.Add(TEXT("Project setting r.AllowStaticLighting is disabled (Rendering > Lighting)"));
    }
    if (World)
    {
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            ImportanceVolumes += It->IsA<ALightmassImportanceVolume>() ? 1 : 0;
            const ULightComponent* Light = It->FindComponentByClass<ULightComponent>();
            StaticLights += Light && Light->Mobility != EComponentMobility::Movable ? 1 : 0;
        }
    }
    if (StaticLights == 0)
    {
        Reasons.Add(TEXT("No static or stationary lights in the level; nothing to bake"));
    }
    if (ImportanceVolumes == 0)
    {
        Reasons.Add(TEXT("No LightmassImportanceVolume (create_lightmass_volume) - builds without one are slow or refused"));
    }
    if (Reasons.Num() == 0)
    {
        Reasons.Add(TEXT("Lightmass/Swarm reported failure; see the editor log (LogLightmassSolver, LogSwarm) for details"));
    }
    Resp->SetArrayField(TEXT("reasons"), McpHandlerUtils::ToJsonStringArray(Reasons));
    Resp->SetNumberField(TEXT("staticLightCount"), StaticLights);
    Resp->SetNumberField(TEXT("lightmassImportanceVolumeCount"), ImportanceVolumes);
    Subsystem.SendAutomationResponse(RequestingSocket, RequestId, false,
        FString::Printf(TEXT("Lighting build failed with quality: %s. %s"), *QualityName, *FString::Join(Reasons, TEXT("; "))),
        Resp, TEXT("BUILD_FAILED"));
}

}

bool HandleBuildLighting(
    UEngineWireSubsystem& Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Subsystem.SendAutomationError(
            RequestingSocket, RequestId, TEXT("Editor world not available"), TEXT("EDITOR_WORLD_NOT_AVAILABLE"));
        return true;
    }

    FString Quality;
    Payload->TryGetStringField(TEXT("quality"), Quality);

    ELightingBuildQuality QualityEnum = ELightingBuildQuality::Quality_Production;
    FString QualityName;
    if (!TryParseLightingQuality(Quality, QualityEnum, QualityName))
    {
        TSharedPtr<FJsonObject> Err = McpHandlerUtils::CreateResultObject();
        Err->SetStringField(TEXT("error"), TEXT("unknown_quality"));
        Err->SetStringField(TEXT("quality"), Quality);
        Err->SetStringField(TEXT("validValues"), TEXT("preview/0, medium/1, high/2, production/3"));
        Subsystem.SendAutomationResponse(
            RequestingSocket, RequestId, false, TEXT("Unknown lighting quality"), Err, TEXT("UNKNOWN_QUALITY"));
        return true;
    }

    // It answered success with skipped: true, which read as a lit level.
    const AWorldSettings* WS = World->GetWorldSettings();
    if (WS && WS->bForceNoPrecomputedLighting)
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId,
            TEXT("Nothing was built: this level's World Settings force no precomputed lighting (bForceNoPrecomputedLighting). "
                 "Set it to false first: inspect set_property with actorName WorldSettings, propertyName bForceNoPrecomputedLighting, value false."),
            TEXT("PRECOMPUTED_LIGHTING_DISABLED"));
        return true;
    }

    // A lighting build hands the renderer its new lightmaps and volumetric samples, and without a renderer (-nullrhi)
    // the engine asserts on the textures it cannot make (it died in RenderCore creating the first render target): the
    // editor went down. Nothing is built. The level's own refusal above comes first: it holds in any editor.
    if (!FApp::CanEverRender())
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId,
            TEXT("This editor has no renderer (-nullrhi), and a lighting build needs one to take its lightmaps: build lighting from an editor that renders. Nothing was built."),
            TEXT("NO_RENDERER"));
        return true;
    }

    // Started and left to the editor's tick: the call answers once the build has ended, and a cancel stops it.
    const TWeakObjectPtr<UEngineWireSubsystem> WeakSubsystem(&Subsystem);
    const TWeakObjectPtr<UWorld> WeakWorld(World);
    FString StartError;
    TFunction<void()> Cancel = McpLightingBuildRun::Start(QualityEnum,
        [WeakSubsystem, RequestId, QualityName](double Seconds)
        {
            if (UEngineWireSubsystem* Self = WeakSubsystem.Get())
            {
                Self->SendProgressUpdate(RequestId, -1.0f,
                    FString::Printf(TEXT("Building lighting (%s) for %.0f s."), *QualityName, Seconds), true);
            }
        },
        [WeakSubsystem, WeakWorld, RequestId, RequestingSocket, QualityName](const McpLightingBuildRun::FEnded& Ended)
        {
            UEngineWireSubsystem* Self = WeakSubsystem.Get();
            if (!Self)
            {
                return;
            }
            Self->RunLatentReply(RequestId, TEXT("manage_level build_lighting"), [Self, RequestId, RequestingSocket, WeakWorld, QualityName, Ended]()
            {
                ReplyBuildLighting(*Self, RequestId, RequestingSocket, WeakWorld.Get(), QualityName, Ended);
            });
        },
        StartError);
    if (!Cancel)
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId, StartError, TEXT("LIGHTING_BUILD_RUNNING"));
        return true;
    }
    Subsystem.RegisterAutomationRequestCancellation(RequestId, MoveTemp(Cancel));
    Subsystem.SendProgressUpdate(RequestId, 0.0f, FString::Printf(TEXT("Lighting build (%s) started."), *QualityName), true);
    return true;
}

bool HandleCreateLightmassVolume(
    UEngineWireSubsystem& Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    const FVector Location = ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector);
    const FVector Size = ExtractVectorField(Payload, TEXT("size"), FVector(1000.0));
    FString Name;
    Payload->TryGetStringField(TEXT("name"), Name);
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId, TEXT("No editor world available"), TEXT("NO_WORLD"));
        return true;
    }
    if (Size.GetMin() <= 0.0)
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId, TEXT("size must be above 0 on every axis. Nothing was created."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // A second actor under one label left every later call by that name on whichever came first.
    if (!Name.IsEmpty() && FindActorByNameInWorldForMcp(World, Name, true))
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("An actor named %s is already in the level; pick another name. Nothing was created."), *Name), TEXT("NAME_TAKEN"));
        return true;
    }

    // Into the editor level, which Lightmass bakes (in Play it went into the Play world and was gone on stop), with a box
    // brush of that size: the scaled empty brush it had has bounds {0,0,0} and marked nothing for Lightmass.
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Create Lightmass Importance Volume")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    ALightmassImportanceVolume* Volume = VolumeHelpers::SpawnVolumeActor<ALightmassImportanceVolume>(World, Name, Location, FRotator::ZeroRotator, Size * 0.5);
    if (!Volume)
    {
        Subsystem.SendAutomationError(
            RequestingSocket, RequestId, TEXT("Failed to spawn LightmassImportanceVolume"), TEXT("SPAWN_FAILED"));
        return true;
    }
    Volume->MarkPackageDirty();

    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("actorName"), McpActorRef(Volume));
    Resp->SetStringField(TEXT("actorPath"), Volume->GetPathName());
    Resp->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(Volume->GetActorLocation()));
    Resp->SetObjectField(TEXT("size"), McpHandlerUtils::VectorToJson(Volume->GetComponentsBoundingBox(true).GetSize()));
    Transaction.DescribeInto(Resp);
    McpHandlerUtils::AddVerification(Resp, Volume);
    Subsystem.SendAutomationResponse(
        RequestingSocket, RequestId, true, TEXT("LightmassImportanceVolume created"), Resp);
    return true;
}

}

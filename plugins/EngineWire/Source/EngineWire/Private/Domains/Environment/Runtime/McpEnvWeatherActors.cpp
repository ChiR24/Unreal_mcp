#include "Domains/Environment/McpEnvShared.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace McpEnvironmentHandlers {

bool McpConfigureParticleEmitter(const TSharedPtr<FJsonObject> &Payload, const FString &DefaultName,
                                        TSharedPtr<FJsonObject> Resp, FString &OutMessage, FString &OutErrorCode)
{
    AActor *Emitter = McpFindOrSpawnEnvironmentActor(Payload, AEmitter::StaticClass(), DefaultName);
    if (!Emitter)
    {
        OutMessage = TEXT("Failed to create particle emitter actor");
        OutErrorCode = TEXT("SPAWN_FAILED");
        return false;
    }

    UParticleSystemComponent *ParticleComponent = Cast<UParticleSystemComponent>(McpFindOrAddComponent(Emitter, UParticleSystemComponent::StaticClass(), TEXT("ParticleSystem")));
    FString ParticleSystemPath;
    if (ParticleComponent && Payload->TryGetStringField(TEXT("particleSystemPath"), ParticleSystemPath) && !ParticleSystemPath.IsEmpty())
    {
        if (UParticleSystem *ParticleSystem = LoadObject<UParticleSystem>(nullptr, *ParticleSystemPath))
        {
            ParticleComponent->Modify();
            ParticleComponent->SetTemplate(ParticleSystem);
            ParticleComponent->MarkRenderStateDirty();
            Resp->SetStringField(TEXT("particleSystemPath"), ParticleSystemPath);
        }
        else
        {
            Resp->SetStringField(TEXT("particleSystemError"), FString::Printf(TEXT("Particle system not found: %s"), *ParticleSystemPath));
        }
    }

    // Actor and component passes each report their own count; keep the sum.
    // Weather params such as density/speed match no UPROPERTY on AEmitter or
    // UParticleSystemComponent, so this is routinely zero.
    int32 TotalApplied = McpApplyEnvironmentSettings(Emitter, Payload, Resp);
    if (ParticleComponent)
    {
        TotalApplied += McpApplyEnvironmentSettings(ParticleComponent, Payload, Resp);
        Resp->SetStringField(TEXT("componentName"), ParticleComponent->GetName());
    }
    Resp->SetNumberField(TEXT("configuredPropertyCount"), TotalApplied);
    const bool bHasTemplate = ParticleComponent && ParticleComponent->Template != nullptr;
    Resp->SetBoolField(TEXT("hasParticleSystem"), bHasTemplate);
    Resp->SetStringField(TEXT("actorName"), McpActorRef(Emitter));
    Resp->SetStringField(TEXT("actorPath"), Emitter->GetPathName());
    McpHandlerUtils::AddVerification(Resp, Emitter);
    if (!bHasTemplate && TotalApplied == 0)
    {
        // Claiming "Configured particle emitter" for an emitter with no particle
        // system and no applied property is the false-success this capability was
        // reported for: nothing renders and nothing was set. Say so, and name the
        // input that would make it render.
        OutMessage = FString::Printf(
            TEXT("Particle emitter %s created but nothing was configured: no particleSystemPath was supplied and no payload property matched this emitter. Pass particleSystemPath to make it render."),
            *Emitter->GetActorLabel());
        return true;
    }
    OutMessage = FString::Printf(
        TEXT("Configured particle emitter %s (%d propert%s applied, particle system %s)"),
        *Emitter->GetActorLabel(), TotalApplied, (TotalApplied == 1 ? TEXT("y") : TEXT("ies")),
        bHasTemplate ? TEXT("set") : TEXT("not set"));
    return true;
}
bool McpConfigureSunPosition(const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FJsonObject> Resp,
                                    FString &OutMessage, FString &OutErrorCode)
{
    // Unnamed, the level's existing sun is moved; exact-matching "SunLight" spawned a second one
    // beside a sun labelled DirectionalLight.
    AActor *SunActor = McpFindOrSpawnEnvironmentActor(Payload, ADirectionalLight::StaticClass(), TEXT("SunLight"), true);
    if (!SunActor)
    {
        OutMessage = TEXT("Failed to create or find directional light");
        OutErrorCode = TEXT("SPAWN_FAILED");
        return false;
    }

    double Azimuth = SunActor->GetActorRotation().Yaw;
    double Elevation = -SunActor->GetActorRotation().Pitch;
    double Hour = 0.0;
    if (Payload->TryGetNumberField(TEXT("hour"), Hour) || Payload->TryGetNumberField(TEXT("time"), Hour))
    {
        Elevation = (FMath::Clamp(static_cast<float>(Hour), 0.0f, 24.0f) / 24.0f) * 360.0f - 90.0f;
    }
    Payload->TryGetNumberField(TEXT("azimuth"), Azimuth);
    Payload->TryGetNumberField(TEXT("elevation"), Elevation);

    SunActor->Modify();
    SunActor->SetActorRotation(McpSunRotation(Elevation, Azimuth));
    McpApplyEnvironmentSettings(SunActor, Payload, Resp);
    if (UDirectionalLightComponent *LightComponent = SunActor->FindComponentByClass<UDirectionalLightComponent>())
    {
        McpApplyEnvironmentSettings(LightComponent, Payload, Resp);
        LightComponent->MarkRenderStateDirty();
    }

    Resp->SetStringField(TEXT("actorName"), McpActorRef(SunActor));
    Resp->SetNumberField(TEXT("azimuth"), Azimuth);
    Resp->SetNumberField(TEXT("elevation"), Elevation);
    McpHandlerUtils::AddVerification(Resp, SunActor);
    OutMessage = TEXT("Sun position configured");
    return true;
}
namespace {
// A setting or material the body could not take fails the call instead of hiding in the reply.
bool McpWaterBodyEditFailed(const TSharedPtr<FJsonObject> &Resp, FString &OutMessage, FString &OutErrorCode)
{
    const TArray<TSharedPtr<FJsonValue>> *Errors = nullptr;
    const bool bSettingErrors = Resp->TryGetArrayField(TEXT("configurationErrors"), Errors) && Errors && Errors->Num() > 0;
    if (!bSettingErrors && !Resp->HasField(TEXT("materialError")))
    {
        return false;
    }
    OutMessage = TEXT("The water body exists but not every setting applied; see configurationErrors and materialError");
    OutErrorCode = TEXT("CONFIGURATION_FAILED");
    return true;
}
}
bool McpConfigureWaterBody(const TSharedPtr<FJsonObject> &Payload, const FString &ClassPath, const FString &DefaultName,
                                  TSharedPtr<FJsonObject> Resp, FString &OutMessage, FString &OutErrorCode)
{
    // Without the brush's content the body must not carve the landscape: the water brush the editor adds for it
    // renders the landscape with those assets missing, and some engines (5.0) crash on the render thread doing so.
    const FString MissingMesh = McpMissingWaterBodyMesh(ClassPath);
    if (!MissingMesh.IsEmpty())
    {
        Resp->SetArrayField(TEXT("missingContent"), McpHandlerUtils::ToJsonStringArray({MissingMesh}));
        OutMessage = FString::Printf(TEXT("No water body was made: the engine install lacks %s, which this body builds its surface from (the engine asserts without it). Install the Water plugin's content."), *MissingMesh);
        OutErrorCode = TEXT("WATER_CONTENT_MISSING");
        return false;
    }
    UWorld *World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        OutMessage = TEXT("World not available");
        OutErrorCode = TEXT("WORLD_NOT_AVAILABLE");
        return false;
    }
    const TArray<FString> Missing = McpMissingWaterBrushContent(World);
    const TArray<AActor *> BrushesBefore = McpWaterBrushManagers(World);
    // Material and collision go on the body this call made or found; a fresh lookup by name
    // returned the level's first ocean for an unnamed lake.
    AActor *WaterActor = nullptr;
    const bool bCreatedOrFound = McpConfigureActorAndComponent(Payload, ClassPath, DefaultName, FString(), Resp, OutMessage, OutErrorCode,
                                                               false, &WaterActor);
    if (bCreatedOrFound && WaterActor && Missing.Num() > 0)
    {
        McpKeepWaterOffLandscape(*WaterActor, BrushesBefore, Missing, Resp);
    }
    if (bCreatedOrFound && WaterActor)
    {
        McpApplyWaterBodyDefaults(WaterActor, Resp);
        const int32 Set = McpSetMaterialOnActor(WaterActor, Payload, Resp) + McpSetCollisionOnActor(WaterActor, Payload, Resp);
        // A body found with nothing to configure was answered as unchanged, unnamed: a default filled in (its mesh) or a
        // material or collision set here changed it after all, so it is named and the message says so.
        if ((Set > 0 || Resp->HasField(TEXT("defaultsApplied"))) && !Resp->HasField(TEXT("actorPath")))
        {
            McpHandlerUtils::AddVerification(Resp, WaterActor);
            OutMessage = FString::Printf(TEXT("Configured water body %s"), *WaterActor->GetActorLabel());
        }
    }
    return bCreatedOrFound && !McpWaterBodyEditFailed(Resp, OutMessage, OutErrorCode);
}
bool McpConfigureWaterBodyActor(const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FJsonObject> Resp,
                                       FString &OutMessage, FString &OutErrorCode)
{
    AActor *WaterActor = McpFindWaterBodyActor(Payload);
    if (!WaterActor)
    {
        OutMessage = TEXT("Water body actor not found");
        OutErrorCode = TEXT("WATER_BODY_NOT_FOUND");
        return false;
    }

    // A call with nothing to set, or settings naming nothing the body has, answered "configured".
    if (!Payload->HasField(TEXT("materialPath")) && !Payload->HasTypedField<EJson::Boolean>(TEXT("collisionEnabled")) &&
        !Payload->HasTypedField<EJson::Object>(TEXT("settings")))
    {
        OutMessage = TEXT("Nothing to set: send materialPath, collisionEnabled or settings.");
        OutErrorCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    // Modify() with no transaction open recorded nothing, so undo left the change.
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Configure Water Body")), EMcpMutationDurability::EditorStateOnly,
                                            TArray<UObject *>());
    const int32 Applied = McpApplyEnvironmentSettings(WaterActor, Payload, Resp) + McpSetMaterialOnActor(WaterActor, Payload, Resp) +
                          McpSetCollisionOnActor(WaterActor, Payload, Resp);
    Resp->SetStringField(TEXT("waterBodyName"), WaterActor->GetActorLabel());
    Resp->SetStringField(TEXT("actorPath"), WaterActor->GetPathName());
    if (McpWaterBodyEditFailed(Resp, OutMessage, OutErrorCode))
    {
        return false;
    }
    if (Applied == 0)
    {
        OutMessage = TEXT("Nothing applied: no settings key names a property of the water body actor.");
        OutErrorCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    WaterActor->MarkPackageDirty();
    Transaction.DescribeInto(Resp);
    McpHandlerUtils::AddVerification(Resp, WaterActor);
    OutMessage = TEXT("Water body configured");
    return true;
}

} // namespace McpEnvironmentHandlers

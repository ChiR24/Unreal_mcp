#include "Domains/Environment/McpEnvShared.h"

// The sky sphere rig create_sky_sphere places: a sky atmosphere, a directional sun and a sky light, each made or
// found by its label and configured from the request.
namespace McpEnvironmentHandlers {
namespace {

TSharedPtr<FJsonObject> MakeSkyRigPayload(
    const TSharedPtr<FJsonObject> &Payload, const FString &ActorName)
{
    TSharedPtr<FJsonObject> RigPayload = McpHandlerUtils::CreateResultObject();
    RigPayload->Values = Payload->Values;
    RigPayload->RemoveField(TEXT("targetActor"));
    RigPayload->RemoveField(TEXT("waterBodyName"));
    RigPayload->RemoveField(TEXT("name"));
    // One rotation or settings object cannot fit the atmosphere, sun and sky light at once:
    // settings keys one of them lacks failed the whole rig.
    RigPayload->RemoveField(TEXT("rotation"));
    RigPayload->RemoveField(TEXT("settings"));
    RigPayload->SetStringField(TEXT("actorName"), ActorName);
    return RigPayload;
}

bool ConfigureSkyRigActor(
    FEnvironmentBuildContext &Context, const FString &ActorClassPath,
    const FString &ComponentClassPath, const FString &ActorName,
    const TCHAR *ResponseName, const TCHAR *PathField,
    bool &bOutCreated, FString &OutMessage, FString &OutErrorCode)
{
    UClass *ActorClass = LoadClass<AActor>(nullptr, *ActorClassPath);
    const bool bExisted = ActorClass && McpFindActorByNameOrClass(ActorClass, ActorName);
    TSharedPtr<FJsonObject> ActorResponse = McpHandlerUtils::CreateResultObject();
    const TSharedPtr<FJsonObject> ActorPayload = MakeSkyRigPayload(Context.Payload, ActorName);
    bool bResult = McpConfigureActorAndComponent(
        ActorPayload, ActorClassPath, ActorName, ComponentClassPath,
        ActorResponse, OutMessage, OutErrorCode);
    FString ComponentPath;
    if (bResult &&
        (!ActorResponse->TryGetStringField(TEXT("componentPath"), ComponentPath) ||
         ComponentPath.IsEmpty()))
    {
        bResult = false;
        OutMessage = FString::Printf(
            TEXT("Required sky rig component could not be configured: %s"),
            *ComponentClassPath);
        OutErrorCode = TEXT("COMPONENT_CREATION_FAILED");
    }
    const TArray<TSharedPtr<FJsonValue>> *ConfigurationErrors = nullptr;
    if (bResult &&
        ActorResponse->TryGetArrayField(TEXT("configurationErrors"), ConfigurationErrors) &&
        ConfigurationErrors && !ConfigurationErrors->IsEmpty())
    {
        bResult = false;
        OutMessage = TEXT("One or more sky rig settings could not be applied");
        OutErrorCode = TEXT("CONFIGURATION_FAILED");
    }
    Context.Resp->SetObjectField(ResponseName, ActorResponse);
    FString ActorPath;
    if (ActorResponse->TryGetStringField(TEXT("actorPath"), ActorPath))
    {
        Context.Resp->SetStringField(PathField, ActorPath);
    }
    bOutCreated = !bExisted && !ActorPath.IsEmpty();
    return bResult;
}

// The mobility a new rig light gets: lightMobility when given, else Movable where the scene is lit dynamically (Lumen
// global illumination, or a project without static lighting) and the engine's own default otherwise. A Stationary sun
// waits for a lighting build that a dynamically lit scene never runs, and until then every shadow it casts reads "Preview".
void SetRigLightMobility(FEnvironmentBuildContext &Context, const TCHAR *ClassPath, const FString &Name)
{
    const FString Wanted = GetJsonStringField(Context.Payload, TEXT("lightMobility")).ToLower();
    const IConsoleVariable *Gi = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DynamicGlobalIlluminationMethod"));
    const IConsoleVariable *Static = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AllowStaticLighting"));
    const bool bDynamic = (Gi && Gi->GetInt() == 1) || (Static && Static->GetInt() == 0);
    const EComponentMobility::Type Mobility = Wanted == TEXT("static") ? EComponentMobility::Static
        : Wanted == TEXT("stationary") ? EComponentMobility::Stationary
        : Wanted == TEXT("movable") || bDynamic ? EComponentMobility::Movable : EComponentMobility::Stationary;
    UClass *Class = LoadClass<AActor>(nullptr, ClassPath);
    AActor *Light = Class ? McpFindActorByNameOrClass(Class, Name) : nullptr;
    if (!Light || !Light->GetRootComponent()) return;
    Light->GetRootComponent()->Modify();
    Light->GetRootComponent()->SetMobility(Mobility);
    Context.Resp->SetStringField(Class->IsChildOf(ADirectionalLight::StaticClass()) ? TEXT("sunMobility") : TEXT("skyLightMobility"),
                                 StaticEnum<EComponentMobility::Type>()->GetNameStringByValue(Mobility));
}

// The label of the level's own actor of ClassPath when none carries RigLabel, else RigLabel. A world draws one sky
// atmosphere and one sky light (Map Check MultipleSkyAtmospheres / MultipleSkyLights): the rig spawned a second beside
// one labelled otherwise, a success the level's Map Check then failed. Reused labels are listed in Reused.
FString LevelSkyActorLabel(const TCHAR *ClassPath, const FString &RigLabel, TArray<FString> &Reused)
{
    UClass *Class = LoadClass<AActor>(nullptr, ClassPath);
    if (!Class || McpFindActorByNameOrClass(Class, RigLabel))
    {
        return RigLabel;
    }
    const AActor *LevelOwn = McpFindActorByNameOrClass(Class, FString());
    if (!LevelOwn)
    {
        return RigLabel;
    }
    Reused.Add(LevelOwn->GetActorLabel());
    return LevelOwn->GetActorLabel();
}
} // namespace

bool CreateSkySphereRig(FEnvironmentBuildContext &Context)
{
    const FString BaseName = GetJsonStringField(Context.Payload, TEXT("name"));
    TArray<FString> Reused;
    const FString AtmosphereName = LevelSkyActorLabel(TEXT("/Script/Engine.SkyAtmosphere"),
        BaseName.IsEmpty() ? TEXT("SkyAtmosphere") : BaseName + TEXT("_Atmosphere"), Reused);
    const FString DirectionalName = BaseName.IsEmpty() ? TEXT("DirectionalLight") : BaseName + TEXT("_Sun");
    const FString SkyLightName = LevelSkyActorLabel(TEXT("/Script/Engine.SkyLight"),
        BaseName.IsEmpty() ? TEXT("SkyLight") : BaseName + TEXT("_SkyLight"), Reused);
    Context.Resp->SetArrayField(TEXT("reusedLevelActors"), McpHandlerUtils::ToJsonStringArray(Reused));

    bool bAtmosphereCreated = false;
    bool bDirectionalCreated = false;
    bool bSkyLightCreated = false;
    FString AtmosphereMessage;
    FString AtmosphereError;
    FString DirectionalMessage;
    FString DirectionalError;
    FString SkyLightMessage;
    FString SkyLightError;
    const bool bAtmosphereConfigured = ConfigureSkyRigActor(
        Context, TEXT("/Script/Engine.SkyAtmosphere"),
        TEXT("/Script/Engine.SkyAtmosphereComponent"), AtmosphereName,
        TEXT("skyAtmosphere"), TEXT("skyAtmosphereActorPath"),
        bAtmosphereCreated, AtmosphereMessage, AtmosphereError);
    const bool bDirectionalConfigured = ConfigureSkyRigActor(
        Context, TEXT("/Script/Engine.DirectionalLight"),
        TEXT("/Script/Engine.DirectionalLightComponent"), DirectionalName,
        TEXT("directionalLight"), TEXT("directionalLightActorPath"),
        bDirectionalCreated, DirectionalMessage, DirectionalError);
    const bool bSkyLightConfigured = ConfigureSkyRigActor(
        Context, TEXT("/Script/Engine.SkyLight"),
        TEXT("/Script/Engine.SkyLightComponent"), SkyLightName,
        TEXT("skyLight"), TEXT("skyLightActorPath"),
        bSkyLightCreated, SkyLightMessage, SkyLightError);

    if (bDirectionalCreated || Context.Payload->HasField(TEXT("lightMobility")))
    {
        SetRigLightMobility(Context, TEXT("/Script/Engine.DirectionalLight"), DirectionalName);
    }
    if (bSkyLightCreated || Context.Payload->HasField(TEXT("lightMobility")))
    {
        SetRigLightMobility(Context, TEXT("/Script/Engine.SkyLight"), SkyLightName);
    }
    const int32 CreatedActorCount =
        (bAtmosphereCreated ? 1 : 0) +
        (bDirectionalCreated ? 1 : 0) +
        (bSkyLightCreated ? 1 : 0);
    const int32 ConfiguredActorCount =
        (bAtmosphereConfigured ? 1 : 0) +
        (bDirectionalConfigured ? 1 : 0) +
        (bSkyLightConfigured ? 1 : 0);
    Context.Resp->SetNumberField(TEXT("createdActorCount"), CreatedActorCount);
    // Which ones this call made, by label: the actors to delete to take the rig away, never the level's own it reused.
    TArray<FString> Created;
    if (bAtmosphereCreated) { Created.Add(AtmosphereName); }
    if (bDirectionalCreated) { Created.Add(DirectionalName); }
    if (bSkyLightCreated) { Created.Add(SkyLightName); }
    Context.Resp->SetArrayField(TEXT("createdActors"), McpHandlerUtils::ToJsonStringArray(Created));
    Context.Resp->SetNumberField(TEXT("configuredActorCount"), ConfiguredActorCount);
    // Name the rig actors so callers can address them.
    Context.Resp->SetStringField(TEXT("atmosphereActor"), AtmosphereName);
    Context.Resp->SetStringField(TEXT("directionalLightActor"), DirectionalName);
    Context.Resp->SetStringField(TEXT("skyLightActor"), SkyLightName);
    Context.bSuccess =
        bAtmosphereConfigured && bDirectionalConfigured && bSkyLightConfigured;
    if (Context.bSuccess)
    {
        Context.Message = Reused.IsEmpty() ? FString(TEXT("Sky atmosphere, directional light, and skylight configured"))
            : FString::Printf(TEXT("Sky atmosphere, directional light, and skylight configured, using the level's own %s (a world draws one sky atmosphere and one sky light)"),
                              *FString::Join(Reused, TEXT(" and ")));
        Context.ErrorCode.Empty();
    }
    else if (!bAtmosphereConfigured)
    {
        Context.Message = AtmosphereMessage;
        Context.ErrorCode = AtmosphereError;
    }
    else if (!bDirectionalConfigured)
    {
        Context.Message = DirectionalMessage;
        Context.ErrorCode = DirectionalError;
    }
    else
    {
        Context.Message = SkyLightMessage;
        Context.ErrorCode = SkyLightError;
    }
    return true;
}
} // namespace McpEnvironmentHandlers

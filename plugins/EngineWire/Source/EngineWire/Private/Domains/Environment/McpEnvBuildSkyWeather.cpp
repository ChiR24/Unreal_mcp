#include "Domains/Environment/McpEnvShared.h"

namespace McpEnvironmentHandlers {

bool HandleBuildSkyWeatherAction(const FString &LowerSub, FEnvironmentBuildContext &Context)
{
    FString Message;
    FString ErrorCode;

    if (LowerSub == TEXT("create_sky_sphere"))
    {
        return CreateSkySphereRig(Context);
    }
    if (LowerSub == TEXT("configure_sky_atmosphere"))
    {
        return ConfigureEnvironmentActor(Context, TEXT("/Script/Engine.SkyAtmosphere"),
            TEXT("SkyAtmosphere"), TEXT("/Script/Engine.SkyAtmosphereComponent"), true);
    }
    if (LowerSub == TEXT("configure_sky_light"))
    {
        return ConfigureEnvironmentActor(Context, TEXT("/Script/Engine.SkyLight"),
            TEXT("SkyLight"), TEXT("/Script/Engine.SkyLightComponent"), true);
    }
    if (LowerSub == TEXT("configure_directional_light_atmosphere"))
    {
        return ConfigureEnvironmentActor(Context, TEXT("/Script/Engine.DirectionalLight"),
            TEXT("DirectionalLight"), TEXT("/Script/Engine.DirectionalLightComponent"), true);
    }
    if (LowerSub == TEXT("create_fog_volume") || LowerSub == TEXT("configure_exponential_height_fog"))
    {
        return ConfigureEnvironmentActor(Context, TEXT("/Script/Engine.ExponentialHeightFog"),
            TEXT("ExponentialHeightFog"), TEXT("/Script/Engine.ExponentialHeightFogComponent"),
            LowerSub == TEXT("configure_exponential_height_fog"));
    }
    if (LowerSub == TEXT("configure_volumetric_cloud"))
    {
        return ConfigureEnvironmentActor(Context, TEXT("/Script/Engine.VolumetricCloud"),
            TEXT("VolumetricCloud"), TEXT("/Script/Engine.VolumetricCloudComponent"), true);
    }
    if (LowerSub == TEXT("create_weather_system") || LowerSub == TEXT("configure_rain_particles"))
    {
        const bool bResult = McpConfigureParticleEmitter(
            Context.Payload, TEXT("WeatherEmitter"), Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("configure_snow_particles"))
    {
        const bool bResult = McpConfigureParticleEmitter(
            Context.Payload, TEXT("SnowEmitter"), Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("configure_lightning"))
    {
        const bool bResult = McpConfigureParticleEmitter(
            Context.Payload, TEXT("LightningEmitter"), Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("configure_wind"))
    {
        return ConfigureEnvironmentActor(Context, TEXT("/Script/Engine.WindDirectionalSource"),
            TEXT("WindDirectionalSource"), TEXT("/Script/Engine.WindDirectionalSourceComponent"), true);
    }
    if (LowerSub == TEXT("create_time_of_day_system"))
    {
        const bool bResult = McpCreateTimeOfDaySystem(Context.Payload, Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("set_time_of_day") || LowerSub == TEXT("configure_sun_position"))
    {
        const bool bResult = McpConfigureSunPosition(Context.Payload, Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("configure_light_color_curve"))
    {
        const bool bResult = McpCreateLinearColorCurve(
            Context.Payload, TEXT("MCP_LightColorCurve"), Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("configure_sky_color_curve"))
    {
        const bool bResult = McpCreateLinearColorCurve(
            Context.Payload, TEXT("MCP_SkyColorCurve"), Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    return false;
}

}

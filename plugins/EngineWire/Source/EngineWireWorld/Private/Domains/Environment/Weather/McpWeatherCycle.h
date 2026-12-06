// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class ULevelSequence;
class UWorld;

// A day of dynamic weather as a looping level sequence: build_environment compile_weather_cycle and audit_weather_cycle.
// The sun follows the solar position for a latitude and a day of the year (declination after Cooper 1969, the hour angle
// of local solar time); the weather is a Markov chain over states, one a segment, blended at the boundaries; from the two
// the sun's turn, intensity and colour temperature, the sky light, the height fog and the rain and snow emitters are
// keyed across the day, and the sequence plays looping in game. Each segment's state is a marked frame (weather:<state>),
// so the audit can judge the weather as well as the sun. The model is pure (McpWeatherModel.cpp).
namespace McpWeatherCycle
{
enum class EState : uint8
{
    Clear,
    Overcast,
    Rain,
    Storm,
    Fog,
    Snow,
    Count
};

const TCHAR* StateName(EState State);
/** The state named, or Count for none. */
EState StateNamed(const FString& Name);

// What a state does to the light and the air.
struct FLook
{
    double Sun = 1.0;  // share of the clear sun's direct light
    double Sky = 1.0;  // share of the clear sky light
    double Fog = 0.02; // height fog density
    bool bRain = false;
    bool bSnow = false;
};
FLook LookOf(EState State);

struct FSun
{
    double ElevationDeg = 0.0;
    double AzimuthDeg = 0.0; // from north (+X) toward east (+Y)
};

/** Where the sun stands at Hour of local solar time on DayOfYear at LatitudeDeg. */
FSun SunAt(double LatitudeDeg, int32 DayOfYear, double Hour);

struct FCycleSpec
{
    double LatitudeDeg = 45.0;
    int32 DayOfYear = 172;
    double SegmentHours = 3.0;
    double BlendHours = 1.0;
    int32 Seed = 1;
    TArray<EState> Schedule;  // one a segment; empty: drawn from the chain
    double Persistence = 0.6; // the chance a segment keeps the last one's state
    TArray<EState> Allowed;   // the states the chain draws from (default all but snow)
    double SunLux = 10.0;
    double SkyIntensity = 1.0;
};

/** The day's states, one a segment: the schedule asked, else a walk of the chain from clear that keeps a state with
 *  Persistence and otherwise moves to a neighbouring one (clear, overcast, rain, storm; fog and snow beside overcast). */
TArray<EState> States(const FCycleSpec& Spec);

// The keyed values at one hour.
struct FSample
{
    double Hour = 0.0;
    FSun Sun;
    double SunIntensity = 0.0;
    double Temperature = 6500.0;
    double SkyIntensity = 0.0;
    double FogDensity = 0.0;
    bool bRain = false;
    bool bSnow = false;
};

/** The day at Hour: the sun from SunAt, the weather blended from the states over BlendHours about each boundary (the
 *  last segment blends into the first at midnight, so the day loops). */
FSample SampleAt(const FCycleSpec& Spec, const TArray<EState>& Day, double Hour);

/** The hours keyed: every KeyMinutes from 0 to 24, each segment boundary, and sunrise and sunset found to the second,
 *  so no light is keyed on while the sun is down. OutSunrise and OutSunset: the hours the sun crosses the horizon going
 *  up and going down that day, each -1 when it does not (a polar day or night). */
TArray<double> KeyHours(const FCycleSpec& Spec, int32 Segments, double KeyMinutes, double& OutSunrise, double& OutSunset);

bool HandleCompileWeatherCycle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAuditWeatherCycle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** audit_weather_cycle's rules on a sequence (McpWeatherCycleAudit.cpp). */
TSharedPtr<FJsonObject> AuditCycle(ULevelSequence& Sequence, UWorld* World, const TSharedPtr<FJsonObject>& Payload);
} // namespace McpWeatherCycle

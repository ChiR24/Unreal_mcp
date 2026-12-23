// Copyright (c) 2025 EngineWire Contributors
// Lighting moods (build_environment compile_lighting_mood, audit_lighting_mood): a level lit as a time of day at a
// place, by physical light. The sun and the moon are put where they are at that latitude, longitude, date and hour
// (the NOAA solar position algorithm; the moon by the low-precision lunar theory, with its phase); a mood names the
// sun's height instead of the hour (golden hour is the sun 6 degrees up) and the hour is solved for it. The sun is a
// directional light of real illuminance (outside the atmosphere: the Sky Atmosphere reddens and dims it), the moon a
// second atmosphere light of its phase's illuminance, the sky a real-time captured Sky Light. What a camera would
// have to be set to is measured, not guessed: the level is rendered from the view, the manual exposure is solved
// until the frame's log-average brightness sits at the mood's key, and the Sky Light is scaled until the lighting
// ratio (key plus fill over fill, per lit pixel, from a render with only the key and one with only the fill) is the
// mood's. The audit renders again and holds the frame to the mood: its key, its ratio, clipped highlights and
// crushed shadows, the key's warmth against the fill's, a day sky not drawn as night, the sun's height, and one rig.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UWorld;
class ADirectionalLight;
class ASkyLight;
class APostProcessVolume;

namespace McpLightingMood {
// Where a body is in the sky: degrees above the horizon (refraction included) and from north towards east.
struct FSky {
  double Elevation = 0, Azimuth = 0;
};
struct FPlace {
  double Latitude = 45, Longitude = 0, UtcOffset = 0, NorthYaw = 0; // NorthYaw: the level's yaw of north (0: +X)
  int32 Year = 2026, Month = 6, Day = 21;
};
double JulianDay(const FPlace &Place, double LocalHours);
FSky Sun(const FPlace &Place, double LocalHours);
// The moon, and the share of its disc lit (0 new, 1 full) with its illuminance at the top of the atmosphere, lux.
FSky Moon(const FPlace &Place, double LocalHours, double &OutLit, double &OutLux);
// The first local hour of the day when the sun crosses Elevation rising (bMorning) or setting; false when it never
// does that day. bNoon: the hour of its highest point.
// OutHours is from this date's midnight, and may fall before it (< 0) or after the next (>= 24).
bool HourFor(const FPlace &Place, double Elevation, bool bMorning, double &OutHours);
double NoonHour(const FPlace &Place);
// A directional light's rotation for light arriving from a body at Sky.
FRotator LightRotation(const FSky &Sky, double NorthYaw);

struct FMood {
  FString Name;
  double SunElevation = 0; // what the mood is, when no hour is given
  bool bMorning = false, bNoon = false, bMidnight = false; // the sun rising; at its highest; at its lowest
  double Key = 0;     // stops above (below) middle grey for the frame's log-average
  double Ratio = 4;   // key plus fill over fill
  double Haze = 0.02; // the height fog's density
  double ElevationLo = -90, ElevationHi = 90; // the band the audit holds the sun to
  bool bWarm = false; // the key must be warmer than the fill
};
bool FindMood(const FString &Name, FMood &Out);
TArray<FString> MoodNames();

struct FSpec {
  FMood Mood;
  FPlace Place;
  double Hours = -1; // local hour; below 0: solved from the mood
  bool bSolveExposure = true, bSolveRatio = true;
  FVector ViewLocation = FVector::ZeroVector;
  FRotator ViewRotation = FRotator::ZeroRotator;
  bool bView = false; // a view was given; else the level viewport's
  double Fov = 90;
};
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
// viewLocation, viewRotation and fieldOfView alone (the audit's view).
bool ReadView(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);

// The rig: one sun (atmosphere light 0), one moon (atmosphere light 1), a Sky Atmosphere, a real-time Sky Light, a
// height fog and an unbound post-process volume with manual exposure, found by tag, then by kind, made when missing.
struct FRig {
  ADirectionalLight *Sun = nullptr, *Moon = nullptr;
  ASkyLight *Sky = nullptr;
  APostProcessVolume *Post = nullptr;
  AActor *Atmosphere = nullptr, *Fog = nullptr;
  TArray<FString> Made, Extra; // labels made; other atmosphere suns found
};
bool FindRig(UWorld &World, bool bCreate, FRig &Out, FString &OutWhy);
inline const TCHAR *const RigTag = TEXT("MCP_LightingMood");
void WriteMoodTags(FRig &Rig, const FSpec &Spec);
bool ReadMoodTags(const FRig &Rig, FMood &Out, double &OutElevation);

// One frame of the view, measured.
struct FFrame {
  double LogAverage = 0;     // display-linear log-average luminance of the final frame
  double Clipped = 0, Crushed = 0; // shares of the surfaces in the final frame with a channel at its top, or black
  double Ratio = 0;          // median of (key + fill) / fill over lit pixels; 0: no lit pixels
  double KeyOverFill = 0;    // median of key / fill over lit pixels: what the fill must be scaled by
  double LitShare = 0;       // share of the frame the key lights
  double KeyCct = 0, FillCct = 0; // correlated colour temperatures (K) of key and fill over the lit pixels
};
struct FView {
  FVector Location;
  FRotator Rotation;
  double Fov = 90;
  // A frame of a game window's size: rendered smaller, the same view reads darker than on screen (an arena's
  // log-average 0.213 at 256x144, 0.233 at 640x360, 0.242 at 1280x720 against 0.239 on a 1280x720 screen).
  FIntPoint Size = FIntPoint(1280, 720);
};
bool ResolveView(const FSpec &Spec, FView &Out, FString &OutWhy);
// Scene depth past this (cm) is the sky.
constexpr float SkyDepth = 1.0e7f;
// What the final frame shows beyond its log-average: the sky's share of the frame, the luminance of its darker fifth
// (display-linear, as the frame's: clouds lit white over a sky drawn black lift an average, not this) and the actors
// that draw a sky material over the Sky Atmosphere there ("SkyDome (M_SkyDome)"); and the surface pixels with a colour
// channel at its top, by index (row by row at View.Size).
struct FFrameRead {
  double SkyShare = 0, SkyDarkerFifth = 0;
  TArray<FString> SkyDrawnBy;
  TArray<int32> ClippedAt;
};
// The frame's sky pixels: no surface within SkyDepth, or a primitive drawn as the sky (McpDrawsSky: a dome or sphere
// with sky materials) nearest the camera there. Depth is the view's SCS_SceneDepth capture at View.Size.
TBitArray<> SkyPixels(UWorld &World, const FView &View, const TArray<FLinearColor> &Depth, TArray<FString> &OutDrawn);
// Which actors draw Pixels of View (indices row by row at View.Size), by share ("Floor (MI_Floor) 62%", the material
// named where the actor draws with one): at most Max of them, each at least a tenth (McpLightingMoodPixels.cpp).
TArray<FString> DrawnAt(UWorld &World, const FView &View, const TArray<int32> &Pixels, int32 Max = 3);
// The frame's log-average; clipped and crushed shares are of the surfaces in view, the sky left out.
double MeasureLogAverage(UWorld &World, const FView &View, double *OutClipped = nullptr, double *OutCrushed = nullptr,
                         FFrameRead *OutRead = nullptr);
// Renders the view lit by the key alone and by the fill alone. False when the scene shows no surface.
bool MeasureRatio(UWorld &World, FRig &Rig, const FView &View, FFrame &Out);
double Cct(const FLinearColor &LinearRgb);
// Middle grey 0.18, Key stops up.
inline double KeyTarget(double Key) { return 0.18 * FMath::Pow(2.0, Key); }
// The audit's bounds: the frame within a third of a stop of the key, at most 1% of the surfaces in view clipped.
constexpr double KeyToleranceStops = 1.0 / 3.0;
constexpr double MaxClippedShare = 0.01;
// In daylight the darker fifth of the sky in view sits at most this many stops under the key: darker, it reads as night.
constexpr double MaxSkyStopsUnderKey = 2.0;
// Sets the volume to manual exposure and solves its bias until the frame's log-average sits at Key; returns the stops off.
double SolveExposure(UWorld &World, FRig &Rig, const FView &View, double Key, int32 &OutRenders);
// Where the frame at the key clips more surfaces than the audit allows, lowers the bias within the key's tolerance to the
// brightest exposure that clips no more than that; returns the stops then off the key (Off unchanged where nothing had
// to move). OutClipped: the share clipped as left; false when no exposure in the band holds it (the key's bias kept).
bool HoldClipping(UWorld &World, FRig &Rig, const FView &View, double Key, double &Off, double &OutClipped, int32 &OutRenders);
// Draws the level viewport a few frames so the real-time sky capture and the lighting settle after a change.
void Settle(UWorld &World);

// bSettle: draw the level first so the real-time sky capture shows the lights as they stand (false right after compile).
TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode, bool bSettle = true);
// The look a mood is kept as by default: Mood_<mood>.
FString LookName(const FMood &Mood);
// Whether Payload asks to keep a look: keepLook true or a look name. Anything else (false, null, an empty list or object)
// asks for none, as the pre-queue gate reads it (McpPrequeueRecordPolicy::AsksFor): looks are every caller's, so a caller
// held to paths is refused exactly the calls that would keep one.
bool AsksToKeepLook(const TSharedPtr<FJsonObject> &Payload);
// keepLook (true, or a look name): the mood's view drawn settled and kept as a look (McpLook.h) for later audits to judge
// with FLIP. Null when not asked, or with OutWhy/OutCode when it could not be kept.
// DefaultName names the look when keepLook is true (the mood's LookName; volumetric lighting's its own).
TSharedPtr<FJsonObject> KeepLook(UWorld &World, const FView &Lit, const TSharedPtr<FJsonObject> &Payload, const FString &DefaultName, FString &OutWhy, FString &OutCode);
// The audit's looks rule: the looks named in lookNames, else DefaultName, drawn again and judged with FLIP; null
// when looks is false. OutJudged counts the looks that could be judged, OutChanged those that no longer render as kept.
TSharedPtr<FJsonObject> JudgeLooks(UWorld &World, const TSharedPtr<FJsonObject> &Payload, const FString &DefaultName, int32 &OutJudged, int32 &OutChanged, FString &OutDetail);
} // namespace McpLightingMood

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
namespace McpLightingHandlers {
bool HandleLightingMood(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}

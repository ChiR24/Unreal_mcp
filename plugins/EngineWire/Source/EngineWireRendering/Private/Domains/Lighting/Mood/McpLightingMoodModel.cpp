// Copyright (c) 2025 EngineWire Contributors
// The moods and the request. A mood is the sun's height (golden hour is the sun about 6 degrees up and setting, blue
// hour 4 to 6 below), the frame's key (how many stops above or below middle grey its log-average sits: a night is
// low key), the lighting ratio of key plus fill to fill (a clear noon is hard, about 7:1; overcast light is flat,
// about 1.5:1) and how hazy the air is.
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Dom/JsonObject.h"

namespace McpLightingMood {
namespace {
struct FPreset {
  const TCHAR *Name;
  double Elevation;
  bool bMorning, bNoon, bMidnight;
  double Key, Ratio, Haze, Lo, Hi;
  bool bWarm;
};
const FPreset Presets[] = {
    {TEXT("dawn"), 2, true, false, false, -0.5, 3.0, 0.035, -1, 6, true},
    {TEXT("morning"), 20, true, false, false, 0.0, 5.0, 0.015, 12, 35, false},
    {TEXT("noon"), 0, false, true, false, 0.0, 7.0, 0.008, -90, 90, false},
    {TEXT("afternoon"), 30, false, false, false, 0.0, 5.0, 0.012, 20, 45, false},
    {TEXT("golden_hour"), 6, false, false, false, -0.3, 4.0, 0.025, 2, 10, true},
    {TEXT("dusk"), 1, false, false, false, -0.7, 2.5, 0.03, -1, 4, true},
    {TEXT("blue_hour"), -5, false, false, false, -1.0, 1.0, 0.02, -8, -3, false},
    {TEXT("night"), -20, false, false, true, -2.0, 3.0, 0.01, -90, -18, false},
    {TEXT("overcast"), 35, false, false, false, 0.3, 1.5, 0.06, 15, 70, false},
};

bool ReadDate(const FString &Text, FPlace &Place) {
  TArray<FString> Parts;
  Text.ParseIntoArray(Parts, TEXT("-"));
  if (Parts.Num() != 3) {
    return false;
  }
  Place.Year = FCString::Atoi(*Parts[0]);
  Place.Month = FCString::Atoi(*Parts[1]);
  Place.Day = FCString::Atoi(*Parts[2]);
  return Place.Year >= 1900 && Place.Year <= 2100 && Place.Month >= 1 && Place.Month <= 12 && Place.Day >= 1 && Place.Day <= FDateTime::DaysInMonth(Place.Year, Place.Month);
}

bool ReadTriple(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Name, double Out[3]) {
  const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
  if (!Payload->TryGetArrayField(Name, Values) || Values->Num() != 3) {
    return false;
  }
  for (int32 I = 0; I < 3; ++I) {
    Out[I] = (*Values)[I]->AsNumber();
  }
  return true;
}
} // namespace

bool FindMood(const FString &Name, FMood &Out) {
  for (const FPreset &P : Presets) {
    if (Name.Equals(P.Name, ESearchCase::IgnoreCase)) {
      Out.Name = P.Name;
      Out.SunElevation = P.Elevation;
      Out.bMorning = P.bMorning;
      Out.bNoon = P.bNoon;
      Out.bMidnight = P.bMidnight;
      Out.Key = P.Key;
      Out.Ratio = P.Ratio;
      Out.Haze = P.Haze;
      Out.ElevationLo = P.Lo;
      Out.ElevationHi = P.Hi;
      Out.bWarm = P.bWarm;
      return true;
    }
  }
  return false;
}

TArray<FString> MoodNames() {
  TArray<FString> Out;
  for (const FPreset &P : Presets) {
    Out.Add(P.Name);
  }
  return Out;
}

bool ReadView(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  double At[3], Turn[3];
  Out.bView = ReadTriple(Payload, TEXT("viewLocation"), At);
  if (Out.bView != ReadTriple(Payload, TEXT("viewRotation"), Turn)) {
    OutWhy = TEXT("viewLocation [x, y, z] and viewRotation [pitch, yaw, roll] go together");
    return false;
  }
  if (Out.bView) {
    Out.ViewLocation = FVector(At[0], At[1], At[2]);
    Out.ViewRotation = FRotator(Turn[0], Turn[1], Turn[2]);
  }
  Payload->TryGetNumberField(TEXT("fieldOfView"), Out.Fov);
  Out.Fov = FMath::Clamp(Out.Fov, 10.0, 150.0);
  return true;
}

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  FPlace &Place = Out.Place;
  Payload->TryGetNumberField(TEXT("latitude"), Place.Latitude);
  Payload->TryGetNumberField(TEXT("longitude"), Place.Longitude);
  Place.UtcOffset = FMath::RoundToDouble(Place.Longitude / 15.0);
  Payload->TryGetNumberField(TEXT("utcOffset"), Place.UtcOffset);
  Payload->TryGetNumberField(TEXT("northYaw"), Place.NorthYaw);
  if (FMath::Abs(Place.Latitude) > 90 || FMath::Abs(Place.Longitude) > 180 || FMath::Abs(Place.UtcOffset) > 14) {
    OutWhy = TEXT("latitude is -90 to 90, longitude -180 to 180 (east positive), utcOffset -14 to 14 hours");
    return false;
  }
  const FString Date = GetJsonStringField(Payload, TEXT("date"));
  if (!Date.IsEmpty() && !ReadDate(Date, Place)) {
    OutWhy = FString::Printf(TEXT("date `%s` is not a day: YYYY-MM-DD, 1900 to 2100"), *Date);
    return false;
  }
  Payload->TryGetNumberField(TEXT("hour"), Out.Hours);
  if (Payload->HasField(TEXT("hour")) && (Out.Hours < 0 || Out.Hours >= 24)) {
    OutWhy = TEXT("hour is the local time, 0 to 24 (14.5 is 14:30)");
    return false;
  }
  const FString Name = GetJsonStringField(Payload, TEXT("mood"));
  if (Name.IsEmpty() && Out.Hours < 0) {
    OutWhy = FString::Printf(TEXT("give a mood (%s) or an hour"), *FString::Join(MoodNames(), TEXT(", ")));
    return false;
  }
  if (!Name.IsEmpty() && !FindMood(Name, Out.Mood)) {
    OutWhy = FString::Printf(TEXT("mood `%s` is not one of %s"), *Name, *FString::Join(MoodNames(), TEXT(", ")));
    return false;
  }
  if (Name.IsEmpty()) {
    // An hour without a mood: the mood whose band holds the sun then.
    const double Elevation = Sun(Place, Out.Hours).Elevation;
    const bool bMorning = Out.Hours < NoonHour(Place);
    FindMood(Elevation < -18 ? TEXT("night") : Elevation < -2 ? TEXT("blue_hour") : Elevation < 4 ? (bMorning ? TEXT("dawn") : TEXT("dusk"))
                         : Elevation < 12 ? (bMorning ? TEXT("dawn") : TEXT("golden_hour")) : Elevation < 40 ? (bMorning ? TEXT("morning") : TEXT("afternoon")) : TEXT("noon"),
             Out.Mood);
    Out.Mood.ElevationLo = Elevation - 1;
    Out.Mood.ElevationHi = Elevation + 1;
  }
  Payload->TryGetNumberField(TEXT("exposureKey"), Out.Mood.Key);
  Payload->TryGetNumberField(TEXT("lightingRatio"), Out.Mood.Ratio);
  Payload->TryGetNumberField(TEXT("haze"), Out.Mood.Haze);
  Payload->TryGetBoolField(TEXT("solveExposure"), Out.bSolveExposure);
  Payload->TryGetBoolField(TEXT("solveRatio"), Out.bSolveRatio);
  if (FMath::Abs(Out.Mood.Key) > 4 || Out.Mood.Ratio < 1 || Out.Mood.Ratio > 32 || Out.Mood.Haze < 0 || Out.Mood.Haze > 0.5) {
    OutWhy = TEXT("exposureKey is -4 to 4 stops, lightingRatio 1 to 32, haze 0 to 0.5");
    return false;
  }
  return ReadView(Payload, Out, OutWhy);
}
} // namespace McpLightingMood

// Copyright (c) 2025 EngineWire Contributors
// The camera and the sun of compile_archviz_views: a cine camera's sensor, lens, focus and manual exposure set for the
// series, and the sun found and stood at an hour of a day.
#include "Domains/Environment/ArchViz/McpArchViz.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Dom/JsonObject.h"
#include "Domains/Environment/Weather/McpWeatherCycle.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"

namespace McpArchViz {
// The sun stood at an hour of a day; the caller turns the light to point away from it.
ADirectionalLight *SunFor(UWorld &World, const TSharedPtr<FJsonObject> &Sun, double &OutElevationDeg, double &OutAzimuthDeg, FString &OutWhy,
                          FString &OutCode) {
  const FString Name = GetJsonStringField(Sun, TEXT("sunActor"), TEXT(""));
  ADirectionalLight *Light = Name.IsEmpty() ? nullptr : Cast<ADirectionalLight>(FindActorByNameInWorldForMcp(&World, Name, true));
  for (TActorIterator<ADirectionalLight> It(&World); It && Name.IsEmpty() && !Light; ++It) {
    Light = *It;
  }
  if (!Light) {
    OutCode = TEXT("SUN_NOT_FOUND");
    OutWhy = Name.IsEmpty() ? TEXT("The level has no directional light to be the sun: add one or name it in sun.sunActor.")
                            : FString::Printf(TEXT("No directional light named %s"), *Name);
    return nullptr;
  }
  const McpWeatherCycle::FSun At = McpWeatherCycle::SunAt(GetJsonNumberField(Sun, TEXT("latitude"), 45.0),
                                                          int32(GetJsonNumberField(Sun, TEXT("dayOfYear"), 172.0)), GetJsonNumberField(Sun, TEXT("hour"), 10.0));
  if (At.ElevationDeg <= 0.0) {
    OutCode = TEXT("INVALID_ARGUMENT");
    OutWhy = FString::Printf(TEXT("The sun is %.1f degrees below the horizon at that hour: pick an hour of daylight."), -At.ElevationDeg);
    return nullptr;
  }
  OutElevationDeg = At.ElevationDeg;
  OutAzimuthDeg = At.AzimuthDeg;
  return Light;
}

void SetLens(ACineCameraActor &Camera, const FLens &Lens, double FocusCm, const TSharedPtr<FJsonObject> &Payload) {
  UCineCameraComponent *Cine = Camera.GetCineCameraComponent();
  Cine->Modify();
  Cine->Filmback.SensorWidth = float(Lens.SensorWidthMm);
  Cine->Filmback.SensorHeight = float(Lens.SensorWidthMm / Lens.Aspect);
  Cine->Filmback.SensorAspectRatio = float(Lens.Aspect);
  Cine->LensSettings.MinFocalLength = FMath::Min(Cine->LensSettings.MinFocalLength, float(Lens.FocalMm()));
  Cine->SetCurrentFocalLength(float(Lens.FocalMm()));
  const double FStop = FMath::Clamp(GetJsonNumberField(Payload, TEXT("fstop"), 8.0), 1.0, 32.0);
  const double Iso = FMath::Clamp(GetJsonNumberField(Payload, TEXT("iso"), 100.0), 50.0, 25600.0);
  Cine->LensSettings.MaxFStop = FMath::Max(Cine->LensSettings.MaxFStop, float(FStop));
  Cine->CurrentAperture = float(FStop);
  Cine->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
  Cine->FocusSettings.ManualFocusDistance = float(FocusCm);
  FPostProcessSettings &Post = Cine->PostProcessSettings;
  Post.bOverride_AutoExposureMethod = true;
  Post.AutoExposureMethod = AEM_Manual;
  Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
  Post.AutoExposureApplyPhysicalCameraExposure = true;
  Post.bOverride_CameraShutterSpeed = true;
  Post.CameraShutterSpeed = float(1.0 / ShutterFor(GetJsonNumberField(Payload, TEXT("ev100"), 7.0), FStop, Iso));
  Post.bOverride_CameraISO = true;
  Post.CameraISO = float(Iso);
  Post.bOverride_DepthOfFieldFstop = true;
  Post.DepthOfFieldFstop = float(FStop);
}
} // namespace McpArchViz

// Copyright (c) 2025 EngineWire Contributors
// compile_lighting_mood and audit_lighting_mood (build_environment). Compile solves the hour for the mood (or takes
// the hour given), puts the sun and the moon where they are then, lights the rig with them, scales the Sky Light
// until the lighting ratio is the mood's, solves the manual exposure until the frame sits at the mood's key, keeps the
// targets on the exposure volume and proves the result with the audit.
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Misc/App.h"

namespace McpLightingMood {
namespace {
constexpr double SunLux = 120000; // the sun's illuminance outside the atmosphere, as the Sky Atmosphere expects it

void Light(ADirectionalLight &Actor, int32 Index, double Lux, const FSky &Sky, double NorthYaw, double Kelvin) {
  UDirectionalLightComponent &C = *Cast<UDirectionalLightComponent>(Actor.GetLightComponent());
  C.Modify();
  C.SetMobility(EComponentMobility::Movable);
  C.SetAtmosphereSunLight(true);
  C.SetAtmosphereSunLightIndex(Index);
  C.SetLightColor(FLinearColor::White);
  C.SetUseTemperature(Kelvin > 0);
  if (Kelvin > 0) {
    C.SetTemperature(Kelvin);
  }
  C.SetIntensity(Lux);
  C.SetLightingChannels(true, false, false);
  Actor.SetActorRotation(LightRotation(Sky, NorthYaw));
}

TSharedPtr<FJsonObject> Body(const FSky &Sky, double Lux) {
  const TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
  O->SetNumberField(TEXT("elevation"), Sky.Elevation);
  O->SetNumberField(TEXT("azimuth"), Sky.Azimuth);
  O->SetNumberField(TEXT("lux"), Lux);
  return O;
}

// The Sky Light scaled until (key + fill) / fill is the mood's; past four times its physical brightness the key is
// dimmed instead (an overcast sky lights as much as the sun it hides). Returns the renders made.
int32 SolveRatio(UWorld &World, FRig &Rig, const FView &View, double Target, TArray<FString> &Notes) {
  USkyLightComponent &Sky = *Rig.Sky->GetLightComponent();
  int32 Renders = 0;
  for (int32 Round = 0; Round < 3; ++Round) {
    FFrame F;
    Renders += 3;
    if (!MeasureRatio(World, Rig, View, F) || F.LitShare < 0.02 || F.KeyOverFill <= 0) {
      Notes.Add(TEXT("no surface in view is lit by the key: the lighting ratio was not solved"));
      return Renders;
    }
    if (FMath::Abs(F.Ratio / Target - 1) <= 0.1) {
      return Renders;
    }
    const double Wanted = Sky.Intensity * F.KeyOverFill / (Target - 1);
    const double Kept = FMath::Clamp(Wanted, 0.02, 4.0);
    Sky.SetIntensity(Kept);
    if (Wanted > Kept) {
      UDirectionalLightComponent &Key = *Cast<UDirectionalLightComponent>((-Rig.Sun->GetActorRotation().Pitch > 0 ? Rig.Sun : Rig.Moon)->GetLightComponent());
      Key.SetIntensity(Key.Intensity * Kept / Wanted);
      Settle(World); // the key lights the sky the Sky Light captures
    }
  }
  return Renders;
}
} // namespace
} // namespace McpLightingMood

bool McpLightingHandlers::HandleLightingMood(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  using namespace McpLightingMood;
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge.SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  const bool bCompile = McpConsolidatedActions::GetPayloadSubAction(Payload) == TEXT("compile_lighting_mood");
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    return Fail(TEXT("No level is open."), TEXT("NO_WORLD"));
  }
  if (McpHandlerUtils::IsPlaySessionRunning() && !GEditor->bIsSimulatingInEditor) {
    return Fail(TEXT("A lighting mood is measured in the edited level: stop Play In Editor first."), TEXT("PIE_ACTIVE"));
  }
  FString Why, Code;
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpLightingMood::Audit(*World, Payload, Why, Code);
    if (Audit) {
      McpHandlerUtils::MarkNoAssetsChanged(Audit);
    }
    Bridge.SendAutomationResponse(Socket, RequestId, Audit.IsValid(), Audit ? FString::Printf(TEXT("Lighting mood audited: %s"), *Audit->GetStringField(TEXT("verdict"))) : Why, Audit, Audit ? FString() : Code);
    return true;
  }

  FSpec Spec;
  if (!ReadSpec(Payload, Spec, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  if ((Spec.bSolveExposure || Spec.bSolveRatio) && !FApp::CanEverRender()) {
    return Fail(TEXT("This editor does not render (-nullrhi), so the exposure and the lighting ratio cannot be measured: run with rendering, or set solveExposure and solveRatio false."), TEXT("NO_RENDERER"));
  }
  FMood &Mood = Spec.Mood;
  double Hours = Spec.Hours;
  const double Noon = NoonHour(Spec.Place);
  if (Hours < 0 && (Mood.bNoon || Mood.bMidnight)) {
    Hours = Noon + (Mood.bMidnight ? 12.0 : 0.0);
  } else if (Hours < 0 && !HourFor(Spec.Place, Mood.SunElevation, Mood.bMorning, Hours)) {
    return Fail(FString::Printf(TEXT("On %04d-%02d-%02d at latitude %g the sun never stands %g degrees up %s (noon %.1f, midnight %.1f degrees): pick another date, place or mood."),
                                Spec.Place.Year, Spec.Place.Month, Spec.Place.Day, Spec.Place.Latitude, Mood.SunElevation, Mood.bMorning ? TEXT("rising") : TEXT("setting"),
                                Sun(Spec.Place, Noon).Elevation, Sun(Spec.Place, Noon + 12).Elevation),
                TEXT("MOOD_UNREACHABLE"));
  }
  const FSky SunSky = Sun(Spec.Place, Hours);
  if (Mood.bMidnight && SunSky.Elevation > Mood.ElevationHi) {
    return Fail(FString::Printf(TEXT("At latitude %g on that date the sun is %.1f degrees up at its lowest: there is no night."), Spec.Place.Latitude, SunSky.Elevation), TEXT("MOOD_UNREACHABLE"));
  }
  double Lit = 0, MoonLux = 0;
  const FSky MoonSky = Moon(Spec.Place, Hours, Lit, MoonLux);
  FView View;
  if (!ResolveView(Spec, View, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  FString KeepAs;
  if (Payload->TryGetStringField(TEXT("keepLook"), KeepAs) && !McpLook::ValidName(KeepAs, Why)) {
    return Fail(FString::Printf(TEXT("keepLook: %s"), *Why), TEXT("INVALID_ARGUMENT"));
  }

  FRig Found;
  FindRig(*World, false, Found, Why);
  TArray<UObject *> Touched = {World->PersistentLevel};
  for (AActor *A : TArray<AActor *>{Found.Sun, Found.Moon, Found.Sky, Found.Post, Found.Fog, Found.Atmosphere}) {
    if (A) {
      Touched.Add(A);
    }
  }
  const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Lighting Mood")), EMcpMutationDurability::EditorStateOnly, Touched);
  if (!Transaction.IsRecordingUndo()) {
    return Fail(Transaction.GetRefusalDetail(), Transaction.GetRefusalCode());
  }
  FRig Rig;
  if (!FindRig(*World, true, Rig, Why)) {
    return Fail(Why, TEXT("SPAWN_FAILED"));
  }
  // Past astronomical twilight (the sun 18 degrees down) no sunlight reaches the sky at all.
  Light(*Rig.Sun, 0, SunSky.Elevation < -18 ? 0 : SunLux, SunSky, Spec.Place.NorthYaw, 0);
  Light(*Rig.Moon, 1, MoonLux, MoonSky, Spec.Place.NorthYaw, 4100);
  // Translucency, water and volumetric fog take one directional light. At equal priority the renderer picks the
  // brighter and the editor puts "multiple directional lights are competing" over every view: the key (the sun while
  // it is up, else the moon) is ranked first.
  const bool bSunKeys = SunSky.Elevation > 0;
#if MCP_HAS_DIRECTIONAL_LIGHT_FORWARD_SHADING_PRIORITY
  Cast<UDirectionalLightComponent>(Rig.Sun->GetLightComponent())->SetForwardShadingPriority(bSunKeys ? 1 : 0);
  Cast<UDirectionalLightComponent>(Rig.Moon->GetLightComponent())->SetForwardShadingPriority(bSunKeys ? 0 : 1);
#endif
  USkyLightComponent &Sky = *Rig.Sky->GetLightComponent();
  Sky.Modify();
  Sky.SetMobility(EComponentMobility::Movable);
  Sky.SourceType = SLS_CapturedScene;
#if MCP_HAS_SKY_LIGHT_SET_REAL_TIME_CAPTURE
  Sky.SetRealTimeCapture(true);
#elif MCP_HAS_SKY_LIGHT_SET_REAL_TIME_CAPTURE_ENABLED
  Sky.SetRealTimeCaptureEnabled(true);
#else
  // No setter before 5.3: the property is private, so it is set as the Details panel sets it.
  if (FBoolProperty *RealTime = FindFProperty<FBoolProperty>(USkyLightComponent::StaticClass(), TEXT("bRealTimeCapture"))) {
    RealTime->SetPropertyValue_InContainer(&Sky, true);
  }
#endif
  Sky.SetIntensity(1.f);
  Sky.RecaptureSky();
  UExponentialHeightFogComponent *Fog = Cast<AExponentialHeightFog>(Rig.Fog)->GetComponent();
  Fog->Modify();
  Fog->SetFogDensity(Mood.Haze);
  Rig.Post->Modify();
  Rig.Post->bUnbound = true;
  Settle(*World);

  TArray<FString> Notes;
  int32 Renders = 0, ExposureRenders = 0;
  if (Spec.bSolveRatio && Mood.Ratio > 1.05) {
    Renders += SolveRatio(*World, Rig, View, Mood.Ratio, Notes);
  }
  double Off = 0;
  if (Spec.bSolveExposure) {
    Off = SolveExposure(*World, Rig, View, Mood.Key, ExposureRenders);
    Renders += ExposureRenders;
    if (FMath::Abs(Off) > 0.1) {
      Notes.Add(FString::Printf(TEXT("the exposure stopped %+.2f stops from the key: the tone curve cannot reach it in this view"), Off));
    }
    double Clipped = 0;
    const double AtKey = Off;
    if (!HoldClipping(*World, Rig, View, Mood.Key, Off, Clipped, Renders)) {
      Notes.Add(FString::Printf(TEXT("%.1f%% of the surfaces clip (a colour channel at its top) even a third of a stop under the key: the brightest ones are too bright for this mood (a darker or less saturated albedo, the sun turned off the view's axis with northYaw, or a lower exposureKey)"), 100 * Clipped));
    } else if (Off != AtKey) {
      Notes.Add(FString::Printf(TEXT("the exposure sits %+.2f stops from the key so no more than 1%% of the surfaces clip"), Off));
    }
  }
  WriteMoodTags(Rig, Spec);

  // The proof reads the targets back from the volume, overrides included.
  const TSharedPtr<FJsonObject> Asked = MakeShared<FJsonObject>();
  Asked->Values = Payload->Values;
  Asked->RemoveField(TEXT("mood"));
  if (Payload->HasField(TEXT("keepLook"))) {
    Asked->SetBoolField(TEXT("looks"), false); // the look about to be kept replaces the one it would be judged against
  }
  const TSharedPtr<FJsonObject> Proof = McpLightingMood::Audit(*World, Asked, Why, Code, false);
  const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
  Transaction.DescribeInto(Report);
  FString LookWhy, LookCode;
  const TSharedPtr<FJsonObject> Look = KeepLook(*World, View, Payload, LookName(Mood), LookWhy, LookCode);
  if (Look) {
    Report->SetObjectField(TEXT("look"), Look);
    // Kept as a Play test too: the running game draws the view as the look was kept.
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("build_environment.compile_lighting_mood"),
                                   Look->GetBoolField(TEXT("kept")) ? TArray<FString>{FString::Printf(TEXT("inPlay pose looksLike %s"), *Look->GetStringField(TEXT("name")))} : TArray<FString>(),
                                   1.5);
  } else if (!LookWhy.IsEmpty()) {
    Report->SetStringField(TEXT("lookError"), FString::Printf(TEXT("%s: %s"), *LookCode, *LookWhy));
  }
  const FString Verdict = Proof ? Proof->GetStringField(TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("mood"), Mood.Name);
  Report->SetStringField(TEXT("date"), FString::Printf(TEXT("%04d-%02d-%02d"), Spec.Place.Year, Spec.Place.Month, Spec.Place.Day));
  // The clock reading, with the day it falls on when that is not the date given (a moment solved past midnight).
  const int32 DayOffset = FMath::FloorToInt32(Hours / 24.0);
  const double Clock = Hours - 24.0 * DayOffset;
  Report->SetNumberField(TEXT("hour"), Clock);
  Report->SetStringField(TEXT("time"), FString::Printf(TEXT("%02d:%02d"), int32(Clock), int32(FMath::Fmod(Clock, 1.0) * 60.0)));
  if (DayOffset != 0) {
    Report->SetNumberField(TEXT("dayOffset"), DayOffset);
  }
  Report->SetNumberField(TEXT("utcOffset"), Spec.Place.UtcOffset);
  Report->SetObjectField(TEXT("sun"), Body(SunSky, Rig.Sun->GetLightComponent()->Intensity));
  const TSharedPtr<FJsonObject> MoonOut = Body(MoonSky, MoonLux);
  MoonOut->SetNumberField(TEXT("lit"), Lit);
  Report->SetObjectField(TEXT("moon"), MoonOut);
#if MCP_HAS_DIRECTIONAL_LIGHT_FORWARD_SHADING_PRIORITY
  Report->SetStringField(TEXT("forwardShading"), bSunKeys ? TEXT("sun") : TEXT("moon"));
#endif
  Report->SetNumberField(TEXT("skyLightIntensity"), Sky.Intensity);
  Report->SetNumberField(TEXT("exposureBias"), Rig.Post->Settings.AutoExposureBias);
  Report->SetNumberField(TEXT("renders"), Renders);
  TArray<TSharedPtr<FJsonValue>> Made, NoteValues;
  for (const FString &M : Rig.Made) {
    Made.Add(MakeShared<FJsonValueString>(M));
  }
  for (const FString &N : Notes) {
    NoteValues.Add(MakeShared<FJsonValueString>(N));
  }
  Report->SetArrayField(TEXT("made"), Made);
  Report->SetArrayField(TEXT("notes"), NoteValues);
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  }
  Bridge.SendAutomationResponse(Socket, RequestId, true,
                                FString::Printf(TEXT("Lit as %s: %s local, the sun %.1f degrees up at %.0f degrees, the moon %.0f%% lit; proof %s."), *Mood.Name,
                                                *Report->GetStringField(TEXT("time")), SunSky.Elevation, SunSky.Azimuth, 100 * Lit, *Verdict),
                                Report);
  return true;
}

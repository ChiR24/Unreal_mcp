// Copyright (c) 2025 EngineWire Contributors
// audit_lighting_mood: the level rendered from the view and held to its mood, writing nothing. exposure: the frame's
// log-average within a third of a stop of the key; ratio: the measured lighting ratio within a quarter of the mood's
// (when a key light is up and lights some of the frame); clipping: at most 1% of the surfaces in view with a colour
// channel at its top (a sky blown out round the sun is no fault), naming where most of them are (DrawnAt); shadows: at
// most 5% of them crushed to black (20% at night); warmth: in a warm mood the key at least 500 K warmer than the fill;
// sun: its height in the mood's band; rig: one sun and one moon on the atmosphere, a real-time Sky Light and a manual,
// unbound exposure volume; looks: the mood's kept looks (or those in lookNames) drawn again and judged with FLIP as
// visual regressions (McpLightingMoodLook.cpp); sky: with the sun up, the darker fifth of the sky in view at most two
// stops under the key, naming a sky material drawn over it (McpLightingMoodPixels.cpp).
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "Misc/App.h"

namespace McpLightingMood {
namespace {
struct FRules {
  TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
  TArray<TSharedPtr<FJsonValue>> Violations;
  int32 Failed = 0;
  void Check(const TCHAR *Rule, bool bChecked, bool bPass, const FString &Detail) {
    const TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
    R->SetBoolField(TEXT("checked"), bChecked);
    R->SetBoolField(TEXT("failed"), bChecked && !bPass);
    R->SetStringField(TEXT("detail"), Detail);
    Rules->SetObjectField(Rule, R);
    if (bChecked && !bPass) {
      ++Failed;
      const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
      V->SetStringField(TEXT("rule"), Rule);
      V->SetStringField(TEXT("detail"), Detail);
      Violations.Add(MakeShared<FJsonValueObject>(V));
    }
  }
};

int32 Index(const ADirectionalLight *L) {
  const UDirectionalLightComponent *C = L ? Cast<UDirectionalLightComponent>(L->GetLightComponent()) : nullptr;
  return C && C->IsUsedAsAtmosphereSunLight() ? C->GetAtmosphereSunLightIndex() : -1;
}

double Up(const ADirectionalLight *L) { return L ? -L->GetActorRotation().Pitch : -90; }
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode, bool bSettle) {
  FRig Rig;
  FindRig(World, false, Rig, OutWhy);
  FMood Mood;
  double Elevation = 0;
  const FString Named = GetJsonStringField(Payload, TEXT("mood"));
  const bool bTagged = ReadMoodTags(Rig, Mood, Elevation);
  if (!Named.IsEmpty() && !FindMood(Named, Mood)) {
    OutWhy = FString::Printf(TEXT("mood `%s` is not one of %s"), *Named, *FString::Join(MoodNames(), TEXT(", ")));
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  if (Named.IsEmpty() && !bTagged) {
    OutWhy = TEXT("the level has no compiled lighting mood: give mood, or run compile_lighting_mood");
    OutCode = TEXT("MOOD_NOT_FOUND");
    return nullptr;
  }
  Elevation = Up(Rig.Sun);
  FSpec Spec;
  FView View;
  if (!ReadView(Payload, Spec, OutWhy) || !ResolveView(Spec, View, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }

  FRules R;
  const UDirectionalLightComponent *SunC = Rig.Sun ? Cast<UDirectionalLightComponent>(Rig.Sun->GetLightComponent()) : nullptr;
  const USkyLightComponent *SkyC = Rig.Sky ? Rig.Sky->GetLightComponent() : nullptr;
  const FPostProcessSettings *Pp = Rig.Post ? &Rig.Post->Settings : nullptr;
  TArray<FString> Missing;
  if (!Rig.Sun || Index(Rig.Sun) != 0) {
    Missing.Add(TEXT("no sun on atmosphere light 0"));
  }
  if (!Rig.Moon || Index(Rig.Moon) != 1) {
    Missing.Add(TEXT("no moon on atmosphere light 1"));
  }
  if (Rig.Extra.Num()) {
    Missing.Add(FString::Printf(TEXT("other atmosphere lights: %s"), *FString::Join(Rig.Extra, TEXT(", "))));
  }
  if (!SkyC || !SkyC->bRealTimeCapture) {
    Missing.Add(TEXT("no real-time captured Sky Light"));
  }
  if (!Pp || !Rig.Post->bUnbound || !Pp->bOverride_AutoExposureMethod || Pp->AutoExposureMethod != AEM_Manual) {
    Missing.Add(TEXT("no unbound volume with manual exposure"));
  }
  R.Check(TEXT("rig"), true, Missing.Num() == 0, Missing.Num() ? FString::Join(Missing, TEXT("; ")) : TEXT("one sun, one moon, a real-time Sky Light, manual exposure"));
  R.Check(TEXT("sun"), Rig.Sun != nullptr, Elevation >= Mood.ElevationLo && Elevation <= Mood.ElevationHi,
          FString::Printf(TEXT("the sun %.1f degrees up; %s holds it to %g to %g"), Elevation, *Mood.Name, Mood.ElevationLo, Mood.ElevationHi));

  const bool bRenders = FApp::CanEverRender() && Rig.Sky && Rig.Post;
  if (bRenders && bSettle) {
    Settle(World); // the sky as the lights stand now
  }
  FFrame F;
  FFrameRead Read;
  F.LogAverage = bRenders ? MeasureLogAverage(World, View, &F.Clipped, &F.Crushed, &Read) : 0;
  const bool bFrame = bRenders && F.LogAverage > 0;
  const bool bMeasured = bFrame && MeasureRatio(World, Rig, View, F);
  const double Stops = bFrame ? FMath::Log2(F.LogAverage / KeyTarget(Mood.Key)) : 0;
  R.Check(TEXT("exposure"), bFrame, FMath::Abs(Stops) <= KeyToleranceStops, FString::Printf(TEXT("the frame sits %+.2f stops from the key %+g"), Stops, Mood.Key));
  const double KeyUp = FMath::Max(Up(Rig.Sun), Rig.Moon && Rig.Moon->GetLightComponent()->Intensity > 0 ? Up(Rig.Moon) : -90);
  const bool bKeyed = bMeasured && KeyUp > 0 && F.LitShare >= 0.02 && Mood.Ratio > 1.05;
  R.Check(TEXT("ratio"), bKeyed, FMath::Abs(F.Ratio / Mood.Ratio - 1) <= 0.25,
          FString::Printf(TEXT("lighting ratio %.2f:1 over %.0f%% of the frame; %s asks %g:1"), F.Ratio, 100 * F.LitShare, *Mood.Name, Mood.Ratio));
  const TArray<FString> ClipsOn = F.Clipped > MaxClippedShare ? DrawnAt(World, View, Read.ClippedAt) : TArray<FString>();
  R.Check(TEXT("clipping"), bFrame, F.Clipped <= MaxClippedShare,
          FString::Printf(TEXT("%.1f%% of the surfaces clipped (a colour channel at its top)%s"), 100 * F.Clipped,
                          *(ClipsOn.Num() ? TEXT("; most on ") + FString::Join(ClipsOn, TEXT(", ")) : FString())));
  const double Crush = Mood.bMidnight ? 0.2 : 0.05;
  R.Check(TEXT("shadows"), bFrame, F.Crushed <= Crush, FString::Printf(TEXT("%.1f%% of the surfaces crushed to black (at most %g%%)"), 100 * F.Crushed, 100 * Crush));
  const double SkyStops = Read.SkyDarkerFifth > 0 ? FMath::Log2(Read.SkyDarkerFifth / KeyTarget(Mood.Key)) : -99;
  const FString DrawnBy = Read.SkyDrawnBy.Num() ? TEXT("; drawn by ") + FString::Join(Read.SkyDrawnBy, TEXT(", ")) : FString();
  R.Check(TEXT("sky"), bFrame && Rig.Sun && Elevation > 0 && Read.SkyShare >= 0.02, SkyStops >= -MaxSkyStopsUnderKey,
          FString::Printf(TEXT("the sky's darker fifth (the sky is %.0f%% of the frame) sits %+.1f stops from the key, at most %g under in daylight%s"),
                          100 * Read.SkyShare, SkyStops, MaxSkyStopsUnderKey, *DrawnBy));
  R.Check(TEXT("warmth"), bKeyed && Mood.bWarm, F.KeyCct < F.FillCct - 500,
          FString::Printf(TEXT("key %.0f K against fill %.0f K"), F.KeyCct, F.FillCct));

  int32 Judged = 0, Changed = 0;
  FString LooksDetail;
  const TSharedPtr<FJsonObject> Looks = JudgeLooks(World, Payload, LookName(Mood), Judged, Changed, LooksDetail);
  R.Check(TEXT("looks"), Judged > 0, Changed == 0, LooksDetail);

  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("verdict"), !bFrame ? TEXT("inconclusive") : R.Failed ? TEXT("fail") : TEXT("pass"));
  Out->SetNumberField(TEXT("failed"), R.Failed);
  Out->SetStringField(TEXT("mood"), Mood.Name);
  Out->SetNumberField(TEXT("sunElevation"), Elevation);
  const TSharedPtr<FJsonObject> M = MakeShared<FJsonObject>();
  M->SetNumberField(TEXT("logAverage"), F.LogAverage);
  M->SetNumberField(TEXT("stopsFromKey"), Stops);
  M->SetNumberField(TEXT("clipped"), F.Clipped);
  M->SetNumberField(TEXT("crushed"), F.Crushed);
  M->SetNumberField(TEXT("skyShare"), Read.SkyShare);
  M->SetNumberField(TEXT("skyStopsFromKey"), Read.SkyDarkerFifth > 0 ? SkyStops : 0);
  M->SetNumberField(TEXT("ratio"), F.Ratio);
  M->SetNumberField(TEXT("litShare"), F.LitShare);
  M->SetNumberField(TEXT("keyCct"), F.KeyCct);
  M->SetNumberField(TEXT("fillCct"), F.FillCct);
  Out->SetObjectField(TEXT("measured"), M);
  const TSharedPtr<FJsonObject> T = MakeShared<FJsonObject>();
  T->SetNumberField(TEXT("exposureKey"), Mood.Key);
  T->SetNumberField(TEXT("lightingRatio"), Mood.Ratio);
  T->SetNumberField(TEXT("elevationLo"), Mood.ElevationLo);
  T->SetNumberField(TEXT("elevationHi"), Mood.ElevationHi);
  T->SetBoolField(TEXT("warm"), Mood.bWarm);
  Out->SetObjectField(TEXT("targets"), T);
  Out->SetObjectField(TEXT("rules"), R.Rules);
  Out->SetArrayField(TEXT("violations"), R.Violations);
  if (Looks) {
    Out->SetObjectField(TEXT("looks"), Looks);
  }
  if (!bFrame) {
    Out->SetStringField(TEXT("why"), bRenders ? TEXT("the view rendered nothing") : TEXT("this editor does not render (-nullrhi), so the frame was not measured"));
  }
  return Out;
}
} // namespace McpLightingMood

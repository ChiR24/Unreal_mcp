// Copyright (c) 2025 EngineWire Contributors
// audit_glass (build_environment): the glass and its caustics held to their own numbers and to the frame (McpGlass.h).
// Writes nothing: the lights it hides to measure are shown again before it answers.
#include "Domains/Glass/McpGlass.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"

namespace McpGlass {
namespace {
struct FRules {
  TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
  TArray<TSharedPtr<FJsonValue>> Violations;
  int32 Failed = 0;
  TArray<FString> Unchecked; // the rules a verdict needs (all but looks) that had nothing to be judged on
  void Check(const TCHAR *Name, bool bChecked, bool bHolds, const FString &Detail) {
    if (!bChecked && FCString::Strcmp(Name, TEXT("looks")) != 0) {
      Unchecked.Add(Name);
    }
    const TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
    R->SetBoolField(TEXT("checked"), bChecked);
    R->SetBoolField(TEXT("failed"), bChecked && !bHolds);
    R->SetStringField(TEXT("detail"), Detail);
    Rules->SetObjectField(Name, R);
    if (bChecked && !bHolds) {
      ++Failed;
      const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
      V->SetStringField(TEXT("rule"), Name);
      V->SetStringField(TEXT("detail"), Detail);
      Violations.Add(MakeShared<FJsonValueObject>(V));
    }
  }
};

TSharedPtr<FJsonValue> Triple(const FVector3d &V) {
  return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)});
}

// Every material slot of the glass a glass instance (of the shared M_Glass), and the glass on lighting channel 0 alone.
void CheckGlass(AActor &Glass, FRules &R) {
  const FString GlassPath = FString(Folder) / TEXT("M_Glass.M_Glass");
  TArray<UStaticMeshComponent *> Meshes;
  Glass.GetComponents(Meshes);
  FString Wrong, Channels;
  for (UStaticMeshComponent *M : Meshes) {
    for (int32 S = 0; S < FMath::Max(1, M->GetNumMaterials()); ++S) {
      const UMaterialInterface *Mi = M->GetMaterial(S);
      const UMaterial *Base = Mi ? Mi->GetMaterial() : nullptr;
      if (!Base || Base->GetPathName() != GlassPath || !Base->bCastDynamicShadowAsMasked) {
        Wrong += FString::Printf(TEXT("%s%s slot %d is %s"), Wrong.IsEmpty() ? TEXT("") : TEXT(", "), *M->GetName(), S, Mi ? *Mi->GetName() : TEXT("empty"));
      }
    }
    const FLightingChannels &C = M->LightingChannels;
    if (!C.bChannel0 || C.bChannel1 || C.bChannel2) {
      Channels += FString::Printf(TEXT("%s%s"), Channels.IsEmpty() ? TEXT("") : TEXT(", "), *M->GetName());
    }
  }
  R.Check(TEXT("material"), true, Wrong.IsEmpty(),
          Wrong.IsEmpty() ? FString::Printf(TEXT("%s is drawn with glass (thin translucent, shadow cast as masked) in every slot"), *Glass.GetActorNameOrLabel()) : Wrong);
  R.Check(TEXT("channels"), true, Channels.IsEmpty(),
          Channels.IsEmpty() ? FString(TEXT("the glass is on lighting channel 0 alone, so the caustic lights (channel 1) neither light nor shadow it, nor does a channel 2 light"))
                             : FString::Printf(TEXT("%s: the glass must be on channel 0 alone (off channels 1 and 2), as compile_glass puts it"), *Channels));
}

// The caustic lights set to the sun as it is now: shown and lighting the world, same direction, intensity the sun's
// channel times the caustic's peak (a peak of zero asks for none).
void CheckAim(const TArray<ADirectionalLight *> &Lights, const FSun &Sun, const FCaustic &C, FRules &R) {
  FString Off;
  for (int32 I = 0; I < 3; ++I) {
    const UDirectionalLightComponent *D = Cast<UDirectionalLightComponent>(Lights[I]->GetLightComponent());
    const double Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector3d(D->GetDirection()) | Sun.Dir, -1.0, 1.0)));
    const double Want = (&Sun.Irradiance.R)[I] * C.Max[I];
    const bool bChannel = !D->LightingChannels.bChannel0 && D->LightingChannels.bChannel1 && !D->LightingChannels.bChannel2;
    const bool bShown = D->IsVisible() && D->bAffectsWorld;
    if (!bShown || Angle > 0.05 || FMath::Abs(D->Intensity - Want) > 0.01 * FMath::Max(Want, 1e-3) || !bChannel || !D->CastShadows) {
      Off += FString::Printf(TEXT("%s%s (%s%.2f deg from the sun, %.0f lux for %.0f, %s)"), Off.IsEmpty() ? TEXT("") : TEXT("; "), *Lights[I]->GetActorNameOrLabel(),
                             bShown ? TEXT("") : TEXT("hidden: it draws none of its channel, "), Angle, D->Intensity, Want,
                             bChannel ? TEXT("channel 1") : TEXT("not on channel 1 alone"));
    }
  }
  R.Check(TEXT("aim"), true, Off.IsEmpty(),
          Off.IsEmpty() ? FString(TEXT("the three caustic lights follow the sun (direction and each channel's peak) on channel 1, shadowed"))
                        : Off + TEXT(": the sun or the glass changed since compile_glass, compile it again"));
}

// What shades the glass off the caustic lights' channel: its shade is in the trace, so on channel 1 it would shadow the
// light through the glass a second time wherever that light lands in its shadow. Judged on the parts that cast the
// shade, not on their actors' others.
void CheckShade(UWorld &World, AActor &Glass, const McpGlassOptics::FBvh &Bvh, const FSun &Sun, FRules &R, const TSharedPtr<FJsonObject> &Out) {
  FString On, All;
  TArray<TSharedPtr<FJsonValue>> List;
  int32 Unresolved = 0;
  for (const FShade &S : ShadeOf(World, Glass, Bvh, Sun, Unresolved)) {
    const FString Name = S.Actor->GetActorNameOrLabel();
    All += FString::Printf(TEXT("%s%s %.0f%%"), All.IsEmpty() ? TEXT("") : TEXT(", "), *Name, 100 * S.Share);
    On += S.bOnCausticChannel ? FString::Printf(TEXT("%s%s"), On.IsEmpty() ? TEXT("") : TEXT(", "), *Name) : FString();
    const TSharedPtr<FJsonObject> E = MakeShared<FJsonObject>();
    E->SetStringField(TEXT("actor"), Name);
    E->SetNumberField(TEXT("share"), S.Share);
    E->SetBoolField(TEXT("onCausticChannel"), S.bOnCausticChannel);
    List.Add(MakeShared<FJsonValueObject>(E));
  }
  Out->SetArrayField(TEXT("shade"), List);
  Out->SetNumberField(TEXT("shadeUnresolved"), Unresolved);
  // A ray the scan could not follow to the sun may pass a part on channel 1: with any such, only a failure is certain.
  const bool bChecked = !On.IsEmpty() || Unresolved == 0;
  const FString Unknown = FString::Printf(TEXT("%d of the scan's rays passed %d surfaces that cast no shadow without reaching the sun: what shades the glass there is unknown"),
                                          Unresolved, MaxPassed);
  R.Check(TEXT("shade"), bChecked, On.IsEmpty(),
          !On.IsEmpty() ? FString::Printf(TEXT("on channel 1 while shading the glass: %s; the caustic lights shadow the light through it a second time there, compile_glass again"), *On)
          : !bChecked   ? Unknown
          : All.IsEmpty()
              ? FString(TEXT("nothing in the level shades the glass"))
              : FString::Printf(TEXT("the glass's silhouette is shaded by %s, off channel 1: the caustic lights do not shadow the light through it a second time"), *All));
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  const FString ActorName = GetJsonStringField(Payload, TEXT("actor"), TEXT(""));
  FBars Bars;
  if (!ReadBars(Payload, Bars, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  AActor *Glass = ActorName.IsEmpty() ? nullptr : FindGlass(World, ActorName, OutWhy, OutCode);
  if (!Glass) {
    OutWhy = ActorName.IsEmpty() ? FString(TEXT("actor names the glass")) : OutWhy;
    OutCode = OutCode == TEXT("ACTOR_AMBIGUOUS") ? OutCode : FString(TEXT("GLASS_NOT_FOUND"));
    return nullptr;
  }
  const FString Name = GlassName(Payload, *Glass);
  TArray<ADirectionalLight *> Lights;
  FString Ambiguous;
  if (!CausticLights(World, Name, false, Lights, Ambiguous)) {
    OutWhy = Ambiguous.IsEmpty() ? FString::Printf(TEXT("%s has no caustic lights: compile_glass first"), *Name) : Ambiguous;
    OutCode = Ambiguous.IsEmpty() ? TEXT("GLASS_NOT_FOUND") : TEXT("ACTOR_AMBIGUOUS");
    return nullptr;
  }
  FSun Sun;
  FCaustic Caustic;
  McpGlassOptics::FTriangles Tris;
  double Volume = 0, Area = 0;
  if (!FindSun(World, Sun, OutWhy) || !ReadCaustic(Lights, Caustic, OutWhy) || !GlassTriangles(*Glass, Tris, Volume, Area, OutWhy)) {
    OutCode = TEXT("GLASS_NOT_FOUND");
    return nullptr;
  }
  McpLightingMood::FSpec ViewSpec;
  McpLightingMood::FView View;
  if (!McpLightingMood::ReadView(Payload, ViewSpec, OutWhy) || !McpLightingMood::ResolveView(ViewSpec, View, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  McpGlassOptics::FBvh Bvh;
  Bvh.Build(Tris);
  const double MinCorrelation = Bars.MinCorrelation, FluxTolerance = Bars.FluxTolerance, MaxShadowLeft = Bars.MaxShadowLeft;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("glass"), Glass->GetActorNameOrLabel());
  Out->SetStringField(TEXT("sun"), Sun.Light->GetActorNameOrLabel());
  Out->SetField(TEXT("sunIrradiance"), Triple(FVector3d(Sun.Irradiance.R, Sun.Irradiance.G, Sun.Irradiance.B)));
  Out->SetField(TEXT("peakShare"), Triple(Caustic.Max));
  Out->SetNumberField(TEXT("gridCm"), Caustic.Size);
  FRules R;
  CheckGlass(*Glass, R);
  CheckAim(Lights, Sun, Caustic, R);
  CheckShade(World, *Glass, Bvh, Sun, R, Out);
  if (!FApp::CanEverRender()) {
    R.Check(TEXT("shadow"), false, true, TEXT("this editor does not render (-nullrhi): nothing drawn to hold the glass to"));
    R.Check(TEXT("caustics"), false, true, TEXT("this editor does not render (-nullrhi): nothing drawn to hold the caustics to"));
  } else {
    FMeasure M;
    if (!Measure(World, View.Location, View.Rotation, float(View.Fov), View.Size, Sun, Caustic, Lights, *Glass, Bvh, M, OutWhy)) {
      OutCode = TEXT("CAPTURE_FAILED");
      return nullptr;
    }
    const TSharedPtr<FJsonObject> F = MakeShared<FJsonObject>();
    F->SetNumberField(TEXT("pixels"), M.Pixels);
    F->SetNumberField(TEXT("sunlitPixels"), M.SunPixels);
    F->SetNumberField(TEXT("footprintPixels"), M.Footprint);
    F->SetNumberField(TEXT("underGlassPixels"), M.UnderGlass);
    F->SetNumberField(TEXT("sunHiddenPixels"), M.Hidden);
    F->SetNumberField(TEXT("offChannelPixels"), M.OffChannel);
    F->SetField(TEXT("k"), Triple(M.K));
    F->SetField(TEXT("rendered"), Triple(M.Rendered));
    F->SetField(TEXT("predicted"), Triple(M.Predicted));
    F->SetNumberField(TEXT("correlation"), M.Correlation);
    F->SetNumberField(TEXT("shadowSamples"), M.ShadowSamples);
    F->SetNumberField(TEXT("unresolvedPixels"), M.Unresolved);
    // The shadow is judged on the pixels behind the glass that the sun lights without it: their median share of it.
    const bool bShadow = M.ShadowSamples >= 16;
    if (bShadow) {
      F->SetNumberField(TEXT("shadowLeft"), M.ShadowLeft);
    }
    Out->SetObjectField(TEXT("frame"), F);
    R.Check(TEXT("shadow"), bShadow, M.ShadowLeft <= MaxShadowLeft,
            !bShadow ? FString::Printf(TEXT("%d pixels in view lie behind the glass where the sun would light them (16 needed)"), M.ShadowSamples)
                     : FString::Printf(TEXT("%.1f%% of the sun still drawn behind the glass (%.0f%% allowed): the light through it comes as caustics only"), 100 * M.ShadowLeft,
                                       100 * MaxShadowLeft));
    TArray<TSharedPtr<FJsonValue>> Ratios;
    FString FluxDetail;
    bool bFlux = true;
    const double Scale = M.Predicted.GetMax();
    for (int32 C = 0; C < 3; ++C) {
      const TCHAR *Channel = C == 0 ? TEXT("R") : C == 1 ? TEXT("G") : TEXT("B");
      if (M.Predicted[C] > 0) {
        const double Ratio = M.Rendered[C] / M.Predicted[C];
        bFlux &= FMath::Abs(Ratio - 1) <= FluxTolerance;
        Ratios.Add(MakeShared<FJsonValueNumber>(Ratio));
        FluxDetail += FString::Printf(TEXT(" %s %.3f"), Channel, Ratio);
      } else {
        // None predicted (the sun has none of the channel, or the glass sends none of it where seen): no ratio exists, and
        // what is drawn must stay within the tolerance of the brightest channel's predicted flux.
        bFlux &= FMath::Abs(M.Rendered[C]) <= FluxTolerance * Scale;
        Ratios.Add(MakeShared<FJsonValueNull>());
        FluxDetail += FString::Printf(TEXT(" %s none predicted (%.3g drawn)"), Channel, M.Rendered[C]);
      }
    }
    F->SetArrayField(TEXT("fluxRatio"), Ratios);
    R.Check(TEXT("caustics"), M.Footprint >= 16, bFlux && M.Correlation >= MinCorrelation,
            M.Footprint < 16 ? FString(TEXT("no caustic falls in view"))
                             : FString::Printf(TEXT("drawn against traced over %d pixels: correlation %.3f (%.2f needed), flux%s of the trace (within %.0f%%)"), M.Footprint,
                                               M.Correlation, MinCorrelation, *FluxDetail, 100 * FluxTolerance));
  }
  int32 Judged = 0, Changed = 0;
  FString LooksDetail;
  const TSharedPtr<FJsonObject> Looks = McpLightingMood::JudgeLooks(World, Payload, LookNameFor(Name), Judged, Changed, LooksDetail);
  R.Check(TEXT("looks"), Judged > 0, Changed == 0, LooksDetail);
  if (Looks) {
    Out->SetObjectField(TEXT("looks"), Looks);
  }
  // A pass needs every rule but looks judged: with none broken and one not measured, the audit cannot tell.
  Out->SetStringField(TEXT("verdict"), R.Failed ? TEXT("fail") : R.Unchecked.Num() ? TEXT("inconclusive") : TEXT("pass"));
  if (!R.Failed && R.Unchecked.Num()) {
    Out->SetArrayField(TEXT("unchecked"), McpHandlerUtils::ToJsonStringArray(R.Unchecked));
  }
  Out->SetNumberField(TEXT("failed"), R.Failed);
  Out->SetObjectField(TEXT("rules"), R.Rules);
  Out->SetArrayField(TEXT("violations"), R.Violations);
  return Out;
}
} // namespace McpGlass

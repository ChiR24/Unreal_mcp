// Copyright (c) 2025 EngineWire Contributors
// audit_glass (build_environment): the glass and its caustics held to their own numbers and to the frame (McpGlass.h).
// Writes nothing: the lights it hides to measure are shown again before it answers.
#include "Domains/Glass/McpGlass.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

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
  void Check(const TCHAR *Name, bool bChecked, bool bHolds, const FString &Detail) {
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

// Every material slot of the glass a glass instance (of M_Glass), and the glass on lighting channel 0 alone.
void CheckGlass(AActor &Glass, FRules &R) {
  TArray<UStaticMeshComponent *> Meshes;
  Glass.GetComponents(Meshes);
  FString Wrong, Channels;
  for (UStaticMeshComponent *M : Meshes) {
    for (int32 S = 0; S < FMath::Max(1, M->GetNumMaterials()); ++S) {
      const UMaterialInterface *Mi = M->GetMaterial(S);
      const UMaterial *Base = Mi ? Mi->GetMaterial() : nullptr;
      if (!Base || Base->GetName() != TEXT("M_Glass") || !Base->bCastDynamicShadowAsMasked) {
        Wrong += FString::Printf(TEXT("%s%s slot %d is %s"), Wrong.IsEmpty() ? TEXT("") : TEXT(", "), *M->GetName(), S, Mi ? *Mi->GetName() : TEXT("empty"));
      }
    }
    const FLightingChannels &C = M->LightingChannels;
    if (!C.bChannel0 || C.bChannel1) {
      Channels += FString::Printf(TEXT("%s%s"), Channels.IsEmpty() ? TEXT("") : TEXT(", "), *M->GetName());
    }
  }
  R.Check(TEXT("material"), true, Wrong.IsEmpty(),
          Wrong.IsEmpty() ? FString::Printf(TEXT("%s is drawn with glass (thin translucent, shadow cast as masked) in every slot"), *Glass.GetActorNameOrLabel()) : Wrong);
  R.Check(TEXT("channels"), true, Channels.IsEmpty(),
          Channels.IsEmpty() ? FString(TEXT("the glass is on lighting channel 0 alone, so the caustic lights (channel 1) neither light nor shadow it"))
                             : FString::Printf(TEXT("%s: the glass must be on channel 0 and off channel 1"), *Channels));
}

// The caustic lights set to the sun as it is now: same direction, intensity the sun's channel times the caustic's peak.
void CheckAim(const TArray<ADirectionalLight *> &Lights, const FSun &Sun, const FCaustic &C, FRules &R) {
  FString Off;
  for (int32 I = 0; I < 3; ++I) {
    const UDirectionalLightComponent *D = Cast<UDirectionalLightComponent>(Lights[I]->GetLightComponent());
    const double Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector3d(D->GetDirection()) | Sun.Dir, -1.0, 1.0)));
    const double Want = (&Sun.Irradiance.R)[I] * C.Max[I];
    const bool bChannel = !D->LightingChannels.bChannel0 && D->LightingChannels.bChannel1 && !D->LightingChannels.bChannel2;
    if (Angle > 0.05 || FMath::Abs(D->Intensity - Want) > 0.01 * FMath::Max(Want, 1e-3) || !bChannel || !D->CastShadows) {
      Off += FString::Printf(TEXT("%s%s (%.2f deg from the sun, %.0f lux for %.0f, %s)"), Off.IsEmpty() ? TEXT("") : TEXT("; "), *Lights[I]->GetActorNameOrLabel(), Angle,
                             D->Intensity, Want, bChannel ? TEXT("channel 1") : TEXT("not on channel 1 alone"));
    }
  }
  R.Check(TEXT("aim"), true, Off.IsEmpty(),
          Off.IsEmpty() ? FString(TEXT("the three caustic lights follow the sun (direction and each channel's peak) on channel 1, shadowed"))
                        : Off + TEXT(": the sun or the glass changed since compile_glass, compile it again"));
}

// What shades the glass off the caustic lights' channel: its shade is in the trace, so on channel 1 it would shadow the
// light through the glass a second time wherever that light lands in its shadow.
void CheckShade(UWorld &World, AActor &Glass, const McpGlassOptics::FBvh &Bvh, const FSun &Sun, FRules &R, const TSharedPtr<FJsonObject> &Out) {
  FString On, All;
  TArray<TSharedPtr<FJsonValue>> List;
  for (const TPair<AActor *, double> &S : ShadeOf(World, Glass, Bvh, Sun)) {
    TArray<UPrimitiveComponent *> Parts;
    S.Key->GetComponents(Parts);
    const bool bOn = Parts.ContainsByPredicate([](const UPrimitiveComponent *P) { return P->LightingChannels.bChannel1; });
    const FString Name = S.Key->GetActorNameOrLabel();
    All += FString::Printf(TEXT("%s%s %.0f%%"), All.IsEmpty() ? TEXT("") : TEXT(", "), *Name, 100 * S.Value);
    On += bOn ? FString::Printf(TEXT("%s%s"), On.IsEmpty() ? TEXT("") : TEXT(", "), *Name) : FString();
    const TSharedPtr<FJsonObject> E = MakeShared<FJsonObject>();
    E->SetStringField(TEXT("actor"), Name);
    E->SetNumberField(TEXT("share"), S.Value);
    E->SetBoolField(TEXT("onCausticChannel"), bOn);
    List.Add(MakeShared<FJsonValueObject>(E));
  }
  Out->SetArrayField(TEXT("shade"), List);
  R.Check(TEXT("shade"), !All.IsEmpty(), On.IsEmpty(),
          All.IsEmpty() ? FString(TEXT("nothing in the level shades the glass"))
          : On.IsEmpty()
              ? FString::Printf(TEXT("the glass's silhouette is shaded by %s, off channel 1: the caustic lights do not shadow the light through it a second time"), *All)
              : FString::Printf(TEXT("on channel 1 while shading the glass: %s; the caustic lights shadow the light through it a second time there, compile_glass again"), *On));
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  const FString ActorName = GetJsonStringField(Payload, TEXT("actor"), TEXT(""));
  const FString Name = GetJsonStringField(Payload, TEXT("name"), ActorName);
  AActor *Glass = ActorName.IsEmpty() ? nullptr : FindGlass(World, ActorName);
  TArray<ADirectionalLight *> Lights;
  if (!Glass || !CausticLights(World, Name, false, Lights)) {
    OutWhy = Glass ? FString::Printf(TEXT("%s has no caustic lights: compile_glass first"), *Name) : FString::Printf(TEXT("no actor '%s' in the level"), *ActorName);
    OutCode = TEXT("GLASS_NOT_FOUND");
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
  const double MinCorrelation = GetJsonNumberField(Payload, TEXT("minCorrelation"), 0.8), FluxTolerance = GetJsonNumberField(Payload, TEXT("fluxTolerance"), 0.25);
  const double MaxShadowLeft = GetJsonNumberField(Payload, TEXT("maxShadowLeft"), 0.1);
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
    F->SetNumberField(TEXT("shadowLeft"), M.ShadowLeft);
    Out->SetObjectField(TEXT("frame"), F);
    R.Check(TEXT("shadow"), M.UnderGlass >= 16, M.ShadowLeft <= MaxShadowLeft,
            M.UnderGlass < 16 ? FString(TEXT("no surface in view lies in the glass's shadow"))
                              : FString::Printf(TEXT("%.1f%% of the sun still drawn behind the glass (%.0f%% allowed): the light through it comes as caustics only"), 100 * M.ShadowLeft,
                                                100 * MaxShadowLeft));
    FVector3d Ratio = FVector3d::ZeroVector;
    bool bFlux = true;
    for (int32 C = 0; C < 3; ++C) {
      Ratio[C] = M.Predicted[C] > 0 ? M.Rendered[C] / M.Predicted[C] : 0;
      bFlux &= FMath::Abs(Ratio[C] - 1) <= FluxTolerance;
    }
    F->SetField(TEXT("fluxRatio"), Triple(Ratio));
    R.Check(TEXT("caustics"), M.Footprint >= 16, bFlux && M.Correlation >= MinCorrelation,
            M.Footprint < 16 ? FString(TEXT("no caustic falls in view"))
                             : FString::Printf(TEXT("drawn against traced over %d pixels: correlation %.3f (%.2f needed), flux R %.3f G %.3f B %.3f of the trace (within %.0f%%)"),
                                               M.Footprint, M.Correlation, MinCorrelation, Ratio.X, Ratio.Y, Ratio.Z, 100 * FluxTolerance));
  }
  int32 Judged = 0, Changed = 0;
  FString LooksDetail;
  const TSharedPtr<FJsonObject> Looks = McpLightingMood::JudgeLooks(World, Payload, LookNameFor(Name), Judged, Changed, LooksDetail);
  R.Check(TEXT("looks"), Judged > 0, Changed == 0, LooksDetail);
  if (Looks) {
    Out->SetObjectField(TEXT("looks"), Looks);
  }
  Out->SetStringField(TEXT("verdict"), R.Failed ? TEXT("fail") : TEXT("pass"));
  Out->SetNumberField(TEXT("failed"), R.Failed);
  Out->SetObjectField(TEXT("rules"), R.Rules);
  Out->SetArrayField(TEXT("violations"), R.Violations);
  return Out;
}
} // namespace McpGlass

// Copyright (c) 2025 EngineWire Contributors
// audit_toon_look (build_environment): the look drawn from the view and held to its own numbers and to ground truth
// (McpToonLook.h, McpToonLookTruth.cpp). Writes nothing: what it switches to measure (the look's weight, its outline,
// the probe, the stencils) is put back before it answers.
#include "Domains/Toon/McpToonLookTruth.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/PostProcessVolume.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "UObject/Package.h"

namespace McpToonLook {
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

TSharedPtr<FJsonObject> Numbers(const FParams &P) {
  const TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
  TArray<TSharedPtr<FJsonValue>> T, L;
  for (const double V : P.Bands.Thresholds) {
    T.Add(MakeShared<FJsonValueNumber>(V));
  }
  for (const double V : P.Bands.Levels) {
    L.Add(MakeShared<FJsonValueNumber>(V));
  }
  O->SetNumberField(TEXT("bands"), P.Bands.Levels.Num());
  O->SetArrayField(TEXT("thresholds"), T);
  O->SetArrayField(TEXT("levels"), L);
  O->SetNumberField(TEXT("softness"), P.Softness);
  O->SetNumberField(TEXT("outlineWidth"), P.bOutline ? P.Width : 0);
  O->SetNumberField(TEXT("depthThreshold"), P.DepthThreshold);
  O->SetNumberField(TEXT("normalThreshold"), P.NormalThreshold);
  return O;
}
} // namespace

FString LookNameFor(const FString &Name) { return TEXT("Toon_") + Name; }

namespace {
void SwapBlendable(APostProcessVolume &Volume, UObject *From, UObject *To) {
  for (FWeightedBlendable &B : Volume.Settings.WeightedBlendables.Array) {
    if (B.Object == From) {
      B.Object = To;
    }
  }
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode, TArray<FString> *OutOutside) {
  bool bMade = false;
  APostProcessVolume *Volume = FindVolume(World, false, bMade);
  UMaterialInstanceConstant *Instance = Volume ? InstanceOn(*Volume) : nullptr;
  FParams P;
  if (!Instance || !ReadParams(*Instance, P)) {
    OutWhy = TEXT("No toon look on a post-process volume in this level: compile_toon_look first.");
    OutCode = TEXT("TOON_LOOK_NOT_FOUND");
    return nullptr;
  }
  FSpec Spec;
  FView View;
  FAuditLimits Limits;
  if (!ReadSpec(Payload, Spec, OutWhy) || !ResolveView(Spec, View, OutWhy) || !ReadAuditLimits(Payload, Limits, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  // What the audit reads and switches (the look's volume and instance, the materials it is measured with, the actors
  // stamped with stencils) inside the caller's paths, or nothing is drawn.
  const FString Name = Instance->GetName().Replace(TEXT("MI_Toon_"), TEXT(""));
  TArray<FString> Packages = LookPackages(Name);
  Packages.Last() = Instance->GetOutermost()->GetName();
  const TArray<FString> Outside = OutsideCaller(World, Volume, Packages, View);
  if (!Outside.IsEmpty()) {
    OutWhy = FString::Printf(TEXT("Auditing the toon look would read or switch %d level(s), actor(s) or asset(s) outside your allowed paths (outside[] names them)."),
                             Outside.Num());
    OutCode = TEXT("PATH_NOT_PERMITTED");
    if (OutOutside) {
      *OutOutside = Outside;
    }
    return nullptr;
  }
  const double MinShare = Limits.MinShare, MaxFollow = Limits.MaxFollow, MinRecall = Limits.MinRecall, MinPrecision = Limits.MinPrecision;
  const double Crease = Spec.CreaseDegrees;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("instance"), Instance->GetPathName());
  Out->SetStringField(TEXT("volume"), Volume->GetActorNameOrLabel());
  Out->SetObjectField(TEXT("look"), Numbers(P));
  FRules R;
  FString MatWhy;
  float Weight = 0;
  for (const FWeightedBlendable &B : Volume->Settings.WeightedBlendables.Array) {
    Weight = B.Object == Instance ? B.Weight : Weight;
  }
  // Read as installed: the look and the probe it is measured with, each this build's, never rebuilt here.
  const bool bCompiled = InstalledMaterial(false, MatWhy) && InstalledMaterial(true, MatWhy);
  const bool bDrawn = Volume->bUnbound && Volume->bEnabled && Volume->BlendWeight > 0 && Weight > 0;
  R.Check(TEXT("material"), true, bCompiled && bDrawn,
          !bCompiled ? MatWhy
                     : FString::Printf(TEXT("%s on %s: volume %s, %s, blend weight %.2f, look weight %.2f"), *Instance->GetName(), *Volume->GetActorNameOrLabel(),
                                       Volume->bUnbound ? TEXT("unbound") : TEXT("bounded (the look draws only inside it)"), Volume->bEnabled ? TEXT("enabled") : TEXT("disabled"),
                                       Volume->BlendWeight, Weight));
  // A look drawn by a material another build made would prove nothing of this one: it fails on its material undrawn.
  if (!FApp::CanEverRender() || !bCompiled) {
    Out->SetStringField(TEXT("verdict"), bCompiled ? TEXT("inconclusive") : TEXT("fail"));
    Out->SetStringField(TEXT("why"), bCompiled ? FString(TEXT("this editor does not render (-nullrhi): the look was not drawn")) : MatWhy + TEXT("; the look was not drawn"));
    Out->SetObjectField(TEXT("rules"), R.Rules);
    Out->SetNumberField(TEXT("failed"), R.Failed);
    Out->SetArrayField(TEXT("violations"), R.Violations);
    return Out;
  }
  // Two cameras: Eye draws the frame as seen (lens effects on) for the exposure; Exact draws without bloom, flares,
  // grain, vignette or local exposure, for what is read as the look's own paint: the probe, the bands' flatness and the
  // outline. The probe and the frames judged against it share Exact's history, so the light each pixel is read as
  // receiving is the light the look was drawn with (a camera of its own builds Lumen's history a little differently).
  const TUniquePtr<McpLook::FFrameCamera> Eye = Camera(World, View, false), Exact = Camera(World, View, true);
  FProbe Probe;
  if (!McpToonLook::Probe(World, *Volume, View, P, true, Probe, OutWhy, Exact.Get())) {
    OutCode = TEXT("CAPTURE_FAILED");
    return nullptr;
  }
  const TArray<FLinearColor> Final = Eye->Draw(SCS_FinalColorLDR, 4), Paint = Exact->Draw(SCS_FinalColorLDR, 2);
  SetLookWeight(*Volume, Instance, 0.f);
  const TArray<FLinearColor> Plain = Eye->Draw(SCS_FinalColorLDR, 4), Unpainted = Exact->Draw(SCS_FinalColorLDR, 2);
  SetLookWeight(*Volume, Instance, Weight); // back as it was, before anything else is drawn or refused
  // The outline painted black, then white, on a dynamic instance of the look put in its place for these two frames (the
  // kept instance is not touched), then the look put back.
  UMaterialInstanceDynamic *Ink = UMaterialInstanceDynamic::Create(Instance, GetTransientPackage());
  SwapBlendable(*Volume, Instance, Ink);
  const auto PaintInk = [Ink](float V) {
    for (const TCHAR *C : {TEXT("InkR"), TEXT("InkG"), TEXT("InkB")}) {
      Ink->SetScalarParameterValue(C, V);
    }
  };
  PaintInk(0.f);
  const TArray<FLinearColor> Dark = Exact->Draw(SCS_FinalColorLDR, 2);
  PaintInk(8.f);
  const TArray<FLinearColor> Light = Exact->Draw(SCS_FinalColorLDR, 2);
  SwapBlendable(*Volume, Ink, Instance);
  const TArray<FLinearColor> Base = Exact->Draw(SCS_BaseColor), Depth = Exact->Draw(SCS_SceneDepth), Normal = Exact->Draw(SCS_Normal);
  const int32 N = View.Size.X * View.Size.Y;
  if (Final.Num() != N || Paint.Num() != N || Dark.Num() != N || Light.Num() != N || Plain.Num() != N || Unpainted.Num() != N || Base.Num() != N ||
      Depth.Num() != N || Normal.Num() != N) {
    OutWhy = TEXT("a frame could not be drawn: ") + (Exact->NotDrawnWhy().IsEmpty() ? Eye->NotDrawnWhy() : Exact->NotDrawnWhy());
    OutCode = TEXT("CAPTURE_FAILED");
    return nullptr;
  }
  const TArray<bool> DrawnMask = Drawn(Dark, Light);
  const TArray<FBandScore> Bands = ScoreBands(Probe, P, Paint, Base, DrawnMask);
  const TArray<FBandScore> Unlooked = ScoreBands(Probe, P, Unpainted, Base, DrawnMask);
  TArray<TSharedPtr<FJsonValue>> BandRows;
  FString Thin, Fails;
  int32 Measured = 0;
  for (int32 B = 0; B < Bands.Num(); ++B) {
    // How much of the light's variation the band still passes: its slope with the look over its slope without. A band the
    // frame hardly follows even without the look (a tenth of a stop per stop) gives nothing to flatten and is not judged.
    const bool bJudged = Bands[B].bMeasured && Unlooked[B].bMeasured && Unlooked[B].Slope > 0.1;
    const double Follows = bJudged ? Bands[B].Slope / Unlooked[B].Slope : 0;
    Measured += bJudged;
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("share"), Bands[B].Share);
    Row->SetNumberField(TEXT("level"), P.Bands.Levels[B]);
    Row->SetNumberField(TEXT("follows"), Follows);
    Row->SetNumberField(TEXT("slope"), Bands[B].Slope);
    Row->SetNumberField(TEXT("slopeWithoutLook"), Unlooked[B].Slope);
    Row->SetBoolField(TEXT("measured"), bJudged);
    BandRows.Add(MakeShared<FJsonValueObject>(Row));
    if (Bands[B].Share < MinShare) {
      Thin += FString::Printf(TEXT("%sband %d holds %.1f%%"), Thin.IsEmpty() ? TEXT("") : TEXT(", "), B, 100 * Bands[B].Share);
    }
    if (bJudged && FMath::Abs(Follows) > MaxFollow) { // darkening as the light rises is no flatter than brightening
      Fails += FString::Printf(TEXT("%sband %d still follows the light (%.2f stop per stop, %.2f without the look)"), Fails.IsEmpty() ? TEXT("") : TEXT(", "), B,
                               Bands[B].Slope, Unlooked[B].Slope);
    }
  }
  Out->SetArrayField(TEXT("bands"), BandRows);
  Out->SetNumberField(TEXT("sNoise"), Probe.SNoise);
  R.Check(TEXT("bands"), true, Thin.IsEmpty(), Thin.IsEmpty() ? FString::Printf(TEXT("all %d bands hold at least %.1f%% of the lit surface"), Bands.Num(), 100 * MinShare) : Thin);
  // A frame the tone curve clips or crushes everywhere shows no band flat or otherwise: that is no proof of flatness.
  if (Measured == 0) {
    Fails = TEXT("no band could be measured: the frame is clipped or crushed where the bands lie, or follows no light there even without the look");
  }
  R.Check(TEXT("flatness"), true, Fails.IsEmpty(), Fails.IsEmpty() ? FString::Printf(TEXT("inside every band the frame passes at most %.0f%% of the light's variation"), 100 * MaxFollow) : Fails);
  // Exposure is the light's: the ink of the outline (a few per cent of the frame near black, which a log-average weighs
  // heavily) is left out of both frames.
  // A log-average over no pixel (the outline covering the frame) is 0: no measurement, so the rule is not judged.
  const double With = LogAverage(Final, DrawnMask), Without = LogAverage(Plain, DrawnMask);
  const bool bExposed = With > 0 && Without > 0;
  const double Stops = bExposed ? FMath::Log2(With / Without) : 0;
  if (bExposed) {
    Out->SetNumberField(TEXT("exposureStops"), Stops);
  }
  R.Check(TEXT("exposure"), bExposed, FMath::Abs(Stops) <= 0.25,
          bExposed ? FString::Printf(TEXT("the look moves the frame's log-average %+.2f stops (a quarter allowed)"), Stops)
                   : FString(TEXT("no pixel of the frame is left to measure once the outline is left out")));
  if (Probe.StencilActors > MaxStencils * MaxStencils) {
    // Two stencil passes tell 255 * 255 actors apart: past that some share one, and the true contours between them,
    // which every part of the rule is held to, are unknown.
    R.Check(TEXT("outlines"), false, true,
            FString::Printf(TEXT("%d actors in view, more than the stencils tell apart (%d): the true contours are unknown (not judged)"), Probe.StencilActors,
                            MaxStencils * MaxStencils));
  } else if (P.bOutline && P.Width > 0) {
    const FOutlineScore O = ScoreOutline(Contours(Probe, Depth, Normal, Crease), DrawnMask, View.Size, P.Width);
    const TSharedPtr<FJsonObject> Ob = MakeShared<FJsonObject>();
    Ob->SetNumberField(TEXT("silhouettePixels"), O.Silhouettes);
    Ob->SetNumberField(TEXT("drawnPixels"), O.Drawn);
    Ob->SetNumberField(TEXT("recall"), O.Recall);
    Ob->SetNumberField(TEXT("precision"), O.Precision);
    Ob->SetNumberField(TEXT("width"), O.Width);
    Out->SetObjectField(TEXT("outline"), Ob);
    // Each part judged on its own samples: recall on the true silhouettes, precision on the outline drawn, width on the
    // contours it covers (a close view of one folded mesh has folds and an outline but no silhouette).
    const bool bRecall = O.Silhouettes > 0, bPrecision = O.Drawn > 0, bWide = O.Covered > 0;
    const bool bWidth = FMath::Abs(O.Width - P.Width) <= FMath::Max(1.0, 0.5 * P.Width);
    R.Check(TEXT("outlines"), bRecall || bPrecision || bWide, (!bRecall || O.Recall >= MinRecall) && (!bPrecision || O.Precision >= MinPrecision) && (!bWide || bWidth),
            FString::Printf(TEXT("%s, %s, %s"),
                            bRecall ? *FString::Printf(TEXT("%.0f%% of the true silhouettes outlined (%.0f%% needed)"), 100 * O.Recall, 100 * MinRecall)
                                    : TEXT("no true silhouette in view (recall not judged)"),
                            bPrecision ? *FString::Printf(TEXT("%.0f%% of the outline on a true contour (%.0f%% needed)"), 100 * O.Precision, 100 * MinPrecision)
                                       : TEXT("no outline drawn (precision not judged)"),
                            bWide ? *FString::Printf(TEXT("%.1f px wide (%.1f asked)"), O.Width, P.Width) : TEXT("no contour outlined (width not judged)")));
  } else {
    R.Check(TEXT("outlines"), false, true, TEXT("the look draws no outline"));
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
} // namespace McpToonLook

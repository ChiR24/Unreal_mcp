// Copyright (c) 2025 EngineWire Contributors
// The toon look's probe (McpToonLook.h): the probe material, given the look's own numbers, drawn in the look's place
// through a steady capture of the final colour into a float target, so what comes back is what the look's shader reads
// for each pixel. For the audit's ground truth each actor that may show in the view is drawn into custom depth with a
// stencil of its own, with r.CustomDepth at "enabled with stencil" for that capture; both are put back after. A stencil
// holds 1-255: with more actors in view a second pass draws each actor's second digit, so the pair tells them apart.
#include "Domains/Toon/McpToonLook.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace McpToonLook {
namespace {
struct FStencilWas {
  UPrimitiveComponent *Component;
  bool bRender;
  int32 Value;
  ERendererStencilMask Mask;
};

bool IsDrawn(const UPrimitiveComponent *P) { return P && P->IsRegistered() && P->IsVisible() && !P->bHiddenInGame; }

// Each actor's stencil digit (1-255) on every primitive of it that draws: digit 0 tells up to 255 actors apart, digit 1
// (with 0) up to 255 * 255. OutWas, when given, takes each primitive's own custom depth as it was.
void Stamp(UWorld &World, const TArray<AActor *> &Actors, int32 Digit, TArray<FStencilWas> *OutWas) {
  for (int32 I = 0; I < Actors.Num(); ++I) {
    const int32 Value = (Digit == 0 ? I : I / MaxStencils) % MaxStencils + 1;
    TArray<UPrimitiveComponent *> Prims;
    Actors[I]->GetComponents(Prims);
    for (UPrimitiveComponent *P : Prims) {
      if (!IsDrawn(P)) {
        continue;
      }
      if (OutWas) {
        OutWas->Add({P, P->bRenderCustomDepth != 0, P->CustomDepthStencilValue, P->CustomDepthStencilWriteMask});
      }
      P->SetRenderCustomDepth(true);
      P->SetCustomDepthStencilValue(Value);
      P->SetCustomDepthStencilWriteMask(ERendererStencilMask::ERSM_Default); // a narrower mask would write part of the digit
    }
  }
  World.SendAllEndOfFrameUpdates();
}

void Restore(UWorld &World, const TArray<FStencilWas> &Was) {
  for (const FStencilWas &W : Was) {
    if (IsValid(W.Component)) {
      W.Component->SetCustomDepthStencilValue(W.Value);
      W.Component->SetCustomDepthStencilWriteMask(W.Mask);
      W.Component->SetRenderCustomDepth(W.bRender);
    }
  }
  World.SendAllEndOfFrameUpdates();
}

void CopyParams(UMaterialInstanceDynamic &Probe, const FParams &P) {
  // The probe reads the parameters by the look's names: write them into a throwaway look instance's layout.
  const auto Set = [&](const TCHAR *Name, double V) { Probe.SetScalarParameterValue(FName(Name), float(V)); };
  const int32 Bands = P.Bands.Levels.Num();
  Set(TEXT("Bands"), Bands);
  Set(TEXT("Softness"), P.Softness);
  Set(TEXT("Width"), P.Width);
  Set(TEXT("DepthT"), P.DepthThreshold);
  Set(TEXT("NormalT"), P.NormalThreshold);
  Set(TEXT("Outline"), P.bOutline && P.Width > 0 ? 1 : 0);
  Set(TEXT("DepthEdges"), P.DepthThreshold < 1e9 ? 1 : 0);
  Set(TEXT("NormalEdges"), P.NormalThreshold < 1e9 ? 1 : 0);
  for (int32 I = 0; I < MaxBands - 1; ++I) {
    Set(*FString::Printf(TEXT("T%d"), I), P.Bands.Thresholds.IsValidIndex(I) ? P.Bands.Thresholds[I] : 1e9);
  }
  for (int32 I = 0; I < MaxBands; ++I) {
    Set(*FString::Printf(TEXT("L%d"), I), P.Bands.Levels.IsValidIndex(I) ? P.Bands.Levels[I] : 0);
  }
}
} // namespace

bool InView(const FView &View, const FBoxSphereBounds &Bounds) {
  // The sphere's centre in view space (X ahead, Y right, Z up), against each side plane through the eye: at slope Tan,
  // its distance outside is (|Y| - X Tan) / sqrt(1 + Tan^2).
  const FRotationMatrix Turn(View.Rotation);
  const FVector D = Bounds.Origin - View.Location;
  const double X = D | Turn.GetScaledAxis(EAxis::X), Y = D | Turn.GetScaledAxis(EAxis::Y), Z = D | Turn.GetScaledAxis(EAxis::Z);
  const double R = Bounds.SphereRadius;
  const double TanH = FMath::Tan(FMath::DegreesToRadians(View.Fov * 0.5)), TanV = TanH * View.Size.Y / FMath::Max(1, View.Size.X);
  return X > -R && FMath::Abs(Y) - X * TanH <= R * FMath::Sqrt(1 + TanH * TanH) && FMath::Abs(Z) - X * TanV <= R * FMath::Sqrt(1 + TanV * TanV);
}

TArray<AActor *> StencilActors(UWorld &World, const FView &View) {
  TArray<AActor *> Out;
  for (TActorIterator<AActor> It(&World); It; ++It) {
    TArray<UPrimitiveComponent *> Prims;
    It->GetComponents(Prims);
    if (Prims.ContainsByPredicate([&View](const UPrimitiveComponent *P) { return IsDrawn(P) && InView(View, P->Bounds); })) {
      Out.Add(*It);
    }
  }
  return Out;
}

TUniquePtr<McpLook::FFrameCamera> Camera(UWorld &World, const FView &View, bool bExact) {
  McpLook::FCameraOptions Options;
  Options.bTemporal = false;
  Options.bLensEffects = !bExact;
  return MakeUnique<McpLook::FFrameCamera>(World, View.Location, View.Rotation, float(View.Fov), View.Size, Options);
}

bool Probe(UWorld &World, APostProcessVolume &Volume, const FView &View, const FParams &Params, bool bStencil, FProbe &Out, FString &OutWhy,
           McpLook::FFrameCamera *Eye) {
  UMaterial *Material = InstalledMaterial(true, OutWhy); // compile_toon_look brought it up to date before probing
  if (!Material) {
    return false;
  }
  UMaterialInstanceDynamic *Mid = UMaterialInstanceDynamic::Create(Material, GetTransientPackage());
  CopyParams(*Mid, Params);
  // The look off while probing (the probe must read the frame the look would be drawn over), the probe on.
  const FWeightedBlendables Was = Volume.Settings.WeightedBlendables;
  const bool bWasUnbound = Volume.bUnbound, bWasEnabled = Volume.bEnabled;
  const float WasWeight = Volume.BlendWeight;
  for (FWeightedBlendable &B : Volume.Settings.WeightedBlendables.Array) {
    B.Weight = 0;
  }
  Volume.Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.f, Mid));
  Volume.bUnbound = true;
  Volume.bEnabled = true; // a disabled volume blends nothing in, and the frame read would be the scene's own colour
  Volume.BlendWeight = 1.f;
  const int32 N = View.Size.X * View.Size.Y;
  Mid->SetScalarParameterValue(TEXT("Channel"), 0.f);
  // One camera for both frames, so the second draws over the first's history (Lumen, eye adaptation) as a camera would.
  const TUniquePtr<McpLook::FFrameCamera> Own = Eye ? nullptr : Camera(World, View, false);
  Eye = Eye ? Eye : Own.Get();
  // Enough frames for Lumen's history to settle, so the light read is the light the look's frames are drawn with.
  const TArray<FLinearColor> First = Eye->Draw(SCS_FinalColorHDR, 8);
  const TArray<FLinearColor> Again = Eye->Draw(SCS_FinalColorHDR, 1); // the next frame: how far s moves by noise alone
  Mid->SetScalarParameterValue(TEXT("Channel"), 1.f);
  IConsoleVariable *Custom = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth"));
  const int32 CustomWas = Custom ? Custom->GetInt() : 1;
  const EConsoleVariableFlags By = Custom ? EConsoleVariableFlags(Custom->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;
  TArray<FStencilWas> Stamped;
  const TArray<AActor *> Actors = bStencil ? StencilActors(World, View) : TArray<AActor *>();
  if (bStencil) {
    if (Custom) {
      Custom->Set(3, By); // enabled with stencil
    }
    Stamp(World, Actors, 0, &Stamped);
  }
  const TArray<FLinearColor> Second = Eye->Draw(SCS_FinalColorHDR, 2);
  // The second digit, drawn only when one digit cannot tell the actors in view apart.
  const bool bHigh = Actors.Num() > MaxStencils;
  if (bHigh) {
    Stamp(World, Actors, 1, nullptr);
  }
  const TArray<FLinearColor> High = bHigh ? Eye->Draw(SCS_FinalColorHDR, 2) : TArray<FLinearColor>();
  Mid->SetScalarParameterValue(TEXT("Channel"), 2.f);
  const TArray<FLinearColor> Third = Eye->Draw(SCS_FinalColorHDR, 2);
  if (bStencil) {
    Restore(World, Stamped);
    if (Custom) {
      Custom->Set(CustomWas, By);
    }
  }
  Volume.Settings.WeightedBlendables = Was;
  Volume.bUnbound = bWasUnbound;
  Volume.bEnabled = bWasEnabled;
  Volume.BlendWeight = WasWeight;
  if (First.Num() != N || Again.Num() != N || Second.Num() != N || Third.Num() != N || (bHigh && High.Num() != N)) {
    OutWhy = TEXT("the probe frame could not be drawn: ") + Eye->NotDrawnWhy();
    return false;
  }
  Out.Size = View.Size;
  Out.StencilActors = Actors.Num();
  Out.S.SetNumUninitialized(N);
  Out.DepthTerm.SetNumUninitialized(N);
  Out.NormalTerm.SetNumUninitialized(N);
  Out.Band.SetNumUninitialized(N);
  Out.Stencil.SetNumUninitialized(N);
  Out.Surface.SetNumUninitialized(N);
  Out.Hue.SetNumUninitialized(N);
  int32 Surfaces = 0;
  for (int32 I = 0; I < N; ++I) {
    Out.S[I] = First[I].R; // written raw: a float frame keeps it to 2^-6 stop at the light of a sunny day
    Out.Band[I] = FMath::RoundToInt(First[I].G * 8.f);
    Out.DepthTerm[I] = First[I].B;
    Out.NormalTerm[I] = Second[I].R;
    Out.Stencil[I] = FMath::RoundToInt(Second[I].G * 255.f) + (bHigh ? 256 * FMath::RoundToInt(High[I].G * 255.f) : 0);
    Out.Surface[I] = Second[I].B > 0.5f;
    Out.Hue[I] = FLinearColor(Third[I].R, Third[I].G, Third[I].B);
    Surfaces += Out.Surface[I];
  }
  // The noise of s: the median absolute difference between two frames, scaled to a standard deviation (1.4826 for a
  // normal) and split between them (sqrt 2).
  TArray<float> Diffs;
  for (int32 I = 0; I < N; ++I) {
    if (Out.Surface[I] && FMath::IsFinite(First[I].R) && FMath::IsFinite(Again[I].R)) {
      Diffs.Add(FMath::Abs(First[I].R - Again[I].R));
    }
  }
  if (Diffs.Num()) {
    Diffs.Sort();
    Out.SNoise = 1.4826 * Diffs[Diffs.Num() / 2] / 1.41421356;
  }
  if (Surfaces == 0) {
    OutWhy = TEXT("no surface in view: the view shows only sky");
    return false;
  }
  return true;
}
} // namespace McpToonLook

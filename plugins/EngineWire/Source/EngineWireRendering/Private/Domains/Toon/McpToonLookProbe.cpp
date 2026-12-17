// Copyright (c) 2025 EngineWire Contributors
// The toon look's probe (McpToonLook.h): the probe material, given the look's own numbers, drawn in the look's place
// through a steady capture of the final colour into a float target, so what comes back is what the look's shader reads
// for each pixel. For the audit's ground truth each primitive in view is drawn into custom depth with a stencil of its
// own (1-255, by actor), with r.CustomDepth at "enabled with stencil" for that capture; both are put back after.
#include "Domains/Toon/McpToonLook.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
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

// Whether drawing the level would read a visible primitive in a level the active caller may not touch. The probe is a
// whole-frame measurement: there is no lossless way to count another team's geometry out of the light reaching a pixel.
bool VisibleOutsideCaller(UWorld &World) {
  for (TActorIterator<AActor> It(&World); It; ++It) {
    if (McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      continue;
    }
    TArray<UPrimitiveComponent *> Prims;
    It->GetComponents(Prims);
    for (UPrimitiveComponent *P : Prims) {
      if (P && P->IsRegistered() && P->IsVisible() && !P->bHiddenInGame) {
        return true;
      }
    }
  }
  return false;
}

// Each actor whose primitives draw gets its own stencil (1..255, wrapping), every primitive of it drawn to custom depth.
TArray<FStencilWas> StampStencils(UWorld &World) {
  TArray<FStencilWas> Was;
  int32 Next = 0;
  for (TActorIterator<AActor> It(&World); It; ++It) {
    TArray<UPrimitiveComponent *> Prims;
    It->GetComponents(Prims);
    bool bAny = false;
    for (UPrimitiveComponent *P : Prims) {
      if (!P || !P->IsRegistered() || !P->IsVisible() || P->bHiddenInGame) {
        continue;
      }
      if (!bAny) {
        Next = Next % 255 + 1;
        bAny = true;
      }
      Was.Add({P, P->bRenderCustomDepth != 0, P->CustomDepthStencilValue, P->CustomDepthStencilWriteMask});
      P->SetRenderCustomDepth(true);
      P->SetCustomDepthStencilValue(Next);
      P->SetCustomDepthStencilWriteMask(ERendererStencilMask::ERSM_Default);
    }
  }
  World.SendAllEndOfFrameUpdates();
  return Was;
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

TUniquePtr<McpLook::FFrameCamera> Camera(UWorld &World, const FView &View, bool bExact) {
  McpLook::FCameraOptions Options;
  Options.bTemporal = false;
  Options.bLensEffects = !bExact;
  return MakeUnique<McpLook::FFrameCamera>(World, View.Location, View.Rotation, float(View.Fov), View.Size, Options);
}

bool Probe(UWorld &World, APostProcessVolume &Volume, const FView &View, const FParams &Params, bool bStencil, FProbe &Out, FString &OutWhy,
           McpLook::FFrameCamera *Eye, FString *OutCode) {
  if (VisibleOutsideCaller(World)) {
    OutWhy = TEXT("the level holds visible geometry outside your allowed paths, and a whole-frame look cannot be measured without reading it");
    if (OutCode) {
      *OutCode = TEXT("PATH_NOT_PERMITTED");
    }
    return false;
  }
  UMaterial *Material = InstalledMaterial(true, OutWhy); // compile_toon_look brought it up to date before probing
  if (!Material) {
    return false;
  }
  UMaterialInstanceDynamic *Mid = UMaterialInstanceDynamic::Create(Material, GetTransientPackage());
  CopyParams(*Mid, Params);
  // The look off while probing (the probe must read the frame the look would be drawn over), the probe on.
  const FWeightedBlendables Was = Volume.Settings.WeightedBlendables;
  const bool bWasUnbound = Volume.bUnbound;
  const float WasWeight = Volume.BlendWeight;
  for (FWeightedBlendable &B : Volume.Settings.WeightedBlendables.Array) {
    B.Weight = 0;
  }
  Volume.Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.f, Mid));
  Volume.bUnbound = true;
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
  if (bStencil) {
    if (Custom) {
      Custom->Set(3, By); // enabled with stencil
    }
    Stamped = StampStencils(World);
  }
  const TArray<FLinearColor> Second = Eye->Draw(SCS_FinalColorHDR, 2);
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
  Volume.BlendWeight = WasWeight;
  if (First.Num() != N || Again.Num() != N || Second.Num() != N || Third.Num() != N) {
    OutWhy = TEXT("the probe frame could not be drawn: ") + Eye->NotDrawnWhy();
    return false;
  }
  Out.Size = View.Size;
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
    Out.Stencil[I] = FMath::RoundToInt(Second[I].G * 255.f);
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

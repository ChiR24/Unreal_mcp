// Copyright (c) 2025 EngineWire Contributors
// The toon look's request, view and audit thresholds, what of the level and the look's assets a caller may change, the
// numbers solved from its probe beyond the bands (the depth threshold, each band's light colour) and the instance a look
// is kept as (McpToonLook.h).
#include "Domains/Toon/McpToonLook.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Level.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "UObject/Package.h"

namespace McpToonLook {
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  McpLightingMood::FSpec View;
  if (!McpLightingMood::ReadView(Payload, View, OutWhy)) {
    return false;
  }
  Out.bView = View.bView;
  Out.ViewLocation = View.ViewLocation;
  Out.ViewRotation = View.ViewRotation;
  Out.Fov = View.Fov;
  Out.Bands = GetJsonIntField(Payload, TEXT("bands"), 3);
  Out.Softness = GetJsonNumberField(Payload, TEXT("softness"), 0.08);
  Out.OutlineWidth = GetJsonNumberField(Payload, TEXT("outlineWidth"), 2);
  Out.DepthThreshold = GetJsonNumberField(Payload, TEXT("depthThreshold"), -1);
  Out.NormalThreshold = GetJsonNumberField(Payload, TEXT("normalThreshold"), -1);
  Out.CreaseDegrees = GetJsonNumberField(Payload, TEXT("creaseDegrees"), 40);
  Out.bDepthEdges = GetJsonBoolField(Payload, TEXT("depthEdges"), true);
  Out.bNormalEdges = GetJsonBoolField(Payload, TEXT("normalEdges"), true);
  Out.Name = GetJsonStringField(Payload, TEXT("name"), TEXT("Toon"));
  const TArray<TSharedPtr<FJsonValue>> *Colour = nullptr;
  if (Payload->TryGetArrayField(TEXT("outlineColor"), Colour) && Colour) {
    if (Colour->Num() != 3) {
      OutWhy = TEXT("outlineColor is [r, g, b], linear, in the frame's exposed units (0.18 is middle grey)");
      return false;
    }
    Out.OutlineColor = FLinearColor(float((*Colour)[0]->AsNumber()), float((*Colour)[1]->AsNumber()), float((*Colour)[2]->AsNumber()));
  }
  if (Out.Bands < 1 || Out.Bands > MaxBands || Out.Softness < 0 || Out.Softness > 1 || Out.OutlineWidth < 0 || Out.OutlineWidth > 8 || Out.CreaseDegrees < 1 ||
      Out.CreaseDegrees > 179) {
    OutWhy = FString::Printf(TEXT("bands is 1 to %d, softness 0 to 1 stop, outlineWidth 0 to 8 pixels, creaseDegrees 1 to 179"), MaxBands);
    return false;
  }
  // Below 0 stands for Otsu's and the fold's own (the defaults): a threshold given is held to its range.
  if ((Payload->HasField(TEXT("depthThreshold")) && Out.DepthThreshold < 0) ||
      (Payload->HasField(TEXT("normalThreshold")) && (Out.NormalThreshold < 0 || Out.NormalThreshold > 2))) {
    OutWhy = TEXT("depthThreshold is 0 or more, normalThreshold 0 to 2 (1 - the cosine across a fold)");
    return false;
  }
  if (!McpLook::ValidName(Out.Name, OutWhy)) {
    OutWhy = FString::Printf(TEXT("name: %s"), *OutWhy);
    return false;
  }
  return true;
}

bool ReadAuditLimits(const TSharedPtr<FJsonObject> &Payload, FAuditLimits &Out, FString &OutWhy) {
  Out.MinShare = GetJsonNumberField(Payload, TEXT("minBandShare"), Out.MinShare);
  Out.MaxFollow = GetJsonNumberField(Payload, TEXT("flatness"), Out.MaxFollow);
  Out.MinRecall = GetJsonNumberField(Payload, TEXT("minRecall"), Out.MinRecall);
  Out.MinPrecision = GetJsonNumberField(Payload, TEXT("minPrecision"), Out.MinPrecision);
  const auto Share = [](double V) { return V >= 0 && V <= 1; };
  if (Out.MinShare < 0 || Out.MinShare > 0.5 || !Share(Out.MaxFollow) || !Share(Out.MinRecall) || !Share(Out.MinPrecision)) {
    OutWhy = TEXT("minBandShare is 0 to 0.5, flatness, minRecall and minPrecision 0 to 1");
    return false;
  }
  return true;
}

TArray<FString> OutsideCaller(UWorld &World, const APostProcessVolume *Volume, const FString &Name) {
  TArray<FString> Out;
  // The look's volume counts as its level's map; a volume to be made, as the level it would be made in.
  const UObject *Destination = Volume ? static_cast<const UObject *>(Volume) : World.GetCurrentLevel();
  for (const UObject *Object : {static_cast<const UObject *>(World.PersistentLevel), Destination}) {
    if (Object && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object)) {
      Out.AddUnique(Object == Volume ? Volume->GetActorNameOrLabel() : Object->GetOutermost()->GetName());
    }
  }
  for (const FString &Package : LookPackages(Name)) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package)) {
      Out.AddUnique(Package);
    }
  }
  return Out;
}

bool ResolveView(const FSpec &Spec, FView &Out, FString &OutWhy) {
  McpLightingMood::FSpec In;
  In.bView = Spec.bView;
  In.ViewLocation = Spec.ViewLocation;
  In.ViewRotation = Spec.ViewRotation;
  In.Fov = Spec.Fov;
  McpLightingMood::FView V;
  if (!McpLightingMood::ResolveView(In, V, OutWhy)) {
    return false;
  }
  Out.Location = V.Location;
  Out.Rotation = V.Rotation;
  Out.Fov = V.Fov;
  return true;
}

// Otsu's split of an edge term, in log10 (flat pixels' noise and edges lie decades apart), over the pixels clearly
// above the flat surface: most pixels are flat, so the median is the noise floor, and the split is sought among the
// pixels ten times above it (or above 1e-4), between fine detail (normal maps, tessellation) and true contours.
double EdgeThreshold(const FProbe &P, const TArray<float> &Term) {
  TArray<float> All;
  for (int32 I = 0; I < Term.Num(); ++I) {
    if (P.Surface[I]) {
      All.Add(FMath::Max(Term[I], 1e-7f));
    }
  }
  if (All.Num() == 0) {
    return 1e10;
  }
  All.Sort();
  const float Floor = FMath::Max(10.f * All[All.Num() / 2], 1e-4f);
  TArray<float> Logs;
  for (const float V : All) {
    if (V > Floor) {
      Logs.Add(FMath::LogX(10.f, V));
    }
  }
  return Logs.Num() < 8 ? double(Floor) * 10 : FMath::Pow(10.0, Otsu(Logs));
}

UMaterialInstanceConstant *KeptInstance(const FString &Name, UMaterial &Parent, FString &OutWhy) {
  const FString PackageName = LookPackages(Name).Last();
  const FString Short = FPackageName::GetShortName(PackageName);
  if (UMaterialInstanceConstant *Found = LoadObject<UMaterialInstanceConstant>(nullptr, *(PackageName + TEXT(".") + Short), nullptr, LOAD_NoWarn | LOAD_Quiet)) {
    return Found;
  }
  FString Code;
  UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
  UMaterialInstanceConstant *Made = Package ? NewObject<UMaterialInstanceConstant>(Package, FName(*Short), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
  if (Made) {
    Made->SetParentEditorOnly(&Parent);
    FAssetRegistryModule::AssetCreated(Made);
  }
  return Made;
}

TArray<FLinearColor> BandTints(const FProbe &P, const FQuantizer &Q) {
  const int32 Bands = Q.Levels.Num();
  TArray<FLinearColor> Sum;
  Sum.Init(FLinearColor(0, 0, 0, 0), Bands);
  for (int32 I = 0; I < P.S.Num(); ++I) {
    const FLinearColor &H = P.Hue[I];
    if (!P.Surface[I] || !FMath::IsFinite(H.R) || !FMath::IsFinite(H.G) || !FMath::IsFinite(H.B)) {
      continue;
    }
    int32 B = 0;
    while (B < Q.Thresholds.Num() && P.S[I] >= Q.Thresholds[B]) {
      ++B;
    }
    Sum[B] += FLinearColor(H.R, H.G, H.B, 1.f);
  }
  TArray<FLinearColor> Out;
  for (const FLinearColor &T : Sum) {
    // The mean colour, put back at unit luminance; white for a band no pixel fell in.
    const FLinearColor Mean = T.A > 0 ? FLinearColor(T.R / T.A, T.G / T.A, T.B / T.A) : FLinearColor::White;
    const float Y = 0.2126f * Mean.R + 0.7152f * Mean.G + 0.0722f * Mean.B;
    Out.Add(Y > 1e-6f ? FLinearColor(Mean.R / Y, Mean.G / Y, Mean.B / Y) : FLinearColor::White);
  }
  return Out;
}
} // namespace McpToonLook

// Copyright (c) 2025 EngineWire Contributors
// The toon look's request (every number refused outside its range, never clamped), view and audit thresholds, what of
// the level, its actors in view and the look's assets a caller may reach, the numbers solved from its probe beyond the
// bands (the depth threshold, each band's light colour) and the instance a look is kept as (McpToonLook.h).
#include "Domains/Toon/McpToonLook.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Level.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "UObject/Package.h"

namespace McpToonLook {
namespace {
// Field as a finite number from Min to Max (bWhole: a whole one), InOut kept when it is absent: refused, never clamped,
// before it is converted.
bool Number(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, double Min, double Max, bool bWhole, double &InOut, FString &OutWhy) {
  double Value = InOut;
  if (Payload->HasField(Field) &&
      (!Payload->TryGetNumberField(Field, Value) || !FMath::IsFinite(Value) || Value < Min || Value > Max || (bWhole && Value != FMath::RoundToDouble(Value)))) {
    OutWhy = Max < TNumericLimits<double>::Max() ? FString::Printf(TEXT("%s: %s from %g to %g"), Field, bWhole ? TEXT("a whole number") : TEXT("a number"), Min, Max)
                                                  : FString::Printf(TEXT("%s: a number of at least %g"), Field, Min);
    return false;
  }
  InOut = Value;
  return true;
}

// Field, when given, as three finite numbers of at least Min.
bool Triple(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, double Min, FString &OutWhy) {
  const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
  bool bValid = !Payload->HasField(Field) || (Payload->TryGetArrayField(Field, Values) && Values->Num() == 3);
  for (int32 I = 0; bValid && Values && I < Values->Num(); ++I) {
    double V = 0;
    bValid = (*Values)[I]->Type == EJson::Number && (*Values)[I]->TryGetNumber(V) && FMath::IsFinite(V) && V >= Min;
  }
  if (!bValid) {
    OutWhy = Min > TNumericLimits<double>::Lowest() ? FString::Printf(TEXT("%s: three numbers of at least %g"), Field, Min) : FString::Printf(TEXT("%s: three finite numbers"), Field);
  }
  return bValid;
}
} // namespace

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out = FSpec(); // a field left out is its default
  McpLightingMood::FSpec View;
  if (!Triple(Payload, TEXT("viewLocation"), TNumericLimits<double>::Lowest(), OutWhy) || !Triple(Payload, TEXT("viewRotation"), TNumericLimits<double>::Lowest(), OutWhy) ||
      !Triple(Payload, TEXT("outlineColor"), 0, OutWhy) || !McpLightingMood::ReadView(Payload, View, OutWhy)) {
    return false;
  }
  Out.bView = View.bView;
  Out.ViewLocation = View.ViewLocation;
  Out.ViewRotation = View.ViewRotation;
  // fieldOfView read here, not as ReadView clamps it: a field of view given is refused outside its range, and kept
  // whatever pose the view takes (ResolveView).
  Out.bFov = Payload->HasField(TEXT("fieldOfView"));
  double Bands = Out.Bands;
  if (!Number(Payload, TEXT("fieldOfView"), 10, 150, false, Out.Fov, OutWhy) || !Number(Payload, TEXT("bands"), 1, MaxBands, true, Bands, OutWhy) ||
      !Number(Payload, TEXT("softness"), 0, 1, false, Out.Softness, OutWhy) || !Number(Payload, TEXT("outlineWidth"), 0, 8, false, Out.OutlineWidth, OutWhy) ||
      !Number(Payload, TEXT("creaseDegrees"), 1, 179, false, Out.CreaseDegrees, OutWhy) ||
      // Below 0 stands for Otsu's and the fold's own (the defaults): a threshold given is held to its range.
      !Number(Payload, TEXT("depthThreshold"), 0, TNumericLimits<double>::Max(), false, Out.DepthThreshold, OutWhy) ||
      !Number(Payload, TEXT("normalThreshold"), 0, 2, false, Out.NormalThreshold, OutWhy)) {
    return false;
  }
  Out.Bands = static_cast<int32>(Bands);
  Out.bDepthEdges = GetJsonBoolField(Payload, TEXT("depthEdges"), true);
  Out.bNormalEdges = GetJsonBoolField(Payload, TEXT("normalEdges"), true);
  if (Payload->HasField(TEXT("name")) && !Payload->TryGetStringField(TEXT("name"), Out.Name)) {
    OutWhy = TEXT("name: a string of letters, digits, _ and -");
    return false;
  }
  const TArray<TSharedPtr<FJsonValue>> *Colour = nullptr;
  if (Payload->TryGetArrayField(TEXT("outlineColor"), Colour)) {
    Out.OutlineColor = FLinearColor(float((*Colour)[0]->AsNumber()), float((*Colour)[1]->AsNumber()), float((*Colour)[2]->AsNumber()));
  }
  if (!McpLook::ValidName(Out.Name, OutWhy)) {
    OutWhy = FString::Printf(TEXT("name: %s"), *OutWhy);
    return false;
  }
  return true;
}

bool ReadKeep(const TSharedPtr<FJsonObject> &Payload, FString &OutWhy) {
  const TSharedPtr<FJsonValue> Keep = Payload->TryGetField(TEXT("keepLook"));
  FString Why;
  if (Keep.IsValid() && (Keep->Type == EJson::String ? !McpLook::ValidName(Keep->AsString(), Why) : Keep->Type != EJson::Boolean)) {
    OutWhy = Why.IsEmpty() ? FString(TEXT("keepLook: true, false or a look name")) : FString::Printf(TEXT("keepLook: %s"), *Why);
    return false;
  }
  double Width = 512, Hold = 1.5;
  if (!Number(Payload, TEXT("lookWidth"), 64, 2048, true, Width, OutWhy) || !Number(Payload, TEXT("playTestHoldSeconds"), 0.5, 60, false, Hold, OutWhy)) {
    return false;
  }
  FString Source;
  McpLook::ESource Parsed = McpLook::ESource::Ldr;
  if (Payload->HasField(TEXT("lookSource")) && (!Payload->TryGetStringField(TEXT("lookSource"), Source) || Source.IsEmpty() || !McpLook::ParseSource(Source, Parsed))) {
    OutWhy = TEXT("lookSource: ldr or hdr");
    return false;
  }
  return true;
}

bool ReadAuditLimits(const TSharedPtr<FJsonObject> &Payload, FAuditLimits &Out, FString &OutWhy) {
  // The kept looks' bars, read by the look store (McpLook::KeptLooksBlock), which would take 0 for its default and pull
  // a share into range: refused here instead, as the audit's own bars are.
  double LookThreshold = 0.05, RegionShare = 0.005;
  return Number(Payload, TEXT("minBandShare"), 0, 0.5, false, Out.MinShare, OutWhy) && Number(Payload, TEXT("flatness"), 0, 1, false, Out.MaxFollow, OutWhy) &&
         Number(Payload, TEXT("minRecall"), 0, 1, false, Out.MinRecall, OutWhy) && Number(Payload, TEXT("minPrecision"), 0, 1, false, Out.MinPrecision, OutWhy) &&
         Number(Payload, TEXT("lookThreshold"), 0.0001, 1, false, LookThreshold, OutWhy) && Number(Payload, TEXT("lookRegionShare"), 0.0001, 1, false, RegionShare, OutWhy);
}

TArray<FString> OutsideCaller(UWorld &World, const APostProcessVolume *Volume, const TArray<FString> &Packages, const FView &View) {
  TArray<FString> Out;
  // The look's volume counts as its level's map; a volume to be made, as the level it would be made in.
  const UObject *Destination = Volume ? static_cast<const UObject *>(Volume) : World.GetCurrentLevel();
  for (const UObject *Object : {static_cast<const UObject *>(World.PersistentLevel), Destination}) {
    if (Object && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object)) {
      Out.AddUnique(Object == Volume ? Volume->GetActorNameOrLabel() : Object->GetOutermost()->GetName());
    }
  }
  for (const FString &Package : Packages) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package)) {
      Out.AddUnique(Package);
    }
  }
  // The audit (and so compile's proof) draws each actor in view into custom depth with a stencil of its own.
  for (const AActor *Actor : StencilActors(World, View)) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor)) {
      Out.AddUnique(Actor->GetActorNameOrLabel());
    }
  }
  return Out;
}

bool KeptInstanceFree(const FString &Name, FString &OutWhy, FString &OutCode) {
  const TArray<FString> Packages = LookPackages(Name);
  UObject *Existing = nullptr;
  if (!McpCheckOwnOutputPath(Packages.Last(), UMaterialInstanceConstant::StaticClass(), nullptr, Existing, OutWhy, OutCode)) {
    return false;
  }
  // An instance of another parent at the name is someone else's: compile keeps only its own, made of M_ToonLook.
  const UMaterialInstanceConstant *Mi = Cast<UMaterialInstanceConstant>(Existing);
  const UMaterialInterface *Parent = Mi ? Mi->Parent.Get() : nullptr;
  if (Mi && (!Parent || Parent->GetOutermost()->GetName() != Packages[0])) {
    OutWhy = FString::Printf(TEXT("%s already holds a material instance of %s, not a toon look of %s; give another name. Nothing was changed."), *Packages.Last(),
                             Parent ? *Parent->GetPathName() : TEXT("no parent"), *Packages[0]);
    OutCode = TEXT("ASSET_EXISTS");
    return false;
  }
  return true;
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
  Out.Fov = Spec.bFov ? Spec.Fov : V.Fov; // the viewport's only when none was given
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
  if (Logs.Num() < 8) {
    return double(Floor) * 10;
  }
  // One strength above the floor leaves Otsu no split (it would answer that strength, which the shader's strict test
  // then rejects): the split is put halfway, in log10, between the floor and it.
  if (Logs.Last() - Logs[0] < 1e-6f) {
    return FMath::Pow(10.0, 0.5 * (FMath::LogX(10.0, double(Floor)) + Logs[0]));
  }
  return FMath::Pow(10.0, Otsu(Logs));
}

UMaterialInstanceConstant *KeptInstance(const FString &Name, UMaterial &Parent, bool &bOutMade, FString &OutWhy) {
  bOutMade = false;
  const FString PackageName = LookPackages(Name).Last();
  const FString Short = FPackageName::GetShortName(PackageName);
  if (UMaterialInstanceConstant *Found = LoadObject<UMaterialInstanceConstant>(nullptr, *(PackageName + TEXT(".") + Short), nullptr, LOAD_NoWarn | LOAD_Quiet)) {
    return Found;
  }
  FString Code;
  UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
  const TGuardValue<ITransaction *> NoStep(GUndo, nullptr);
  UMaterialInstanceConstant *Made = Package ? NewObject<UMaterialInstanceConstant>(Package, FName(*Short), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
  if (Made) {
    Made->SetParentEditorOnly(&Parent);
    FAssetRegistryModule::AssetCreated(Made);
    bOutMade = true;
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

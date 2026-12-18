// Copyright (c) 2025 EngineWire Contributors
// The glass request and name, the glass actor, the compiled caustic described, and the caustic read back from what the
// lights draw (McpGlass.h).
#include "Domains/Glass/McpGlass.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Components/ActorComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceConstant.h"
#include "UObject/Package.h"

namespace McpGlass {
TSharedPtr<FJsonValue> Json3(const FVector3d &V) {
  return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)});
}

TSharedPtr<FJsonObject> DescribeCaustic(const FSpec &Spec, const FCaustic &C) {
  McpGlassOptics::FGlass Kind;
  McpGlassOptics::FindGlass(Spec.Glass, Kind);
  const TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
  O->SetStringField(TEXT("glass"), Kind.Name);
  O->SetStringField(TEXT("source"), Kind.Source);
  O->SetField(TEXT("indexRgb"), Json3(C.Index));
  O->SetNumberField(TEXT("indexD"), McpGlassOptics::Index(Kind, 0.58756));
  O->SetNumberField(TEXT("abbe"), McpGlassOptics::Abbe(Kind));
  O->SetNumberField(TEXT("f0"), McpGlassOptics::F0(C.Index.Y));
  O->SetNumberField(TEXT("meanChordCm"), C.MeanChordCm);
  O->SetNumberField(TEXT("photons"), C.Emitted);
  O->SetNumberField(TEXT("onGlass"), C.OnGlass);
  O->SetNumberField(TEXT("shaded"), C.Shaded);
  O->SetNumberField(TEXT("unresolved"), C.Unresolved);
  TArray<TSharedPtr<FJsonValue>> Shade;
  for (const TPair<FString, int32> &S : C.ShadedBy) {
    const TSharedPtr<FJsonObject> By = MakeShared<FJsonObject>();
    By->SetStringField(TEXT("actor"), S.Key);
    By->SetNumberField(TEXT("photons"), S.Value);
    Shade.Add(MakeShared<FJsonValueObject>(By));
  }
  O->SetArrayField(TEXT("shadedBy"), Shade);
  O->SetNumberField(TEXT("landed"), C.Landed);
  O->SetNumberField(TEXT("landedPhotons"), C.LandedPhotons);
  O->SetNumberField(TEXT("lost"), C.Lost);
  O->SetField(TEXT("transmitted"), Json3(C.Transmitted));
  O->SetField(TEXT("reflected"), Json3(C.Reflected));
  O->SetField(TEXT("outsideGrid"), Json3(C.Outside));
  O->SetField(TEXT("undrawn"), Json3(C.Undrawn));
  O->SetField(TEXT("peakShare"), Json3(C.Max));
  O->SetNumberField(TEXT("texels"), C.Texels);
  O->SetNumberField(TEXT("gridCm"), C.Size);
  O->SetNumberField(TEXT("neighbours"), Spec.Neighbours);
  O->SetNumberField(TEXT("seconds"), C.Seconds);
  TArray<TSharedPtr<FJsonValue>> Names;
  for (const TWeakObjectPtr<UPrimitiveComponent> &P : C.Receivers) {
    if (P.IsValid()) {
      Names.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s.%s"), *P->GetOwner()->GetActorNameOrLabel(), *P->GetName())));
    }
  }
  O->SetArrayField(TEXT("receivers"), Names);
  return O;
}

namespace GlassRequest {
// A whole number in [Min, Max] (Default when absent): refused when not a number, not whole or out of range, before it is
// turned into an int32.
bool ReadWhole(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, int32 Min, int32 Max, int32 &InOut, FString &OutWhy) {
  const TSharedPtr<FJsonValue> V = Payload->TryGetField(Field);
  if (!V.IsValid()) {
    return true;
  }
  const double D = V->Type == EJson::Number ? V->AsNumber() : -1.0e300;
  if (!FMath::IsFinite(D) || D != FMath::RoundToDouble(D) || D < Min || D > Max) {
    OutWhy = FString::Printf(TEXT("%s is a whole number from %d to %d"), Field, Min, Max);
    return false;
  }
  InOut = int32(D);
  return true;
}

// A number in [Min, Max] (Default when absent): refused when not a finite number in range.
bool ReadNumber(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, double Min, double Max, double &InOut, FString &OutWhy) {
  const TSharedPtr<FJsonValue> V = Payload->TryGetField(Field);
  if (!V.IsValid()) {
    return true;
  }
  const double D = V->Type == EJson::Number ? V->AsNumber() : -1.0e300;
  if (!FMath::IsFinite(D) || D < Min || D > Max) {
    OutWhy = Max < 1e300 ? FString::Printf(TEXT("%s is a number from %g to %g"), Field, Min, Max) : FString::Printf(TEXT("%s is a finite number of at least %g"), Field, Min);
    return false;
  }
  InOut = D;
  return true;
}
} // namespace GlassRequest

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  using namespace GlassRequest;
  Out.Actor = GetJsonStringField(Payload, TEXT("actor"), TEXT(""));
  if (Out.Actor.IsEmpty()) {
    OutWhy = TEXT("actor names the glass: a closed mesh actor in the level");
    return false;
  }
  Out.Glass = GetJsonStringField(Payload, TEXT("glass"), TEXT("bk7")).ToLower();
  McpGlassOptics::FGlass Kind;
  if (!McpGlassOptics::FindGlass(Out.Glass, Kind)) {
    OutWhy = FString::Printf(TEXT("glass is one of %s"), *FString::Join(McpGlassOptics::GlassNames(), TEXT(", ")));
    return false;
  }
  // mcp-cap: input photons (the trace's work and landings are bounded by MaxPhotons; more is refused)
  if (!ReadNumber(Payload, TEXT("thicknessCm"), 0.001, 1.0e300, Out.ThicknessCm, OutWhy) || !ReadWhole(Payload, TEXT("photons"), 1000, MaxPhotons, Out.Photons, OutWhy) ||
      !ReadWhole(Payload, TEXT("texels"), 32, 1024, Out.Texels, OutWhy) || !ReadWhole(Payload, TEXT("neighbours"), 4, 256, Out.Neighbours, OutWhy)) {
    return false;
  }
  const TArray<TSharedPtr<FJsonValue>> *Tint = nullptr;
  if (Payload->HasField(TEXT("tint"))) {
    double Rgb[3] = {0, 0, 0};
    const bool bTriple = Payload->TryGetArrayField(TEXT("tint"), Tint) && Tint && Tint->Num() == 3;
    for (int32 C = 0; bTriple && C < 3; ++C) {
      Rgb[C] = (*Tint)[C].IsValid() && (*Tint)[C]->Type == EJson::Number ? (*Tint)[C]->AsNumber() : 0.0;
    }
    // Written to fail for a NaN as well.
    if (!bTriple || !(Rgb[0] > 0 && Rgb[0] <= 1 && Rgb[1] > 0 && Rgb[1] <= 1 && Rgb[2] > 0 && Rgb[2] <= 1)) {
      OutWhy = TEXT("tint is [r, g, b], each above 0 and at most 1: the share of each channel passed through thicknessCm of the glass");
      return false;
    }
    Out.Tint = FLinearColor(float(Rgb[0]), float(Rgb[1]), float(Rgb[2]));
  }
  return true;
}

bool ReadBars(const TSharedPtr<FJsonObject> &Payload, FBars &Out, FString &OutWhy) {
  using namespace GlassRequest;
  return ReadNumber(Payload, TEXT("minCorrelation"), 0, 1, Out.MinCorrelation, OutWhy) && ReadNumber(Payload, TEXT("fluxTolerance"), 0, 1, Out.FluxTolerance, OutWhy) &&
         ReadNumber(Payload, TEXT("maxShadowLeft"), 0, 1, Out.MaxShadowLeft, OutWhy);
}

bool ReadLook(const TSharedPtr<FJsonObject> &Payload, FString &OutWhy) {
  FString KeepAs;
  if (Payload->TryGetStringField(TEXT("keepLook"), KeepAs) && !McpLook::ValidName(KeepAs, OutWhy)) {
    OutWhy = TEXT("keepLook: ") + OutWhy;
    return false;
  }
  int32 Width = 512;
  McpLook::ESource Source;
  if (!GlassRequest::ReadWhole(Payload, TEXT("lookWidth"), 64, 2048, Width, OutWhy)) {
    return false;
  }
  const TSharedPtr<FJsonValue> Asked = Payload->TryGetField(TEXT("lookSource"));
  if (Asked.IsValid() && (Asked->Type != EJson::String || !McpLook::ParseSource(Asked->AsString(), Source))) {
    OutWhy = TEXT("lookSource is ldr or hdr");
    return false;
  }
  return true;
}

FString GlassName(const TSharedPtr<FJsonObject> &Payload, const AActor &Glass) { return GetJsonStringField(Payload, TEXT("name"), Glass.GetActorNameOrLabel()); }

AActor *FindGlass(UWorld &World, const FString &Name, FString &OutWhy, FString &OutCode) {
  TArray<AActor *> Answering;
  for (TActorIterator<AActor> It(&World); It; ++It) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      continue; // as a named lookup: a path-restricted caller finds only actors in a level inside its prefixes
    }
    if (It->GetPathName().Equals(Name, ESearchCase::IgnoreCase)) {
      return *It; // an object path names one actor
    }
    if (It->GetName().Equals(Name, ESearchCase::IgnoreCase) || It->GetActorNameOrLabel().Equals(Name, ESearchCase::IgnoreCase)) {
      Answering.AddUnique(*It);
    }
  }
  if (Answering.Num() == 1) {
    return Answering[0];
  }
  TArray<FString> Paths;
  for (const AActor *A : Answering) {
    Paths.Add(A->GetPathName());
  }
  OutCode = Answering.IsEmpty() ? TEXT("ACTOR_NOT_FOUND") : TEXT("ACTOR_AMBIGUOUS");
  OutWhy = Answering.IsEmpty() ? FString::Printf(TEXT("no actor '%s' in the level"), *Name)
                               : FString::Printf(TEXT("%d actors answer to '%s' by label or name: name the glass by its object path (%s)"), Answering.Num(), *Name,
                                                 *FString::Join(Paths, TEXT(", ")));
  return nullptr;
}

TArray<FString> OutsideCaller(const TArray<UObject *> &Objects) {
  TArray<FString> Out;
  for (const UObject *Object : Objects) {
    if (Object && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object)) {
      const UActorComponent *Component = Cast<UActorComponent>(Object);
      const AActor *Actor = Component ? Component->GetOwner() : Cast<AActor>(Object);
      Out.AddUnique(Actor ? Actor->GetActorNameOrLabel() : Object->GetOutermost()->GetName());
    }
  }
  return Out;
}

FString LookNameFor(const FString &Name) { return TEXT("Glass_") + Name; }

} // namespace McpGlass

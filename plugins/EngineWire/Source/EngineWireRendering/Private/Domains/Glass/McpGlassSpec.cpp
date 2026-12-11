// Copyright (c) 2025 EngineWire Contributors
// The glass request and name, the glass actor, the compiled caustic described, and the caustic read back from what the
// lights draw (McpGlass.h).
#include "Domains/Glass/McpGlass.h"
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
  TArray<TSharedPtr<FJsonValue>> Shade;
  for (const TPair<FString, int32> &S : C.ShadedBy) {
    const TSharedPtr<FJsonObject> By = MakeShared<FJsonObject>();
    By->SetStringField(TEXT("actor"), S.Key);
    By->SetNumberField(TEXT("photons"), S.Value);
    Shade.Add(MakeShared<FJsonValueObject>(By));
  }
  O->SetArrayField(TEXT("shadedBy"), Shade);
  O->SetNumberField(TEXT("landed"), C.Landed);
  O->SetNumberField(TEXT("lost"), C.Lost);
  O->SetField(TEXT("transmitted"), Json3(C.Transmitted));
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

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out.Actor = GetJsonStringField(Payload, TEXT("actor"), TEXT(""));
  if (Out.Actor.IsEmpty()) {
    OutWhy = TEXT("actor names the glass: a closed mesh actor in the level");
    return false;
  }
  Out.Glass = GetJsonStringField(Payload, TEXT("glass"), TEXT("bk7")).ToLower();
  Out.ThicknessCm = GetJsonNumberField(Payload, TEXT("thicknessCm"), 1);
  Out.Photons = GetJsonIntField(Payload, TEXT("photons"), 400000);
  Out.Texels = GetJsonIntField(Payload, TEXT("texels"), 256);
  Out.Neighbours = GetJsonIntField(Payload, TEXT("neighbours"), 24);
  const TArray<TSharedPtr<FJsonValue>> *Tint = nullptr;
  if (Payload->TryGetArrayField(TEXT("tint"), Tint) && Tint) {
    if (Tint->Num() != 3) {
      OutWhy = TEXT("tint is [r, g, b]: the share of each channel passed through thicknessCm of the glass");
      return false;
    }
    Out.Tint = FLinearColor(float((*Tint)[0]->AsNumber()), float((*Tint)[1]->AsNumber()), float((*Tint)[2]->AsNumber()));
  }
  McpGlassOptics::FGlass Kind;
  if (!McpGlassOptics::FindGlass(Out.Glass, Kind)) {
    OutWhy = FString::Printf(TEXT("glass is one of %s"), *FString::Join(McpGlassOptics::GlassNames(), TEXT(", ")));
    return false;
  }
  const auto In = [](double V) { return V > 0 && V <= 1; };
  if (!In(Out.Tint.R) || !In(Out.Tint.G) || !In(Out.Tint.B) || Out.ThicknessCm < 0.001 || Out.Photons < 1000 || Out.Photons > 4000000 || Out.Texels < 32 ||
      Out.Texels > 1024 || Out.Neighbours < 4 || Out.Neighbours > 256) {
    OutWhy = TEXT("tint channels are above 0 and at most 1, thicknessCm at least 0.001, photons 1000 to 4000000, texels 32 to 1024, neighbours 4 to 256");
    return false;
  }
  return true;
}

FString GlassName(const TSharedPtr<FJsonObject> &Payload, const AActor &Glass) { return GetJsonStringField(Payload, TEXT("name"), Glass.GetActorNameOrLabel()); }

AActor *FindGlass(UWorld &World, const FString &Name) {
  AActor *ByName = nullptr;
  for (TActorIterator<AActor> It(&World); It; ++It) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      continue; // as a named lookup: a path-restricted caller finds only actors in a level inside its prefixes
    }
    if (It->GetActorNameOrLabel() == Name) {
      return *It;
    }
    ByName = ByName ? ByName : (It->GetName() == Name ? *It : nullptr);
  }
  return ByName;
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

bool ReadCaustic(const TArray<ADirectionalLight *> &Lights, FCaustic &Out, FString &OutWhy) {
  UTexture2D *Texture = nullptr;
  for (int32 C = 0; C < 3; ++C) {
    const UDirectionalLightComponent *D = Lights.IsValidIndex(C) && Lights[C] ? Cast<UDirectionalLightComponent>(Lights[C]->GetLightComponent()) : nullptr;
    const UMaterialInstanceConstant *Mi = D ? Cast<UMaterialInstanceConstant>(D->LightFunctionMaterial) : nullptr;
    if (!Mi) {
      OutWhy = TEXT("a caustic light has lost its light function");
      return false;
    }
    FLinearColor Origin, U, V, Box, Mask;
    UTexture *Tex = nullptr;
    Mi->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Origin")), Origin);
    Mi->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Ux")), U);
    Mi->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Vx")), V);
    Mi->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Box")), Box);
    Mi->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Mask")), Mask);
    Mi->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Caustic")), Tex);
    Out.Origin = FVector3d(Origin.R, Origin.G, Origin.B);
    Out.U = FVector3d(U.R, U.G, U.B);
    Out.V = FVector3d(V.R, V.G, V.B);
    Out.U0 = Box.R, Out.V0 = Box.G, Out.Size = Box.B, Out.Texels = FMath::RoundToInt(Box.A);
    Out.Max[C] = Mask.A;
    Texture = Cast<UTexture2D>(Tex);
  }
  TArray64<uint8> Data;
  if (!Texture || !Texture->Source.GetMipData(Data, 0) || Texture->Source.GetFormat() != TSF_RGBA16F || Out.Texels <= 0 ||
      Data.Num() != int64(Out.Texels) * Out.Texels * int64(sizeof(FFloat16Color))) {
    OutWhy = TEXT("the caustic texture is missing or not the one the lights were set for: compile the glass again");
    return false;
  }
  const FFloat16Color *Texels = reinterpret_cast<const FFloat16Color *>(Data.GetData());
  Out.Share.SetNumUninitialized(Out.Texels * Out.Texels);
  for (int32 I = 0; I < Out.Share.Num(); ++I) {
    Out.Share[I] = Texels[I].GetFloats();
  }
  return true;
}
} // namespace McpGlass

// Copyright (c) 2025 EngineWire Contributors
// The media and the request. Visibilities are meteorological (haze past 5 km, mist 1 to 5 km, fog under 1 km, as the
// WMO names them); anisotropy is the Henyey-Greenstein g of the particles (water droplets scatter forward strongly,
// about 0.85; smoke and dust less); albedo is the share of light a particle scatters rather than absorbs (soot is
// dark, about 0.5). The engine's volumetric fog reads a height fog density D (at the fog's height) as an extinction of
// D / 1000 per cm, halved to match the analytic fog, times the extinction scale: 0.05 D per metre at scale 1.
#include "Domains/Lighting/Volumetric/McpVolumetricLighting.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Dom/JsonObject.h"
#include "Engine/ExponentialHeightFog.h"

namespace McpVolumetricLighting {
namespace {
struct FPreset {
  const TCHAR *Name;
  double Visibility, Anisotropy, R, G, B, HalfHeight, Shafts;
};
const FPreset Presets[] = {
    {TEXT("haze"), 8000, 0.70, 0.95, 0.95, 0.95, 500, 0.06}, {TEXT("mist"), 2000, 0.75, 1, 1, 1, 80, 0.12},
    {TEXT("fog"), 300, 0.85, 1, 1, 1, 30, 0.25},             {TEXT("smoke"), 150, 0.60, 0.5, 0.5, 0.5, 20, 0.20},
    {TEXT("dust"), 1000, 0.65, 0.9, 0.75, 0.55, 60, 0.18},
};
constexpr double Koschmieder = 3.912; // -ln(0.02)
constexpr double PerMetre = 0.05;     // extinction per metre of a unit fog density at scale 1
const TCHAR *const Prefix = TEXT("VolLight:");
} // namespace

bool FindMedium(const FString &Name, FMedium &Out) {
  for (const FPreset &P : Presets) {
    if (Name.Equals(P.Name, ESearchCase::IgnoreCase)) {
      Out.Name = P.Name;
      Out.Visibility = P.Visibility;
      Out.Anisotropy = P.Anisotropy;
      Out.Albedo = FLinearColor(P.R, P.G, P.B);
      Out.HalfHeight = P.HalfHeight;
      Out.Shafts = P.Shafts;
      return true;
    }
  }
  return false;
}

TArray<FString> MediumNames() {
  TArray<FString> Out;
  for (const FPreset &P : Presets) {
    Out.Add(P.Name);
  }
  return Out;
}

double FogDensityFor(double VisibilityMetres, double ExtinctionScale) { return Koschmieder / (PerMetre * VisibilityMetres * FMath::Max(ExtinctionScale, 1e-6)); }
double VisibilityFor(double FogDensity, double ExtinctionScale) { return Koschmieder / (PerMetre * FMath::Max(FogDensity * ExtinctionScale, 1e-9)); }
// The density is 2^(-Falloff / 1000 * dz) for dz in cm: it halves over 1000 / Falloff cm.
double FalloffFor(double HalfHeightMetres) { return 1000.0 / (100.0 * FMath::Max(HalfHeightMetres, 0.01)); }

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  const FString Name = GetJsonStringField(Payload, TEXT("medium"), TEXT("mist"));
  if (!FindMedium(Name, Out.Medium)) {
    OutWhy = FString::Printf(TEXT("medium `%s` is not one of %s"), *Name, *FString::Join(MediumNames(), TEXT(", ")));
    return false;
  }
  FMedium &M = Out.Medium;
  Payload->TryGetNumberField(TEXT("visibility"), M.Visibility);
  Payload->TryGetNumberField(TEXT("anisotropy"), M.Anisotropy);
  Payload->TryGetNumberField(TEXT("halfHeight"), M.HalfHeight);
  Payload->TryGetNumberField(TEXT("shaftShare"), M.Shafts);
  const TArray<TSharedPtr<FJsonValue>> *Albedo = nullptr;
  if (Payload->TryGetArrayField(TEXT("albedo"), Albedo)) {
    if (Albedo->Num() != 3) {
      OutWhy = TEXT("albedo is [r, g, b], each 0 to 1");
      return false;
    }
    M.Albedo = FLinearColor((*Albedo)[0]->AsNumber(), (*Albedo)[1]->AsNumber(), (*Albedo)[2]->AsNumber());
  }
  Out.KeyName = GetJsonStringField(Payload, TEXT("keyLight"));
  Payload->TryGetNumberField(TEXT("shadowBudget"), Out.ShadowBudget);
  Out.MegaLights = GetJsonStringField(Payload, TEXT("megaLights"), TEXT("auto")).ToLower();
  Payload->TryGetBoolField(TEXT("lumen"), Out.bLumen);
  Payload->TryGetBoolField(TEXT("solveShafts"), Out.bSolveShafts);
  const bool bAlbedo = M.Albedo.R >= 0 && M.Albedo.G >= 0 && M.Albedo.B >= 0 && M.Albedo.R <= 1 && M.Albedo.G <= 1 && M.Albedo.B <= 1;
  if (M.Visibility < 1 || M.Visibility > 100000 || FMath::Abs(M.Anisotropy) > 0.95 || M.HalfHeight < 0.5 || M.HalfHeight > 10000 || M.Shafts < 0 || M.Shafts > 0.6 || !bAlbedo) {
    OutWhy = TEXT("visibility is 1 to 100000 m, anisotropy -0.95 to 0.95, halfHeight 0.5 to 10000 m, shaftShare 0 to 0.6, albedo 0 to 1 a channel");
    return false;
  }
  if (Out.ShadowBudget < 1 || Out.ShadowBudget > 64 || (Out.MegaLights != TEXT("auto") && Out.MegaLights != TEXT("on") && Out.MegaLights != TEXT("off"))) {
    OutWhy = TEXT("shadowBudget is 1 to 64 lights, megaLights auto, on or off");
    return false;
  }
  return true;
}

void WriteTargets(AExponentialHeightFog &Fog, const FSpec &Spec) {
  Fog.Tags.RemoveAll([](const FName &T) { return T.ToString().StartsWith(Prefix); });
  Fog.Tags.AddUnique(Tag);
  const FMedium &M = Spec.Medium;
  // The falloff and colour too, so the audit checks a custom medium against what was compiled, not the preset's.
  Fog.Tags.Add(FName(*FString::Printf(TEXT("%s%s;%g;%g;%g;%d;%s;%d;%g;%g;%g;%g"), Prefix, *M.Name, M.Visibility, M.Anisotropy, M.Shafts, Spec.ShadowBudget,
                                      *Spec.MegaLights, Spec.bLumen ? 1 : 0, M.HalfHeight, M.Albedo.R, M.Albedo.G, M.Albedo.B)));
}

bool ReadTargets(const AExponentialHeightFog &Fog, FSpec &Out) {
  for (const FName &T : Fog.Tags) {
    FString Text = T.ToString();
    TArray<FString> Parts;
    // 7 parts: written before the falloff and colour were kept (the preset's are taken); 11 with them.
    const int32 Count = Text.RemoveFromStart(Prefix) ? Text.ParseIntoArray(Parts, TEXT(";"), false) : 0;
    if ((Count != 7 && Count != 11) || !FindMedium(Parts[0], Out.Medium)) {
      continue;
    }
    if (Count == 11) {
      Out.Medium.HalfHeight = FCString::Atod(*Parts[7]);
      Out.Medium.Albedo = FLinearColor(FCString::Atof(*Parts[8]), FCString::Atof(*Parts[9]), FCString::Atof(*Parts[10]));
    }
    Out.Medium.Visibility = FCString::Atod(*Parts[1]);
    Out.Medium.Anisotropy = FCString::Atod(*Parts[2]);
    Out.Medium.Shafts = FCString::Atod(*Parts[3]);
    Out.ShadowBudget = FCString::Atoi(*Parts[4]);
    Out.MegaLights = Parts[5];
    Out.bLumen = Parts[6] == TEXT("1");
    return true;
  }
  return false;
}
} // namespace McpVolumetricLighting

// Copyright (c) 2025 EngineWire Contributors
// The juice laws, the bundle a request asks for (over the defaults), and the one a compiled class holds.
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Domains/Effect/Juice/McpJuice.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpJuice {
namespace {
bool Number(const TSharedPtr<FJsonObject> &Row, const TCHAR *Field, double Min, double Max, double &Out, const FString &Where, FString &OutWhy) {
  double Value = 0;
  if (!Row->TryGetNumberField(Field, Value)) {
    return true;
  }
  if (!(Value >= Min && Value <= Max)) {
    OutWhy = FString::Printf(TEXT("%s%s must lie in [%g, %g]"), *Where, Field, Min, Max);
    return false;
  }
  Out = Value;
  return true;
}

bool IsIdentifier(const FString &Name) {
  if (Name.IsEmpty() || Name.Len() > 48 || !FChar::IsAlpha(Name[0])) {
    return false;
  }
  for (const TCHAR C : Name) {
    if (!FChar::IsAlnum(C) && C != TEXT('_')) {
      return false;
    }
  }
  return true;
}

// An asset field: absent keeps Default, "none" or "" clears it.
FString AssetField(const TSharedPtr<FJsonObject> &Row, const TCHAR *Field, const FString &Default) {
  FString Value;
  if (!Row->TryGetStringField(Field, Value)) {
    return Default;
  }
  return Value.Equals(TEXT("none"), ESearchCase::IgnoreCase) ? FString() : Value;
}

FString PathOf(const UObject *Object) { return Object ? Object->GetPathName() : FString(); }

// An event's look for its authored burst: the row's look over the defaults.
bool ReadLook(const TSharedPtr<FJsonObject> &Row, FEvent &E, const FString &Where, FString &OutWhy) {
  const TSharedPtr<FJsonObject> *Look = nullptr;
  if (!Row->TryGetObjectField(TEXT("look"), Look)) {
    return true;
  }
  if (!E.bAuthorBurst) {
    OutWhy = Where + TEXT("look shapes the burst compile_juice authors: leave burst out to use it");
    return false;
  }
  FLook &L = E.Look;
  double Particles = L.Particles;
  const FString At = Where + TEXT("look.");
  if (!Number(*Look, TEXT("particles"), 1, 500, Particles, At, OutWhy) || !Number(*Look, TEXT("speed"), 0, 10000, L.Speed, At, OutWhy) ||
      !Number(*Look, TEXT("spread"), 0, 180, L.Spread, At, OutWhy) || !Number(*Look, TEXT("lifetime"), 0.05, 5, L.Lifetime, At, OutWhy) ||
      !Number(*Look, TEXT("size"), 0.1, 200, L.Size, At, OutWhy) || !Number(*Look, TEXT("drag"), 0, 50, L.Drag, At, OutWhy) ||
      !Number(*Look, TEXT("gravity"), -5000, 5000, L.Gravity, At, OutWhy)) {
    return false;
  }
  L.Particles = FMath::RoundToInt(Particles);
  FString Style;
  if ((*Look)->TryGetStringField(TEXT("style"), Style) && !StyleOf(Style, L.Style)) {
    OutWhy = At + TEXT("style is sparks, streaks, debris, ring or trails");
    return false;
  }
  (*Look)->TryGetStringField(TEXT("mesh"), L.Mesh);
  if (!Number(*Look, TEXT("stretch"), 1, 50, L.Stretch, At, OutWhy) || !Number(*Look, TEXT("spin"), 0, 7200, L.Spin, At, OutWhy)) {
    return false;
  }
  if (L.Style == EStyle::Ring) {
    L.Spread = 90; // flat: every particle thrown out in the ground plane
  }
  const TArray<TSharedPtr<FJsonValue>> *Color = nullptr;
  if ((*Look)->TryGetArrayField(TEXT("color"), Color)) {
    if (Color->Num() < 3 || Color->Num() > 4) {
      OutWhy = At + TEXT("color is [r, g, b] or [r, g, b, a], linear");
      return false;
    }
    for (int32 C = 0; C < Color->Num(); ++C) {
      L.Color.Component(C) = FMath::Clamp(static_cast<float>((*Color)[C]->AsNumber()), 0.0f, 64.0f);
    }
  }
  return true;
}
} // namespace

FOut Model(const FSpec &Spec, const FEvent &E, double Magnitude) {
  const double M = FMath::Clamp(Magnitude, 0.0, 1.0);
  FOut Out;
  Out.BurstScale = E.BurstSize * FMath::Pow(M, 1.0 / (2.0 * AreaExponent));
  Out.bBurst = (!E.Burst.IsEmpty() || E.bAuthorBurst) && Out.BurstScale > 0;
  Out.ShakeScale = E.Shake * M * M;
  Out.bShake = !Spec.ShakeClass.IsEmpty() && Out.ShakeScale > 0;
  Out.Hitstop = E.HitstopMs / 1000.0 * M;
  Out.bFreeze = Out.Hitstop >= FrameSeconds;
  Out.Volume = FMath::Pow(10.0, E.Loudness / 20.0) * FMath::Pow(M, 1.0 / LoudnessExponent);
  Out.bSound = !E.Sound.IsEmpty() && Out.Volume > 0;
  Out.PitchLow = FMath::Pow(2.0, (-E.PitchDrop * M - E.PitchJitter) / 12.0);
  Out.PitchHigh = FMath::Pow(2.0, (-E.PitchDrop * M + E.PitchJitter) / 12.0);
  return Out;
}

FString FunctionOf(const FEvent &Event) { return TEXT("Juice_") + Event.Name; }

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out = FSpec();
  const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr;
  if (!Payload->TryGetArrayField(TEXT("events"), Rows)) {
    FEvent Hit;
    Hit.Name = TEXT("Hit");
    Hit.bAuthorBurst = true;
    Out.Events.Add(Hit);
  } else if (Rows->Num() < 1 || Rows->Num() > MaxEvents) {
    OutWhy = FString::Printf(TEXT("events holds 1 to %d entries"), MaxEvents);
    return false;
  }
  for (int32 I = 0; Rows && I < Rows->Num(); ++I) {
    const TSharedPtr<FJsonObject> Row = (*Rows)[I].IsValid() ? (*Rows)[I]->AsObject() : nullptr;
    const FString Where = FString::Printf(TEXT("events[%d]."), I);
    FEvent E;
    E.Name = Row ? GetJsonStringField(Row, TEXT("name")) : FString();
    if (!IsIdentifier(E.Name) || Out.Events.ContainsByPredicate([&E](const FEvent &Other) { return Other.Name.Equals(E.Name, ESearchCase::IgnoreCase); })) {
      OutWhy = Where + TEXT("name must be a unique identifier (letters, digits, _; a letter first; at most 48)");
      return false;
    }
    E.bAuthorBurst = !Row->HasField(TEXT("burst"));
    E.Burst = AssetField(Row, TEXT("burst"), FString());
    E.Sound = AssetField(Row, TEXT("sound"), FString());
    if (!Number(Row, TEXT("burstSize"), 0, 20, E.BurstSize, Where, OutWhy) || !Number(Row, TEXT("shake"), 0, 4, E.Shake, Where, OutWhy) ||
        !Number(Row, TEXT("hitstop"), 0, 1000, E.HitstopMs, Where, OutWhy) || !Number(Row, TEXT("loudness"), -40, 12, E.Loudness, Where, OutWhy) ||
        !Number(Row, TEXT("pitchDrop"), -12, 12, E.PitchDrop, Where, OutWhy) || !Number(Row, TEXT("pitchJitter"), 0, 12, E.PitchJitter, Where, OutWhy) ||
        !ReadLook(Row, E, Where, OutWhy)) {
      return false;
    }
    Out.Events.Add(E);
  }
  const FString W;
  FShake &S = Out.Shake;
  if (!Number(Payload, TEXT("dilation"), 0.001, 1, Out.Dilation, W, OutWhy) || !Number(Payload, TEXT("shakeAngle"), 0, 45, S.Angle, W, OutWhy) ||
      !Number(Payload, TEXT("shakeOffset"), 0, 200, S.Offset, W, OutWhy) || !Number(Payload, TEXT("shakeFrequency"), 0.5, 60, S.Frequency, W, OutWhy) ||
      !Number(Payload, TEXT("shakeDuration"), 0.05, 10, S.Duration, W, OutWhy) || !Number(Payload, TEXT("shakeBlendOut"), 0, 10, S.BlendOut, W, OutWhy)) {
    return false;
  }
  S.BlendOut = FMath::Min(S.BlendOut, S.Duration);
  S.BlendIn = FMath::Min(S.BlendIn, S.Duration - S.BlendOut);
  Out.ShakeClass = GetJsonStringField(Payload, TEXT("shakeClass"));
  return true;
}

bool ReadClass(const UClass &Class, FSpec &Out) {
  using McpRecipeSteps::FVars;
  const UObject *Cdo = Class.GetDefaultObject();
  const FVars V(Class, Cdo);
  TArray<FString> Names;
  if (!V.Strings(Vars::Names, Names) || Names.Num() == 0) {
    return false;
  }
  Out = FSpec();
  const TArray<UObject *> Bursts = V.Objects(Vars::Burst), Sounds = V.Objects(Vars::Sound);
  bool bOk = Bursts.Num() == Names.Num() && Sounds.Num() == Names.Num();
  for (int32 I = 0; bOk && I < Names.Num(); ++I) {
    FEvent &E = Out.Events.AddDefaulted_GetRef();
    E.Name = Names[I];
    E.Burst = PathOf(Bursts[I]);
    E.Sound = PathOf(Sounds[I]);
    double Hitstop = 0;
    bOk = V.Real(Vars::BurstSize, I, E.BurstSize) && V.Real(Vars::Shake, I, E.Shake) && V.Real(Vars::Hitstop, I, Hitstop) &&
          V.Real(Vars::Loudness, I, E.Loudness) && V.Real(Vars::PitchDrop, I, E.PitchDrop) && V.Real(Vars::PitchJitter, I, E.PitchJitter);
    E.HitstopMs = Hitstop * 1000.0;
    // Bundles compiled before bursts were authored hold no count: theirs are systems of their own.
    double Count = 0, Sprite = 0, Speed = 0;
    if (V.Real(Vars::BurstCount, I, Count) && V.Real(Vars::BurstSprite, I, Sprite) && V.Real(Vars::BurstSpeed, I, Speed) && Count > 0) {
      E.bAuthorBurst = true;
      E.Look.Particles = FMath::RoundToInt(Count);
      E.Look.Size = Sprite;
      E.Look.Speed = Speed;
    }
  }
  const FClassProperty *ShakeProp = CastField<FClassProperty>(Class.FindPropertyByName(Vars::ShakeClass));
  const UClass *Shake = ShakeProp ? Cast<UClass>(ShakeProp->GetObjectPropertyValue_InContainer(Cdo)) : nullptr;
  Out.ShakeClass = PathOf(Shake);
  return bOk && ShakeProp && V.Scalar(Vars::Dilation, Out.Dilation);
}

void JudgeTuning(const FSpec &Spec, FMcpRuleJudge &Judge) {
  Judge(TEXT("tuning"), Spec.Dilation <= 0.25, FString::Printf(TEXT("the pause slows the world to %.2f, which does not read as a stop (at most 0.25)"), Spec.Dilation));
  for (const FEvent &E : Spec.Events) {
    Judge(TEXT("tuning"), E.HitstopMs <= 200, FString::Printf(TEXT("%s pauses %.0f ms at full magnitude: past 200 ms reads as a stall"), *E.Name, E.HitstopMs));
    Judge(TEXT("tuning"), E.PitchJitter <= 3, FString::Printf(TEXT("%s jitters its pitch %.1f semitones: past 3 it detunes"), *E.Name, E.PitchJitter));
    Judge(TEXT("tuning"), E.Burst.IsEmpty() || E.BurstSize > 0, FString::Printf(TEXT("%s has a burst of size 0"), *E.Name));
  }
}
} // namespace McpJuice

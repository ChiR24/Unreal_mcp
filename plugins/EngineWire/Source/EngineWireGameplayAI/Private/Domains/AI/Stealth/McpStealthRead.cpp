// Copyright (c) 2025 EngineWire Contributors
// A compile request's guard, checked, and the guard a compiled class or a placed guard holds.
#include "Domains/AI/Stealth/McpStealth.h"
#include "Domains/AI/Stealth/McpStealthVars.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"

#include "PhysicsEngine/PhysicsSettings.h"

namespace McpStealth {
namespace {
bool PointOf(const TSharedPtr<FJsonValue> &Value, FVector &Out) {
  const TArray<TSharedPtr<FJsonValue>> *Array = nullptr;
  const TSharedPtr<FJsonObject> *Object = nullptr;
  if (Value.IsValid() && Value->TryGetArray(Array) && Array->Num() == 3) {
    Out = FVector((*Array)[0]->AsNumber(), (*Array)[1]->AsNumber(), (*Array)[2]->AsNumber());
    return true;
  }
  if (Value.IsValid() && Value->TryGetObject(Object) && (*Object)->HasField(TEXT("x")) && (*Object)->HasField(TEXT("y")) && (*Object)->HasField(TEXT("z"))) {
    Out = FVector((*Object)->GetNumberField(TEXT("x")), (*Object)->GetNumberField(TEXT("y")), (*Object)->GetNumberField(TEXT("z")));
    return true;
  }
  return false;
}

// A surface type by its index, SurfaceTypeN, Default, or the name the project gives it; INDEX_NONE when none.
int32 SurfaceIndex(const FString &Key) {
  if (Key.IsNumeric()) {
    const int32 N = FCString::Atoi(*Key);
    return N >= 0 && N < SurfaceTypes ? N : INDEX_NONE;
  }
  if (Key == TEXT("Default") || Key == TEXT("SurfaceType_Default")) {
    return 0;
  }
  if (Key.StartsWith(TEXT("SurfaceType")) && Key.Mid(11).IsNumeric()) {
    return SurfaceIndex(Key.Mid(11));
  }
  for (const FPhysicalSurfaceName &Named : GetDefault<UPhysicsSettings>()->PhysicalSurfaces) {
    if (Named.Name.ToString() == Key) {
      return static_cast<int32>(Named.Type.GetValue());
    }
  }
  return INDEX_NONE;
}
} // namespace

FSpec Defaults() {
  FSpec Out;
  Out.SurfaceDb.Init(0.0, SurfaceTypes);
  return Out;
}

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out = Defaults();
  struct FField {
    const TCHAR *Name;
    double *Value;
    double Min, Max;
  };
  const FField Fields[] = {
      {TEXT("eyeHeight"), &Out.EyeHeight, -200, 500},   {TEXT("nearRange"), &Out.Near, 0, 50000},       {TEXT("farRange"), &Out.Far, 10, 100000},
      {TEXT("focusAngle"), &Out.Focus, 0, 180},         {TEXT("peripheralAngle"), &Out.Peripheral, 0, 180}, {TEXT("peripheralFactor"), &Out.PeripheralFactor, 0, 1},
      {TEXT("crouchFactor"), &Out.CrouchFactor, 0, 1},  {TEXT("gain"), &Out.Gain, 0.1, 10000},         {TEXT("decay"), &Out.Decay, 0, 10000},
      {TEXT("forgetSeconds"), &Out.Forget, 0, 600},     {TEXT("suspiciousAt"), &Out.SuspiciousAt, 0.1, 1000}, {TEXT("alertAt"), &Out.AlertAt, 1, 1000},
      {TEXT("calmAt"), &Out.CalmAt, 0, 1000},           {TEXT("patrolSpeed"), &Out.Speed, 1, 5000},     {TEXT("waitSeconds"), &Out.Wait, 0, 600},
      {TEXT("scanAngle"), &Out.ScanAngle, 0, 180},      {TEXT("scanPeriod"), &Out.ScanPeriod, 0.1, 600}, {TEXT("phase"), &Out.Phase, 0, 100000},
      {TEXT("darkLux"), &Out.DarkLux, 0.0001, 100000},  {TEXT("litLux"), &Out.LitLux, 0.0001, 1000000},  {TEXT("darkFactor"), &Out.DarkFactor, 0, 1},
      {TEXT("ambientLux"), &Out.AmbientLux, 0, 1000000}, {TEXT("stepLoudness"), &Out.StepDb, -60, 200},  {TEXT("stepSpeed"), &Out.StepSpeed, 1, 5000},
      {TEXT("quietSpeed"), &Out.QuietSpeed, 1, 5000},   {TEXT("crouchLoudness"), &Out.CrouchDb, -120, 60}, {TEXT("hearThreshold"), &Out.HearAt, -60, 200},
      {TEXT("hearSpan"), &Out.HearSpan, 0.1, 200},      {TEXT("wallLoss"), &Out.WallDb, 0, 200},        {TEXT("hearGain"), &Out.HearGain, 0, 10000},
      {TEXT("hearCap"), &Out.HearCap, 0, 1000},         {TEXT("strideLength"), &Out.Stride, 1, 1000},
      {TEXT("bodySpan"), &Out.BodySpan, 0, 1},
  };
  for (const FField &F : Fields) {
    double V = 0;
    if (!Payload.IsValid() || !Payload->TryGetNumberField(F.Name, V)) {
      continue;
    }
    if (!FMath::IsFinite(V) || V < F.Min || V > F.Max) {
      OutWhy = FString::Printf(TEXT("%s %g is outside [%g, %g]"), F.Name, V, F.Min, F.Max);
      return false;
    }
    *F.Value = V;
  }
  double Samples = 0;
  if (Payload.IsValid() && Payload->TryGetNumberField(TEXT("lightSamples"), Samples)) {
    if (!(Samples >= 1 && Samples <= 9 && Samples == FMath::RoundToDouble(Samples))) {
      OutWhy = FString::Printf(TEXT("lightSamples %g must be a whole number from 1 to 9"), Samples);
      return false;
    }
    Out.LightSamples = static_cast<int32>(Samples);
  }
  Out.bLight = GetJsonBoolField(Payload, TEXT("lightAware"), Out.bLight);
  Out.bHear = GetJsonBoolField(Payload, TEXT("hearing"), Out.bHear);
  const TSharedPtr<FJsonObject> *Surfaces = nullptr;
  if (Payload.IsValid() && Payload->TryGetObjectField(TEXT("surfaceLoudness"), Surfaces)) {
    for (const auto &Each : (*Surfaces)->Values) {
      const FString Key(*Each.Key);
      const int32 Index = SurfaceIndex(Key);
      double Db = 0;
      if (Index == INDEX_NONE || !Each.Value.IsValid() || !Each.Value->TryGetNumber(Db) || !FMath::IsFinite(Db) || Db < -60 || Db > 60) {
        OutWhy = FString::Printf(TEXT("surfaceLoudness: '%s' must name a surface type (Default, SurfaceType1..62, its index or the project's name for it) and give it dB from -60 to 60"), *Key);
        return false;
      }
      Out.SurfaceDb[Index] = Db;
    }
  }
  const TArray<TSharedPtr<FJsonValue>> *Route = nullptr;
  if (Payload.IsValid() && Payload->TryGetArrayField(TEXT("route"), Route)) {
    for (const TSharedPtr<FJsonValue> &Each : *Route) {
      FVector P;
      if (!PointOf(Each, P)) {
        OutWhy = TEXT("each route point is [x, y, z] or {x, y, z}");
        return false;
      }
      Out.Route.Add(P);
    }
  }
  return CheckSpec(Out, OutWhy);
}

bool CheckSpec(const FSpec &S, FString &OutWhy) {
  const TPair<bool, FString> Checks[] = {
      {S.Near < S.Far, FString::Printf(TEXT("nearRange %g must be below farRange %g"), S.Near, S.Far)},
      {S.Focus <= S.Peripheral, FString::Printf(TEXT("focusAngle %g must not exceed peripheralAngle %g"), S.Focus, S.Peripheral)},
      {S.SuspiciousAt < S.AlertAt, FString::Printf(TEXT("suspiciousAt %g must be below alertAt %g"), S.SuspiciousAt, S.AlertAt)},
      {S.CalmAt < S.AlertAt, FString::Printf(TEXT("calmAt %g must be below alertAt %g"), S.CalmAt, S.AlertAt)},
      {S.Route.Num() <= 64, TEXT("a route holds at most 64 points")},
      {S.DarkLux < S.LitLux, FString::Printf(TEXT("darkLux %g must be below litLux %g"), S.DarkLux, S.LitLux)},
      {S.QuietSpeed < S.StepSpeed, FString::Printf(TEXT("quietSpeed %g must be below stepSpeed %g"), S.QuietSpeed, S.StepSpeed)},
      {S.HearCap <= S.AlertAt, FString::Printf(TEXT("hearCap %g must not exceed alertAt %g: sound alone does not raise the alarm"), S.HearCap, S.AlertAt)},
      {S.DarkLux > 0.0 && S.HearSpan > 0.0 && S.StepSpeed > 0.0 && S.QuietSpeed > 0.0, TEXT("darkLux, hearSpan, stepSpeed and quietSpeed must be above 0")},
  };
  for (const TPair<bool, FString> &Check : Checks) {
    if (!Check.Key) {
      OutWhy = Check.Value;
      return false;
    }
  }
  for (int32 I = 0; S.Route.Num() >= 2 && I < S.Route.Num(); ++I) {
    if (FVector::Distance(S.Route[I], S.Route[(I + 1) % S.Route.Num()]) < 1.0) {
      OutWhy = FString::Printf(TEXT("route points %d and %d coincide: each leg of the loop must have a length"), I, (I + 1) % S.Route.Num());
      return false;
    }
  }
  return true;
}

bool ReadObject(const UClass &Class, const void *Object, FSpec &Out) {
  const McpRecipeSteps::FVars V(Class, Object);
  Out = Defaults();
  int32 Forget = 0;
  bool bAll = V.Scalar(Vars::ForgetSteps, Forget);
  Out.Forget = Forget * StepSeconds;
  for (const TPair<const TCHAR *, double *> &Each : TArray<TPair<const TCHAR *, double *>>{
           {Vars::EyeHeight, &Out.EyeHeight}, {Vars::Near, &Out.Near}, {Vars::Far, &Out.Far}, {Vars::Focus, &Out.Focus}, {Vars::Peripheral, &Out.Peripheral},
           {Vars::PeripheralFactor, &Out.PeripheralFactor}, {Vars::CrouchFactor, &Out.CrouchFactor}, {Vars::Gain, &Out.Gain}, {Vars::Decay, &Out.Decay},
           {Vars::SuspiciousAt, &Out.SuspiciousAt}, {Vars::AlertAt, &Out.AlertAt}, {Vars::CalmAt, &Out.CalmAt}, {Vars::Speed, &Out.Speed}, {Vars::Wait, &Out.Wait},
           {Vars::ScanAngle, &Out.ScanAngle}, {Vars::ScanPeriod, &Out.ScanPeriod}, {Vars::Phase, &Out.Phase}, {Vars::GroundOffset, &Out.GroundOffset},
           {Vars::DarkLux, &Out.DarkLux}, {Vars::LitLux, &Out.LitLux}, {Vars::DarkFactor, &Out.DarkFactor}, {Vars::AmbientLux, &Out.AmbientLux},
           {Vars::StepDb, &Out.StepDb}, {Vars::StepSpeed, &Out.StepSpeed}, {Vars::QuietSpeed, &Out.QuietSpeed}, {Vars::CrouchDb, &Out.CrouchDb},
           {Vars::HearAt, &Out.HearAt}, {Vars::HearSpan, &Out.HearSpan}, {Vars::WallDb, &Out.WallDb}, {Vars::HearGain, &Out.HearGain}, {Vars::HearCap, &Out.HearCap},
           {Vars::Stride, &Out.Stride}, {Vars::BodySpan, &Out.BodySpan}}) {
    bAll = V.Scalar(Each.Key, *Each.Value) && bAll;
  }
  bAll = V.Scalar(Vars::LightSamples, Out.LightSamples) && Out.LightSamples >= 1 && bAll;
  bAll = V.Scalar(Vars::LightAware, Out.bLight) && V.Scalar(Vars::Hear, Out.bHear) && V.ArrayOf<FDoubleProperty>(Vars::SurfaceDb, Out.SurfaceDb) && bAll;
  const FArrayProperty *Route = CastField<FArrayProperty>(Class.FindPropertyByName(Vars::Route));
  const FStructProperty *Inner = Route ? CastField<FStructProperty>(Route->Inner) : nullptr;
  if (!bAll || !Inner || Inner->Struct != TBaseStructure<FVector>::Get()) {
    return false;
  }
  FScriptArrayHelper Array(Route, Route->ContainerPtrToValuePtr<void>(const_cast<void *>(Object)));
  for (int32 I = 0; I < Array.Num(); ++I) {
    Out.Route.Add(*reinterpret_cast<const FVector *>(Array.GetRawPtr(I)));
  }
  return true;
}
} // namespace McpStealth

// Copyright (c) 2025 EngineWire Contributors
// A spawned guard driven from C++: its compiled functions called, its state and tuning read and written through its
// variables.
#include "Domains/AI/Stealth/McpStealth.h"
#include "Domains/AI/Stealth/McpStealthVars.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "GameFramework/Actor.h"
#include "UObject/Script.h"

namespace McpStealth {
namespace {
template <typename TProp, typename TValue> void Put(AActor &Guard, const TCHAR *Name, TValue Value) {
  if (const TProp *P = CastField<TProp>(Guard.GetClass()->FindPropertyByName(Name))) {
    P->SetPropertyValue_InContainer(&Guard, Value);
  }
}

bool Call(AActor &Guard, const TCHAR *Name, TFunctionRef<void(UFunction &, uint8 *)> Fill) {
  UFunction *Fn = Guard.FindFunction(Name);
  if (!Fn) {
    return false;
  }
  FMcpScopedParamBlock Params(Fn);
  Fill(*Fn, Params.Data());
  FEditorScriptExecutionGuard Guarded;
  Guard.ProcessEvent(Fn, Params.Data());
  return true;
}
} // namespace

FState ReadState(const AActor &Guard) {
  const McpRecipeSteps::FVars V(*Guard.GetClass(), &Guard);
  FState S;
  int32 State = 0;
  V.Scalar(Vars::Time, S.Time);
  V.Scalar(Vars::Alertness, S.Alertness);
  V.Scalar(Vars::Walked, S.Walked);
  V.Scalar(Vars::Unseen, S.Unseen);
  V.Scalar(Vars::State, State);
  V.Scalar(Vars::Changed, S.bChanged);
  S.State = static_cast<EState>(State);
  return S;
}

void WriteState(AActor &Guard, const FState &S) {
  Put<FDoubleProperty>(Guard, Vars::Time, S.Time);
  Put<FDoubleProperty>(Guard, Vars::Alertness, S.Alertness);
  Put<FDoubleProperty>(Guard, Vars::Walked, S.Walked);
  Put<FIntProperty>(Guard, Vars::Unseen, S.Unseen);
  Put<FIntProperty>(Guard, Vars::State, static_cast<int32>(S.State));
  Put<FBoolProperty>(Guard, Vars::Changed, S.bChanged);
}

void WriteSpec(AActor &Guard, const FSpec &S, double BaseYaw) {
  for (const TPair<const TCHAR *, double> &Each : TArray<TPair<const TCHAR *, double>>{
           {Vars::EyeHeight, S.EyeHeight}, {Vars::Near, S.Near}, {Vars::Far, S.Far}, {Vars::Focus, S.Focus}, {Vars::Peripheral, S.Peripheral},
           {Vars::PeripheralFactor, S.PeripheralFactor}, {Vars::CrouchFactor, S.CrouchFactor}, {Vars::Gain, S.Gain}, {Vars::Decay, S.Decay},
           {Vars::SuspiciousAt, S.SuspiciousAt}, {Vars::AlertAt, S.AlertAt}, {Vars::CalmAt, S.CalmAt}, {Vars::Speed, S.Speed}, {Vars::Wait, S.Wait},
           {Vars::ScanAngle, S.ScanAngle}, {Vars::ScanPeriod, S.ScanPeriod}, {Vars::Phase, S.Phase}, {Vars::GroundOffset, S.GroundOffset}, {Vars::BaseYaw, BaseYaw},
           {Vars::DarkLux, S.DarkLux}, {Vars::LitLux, S.LitLux}, {Vars::DarkFactor, S.DarkFactor}, {Vars::AmbientLux, S.AmbientLux}, {Vars::StepDb, S.StepDb},
           {Vars::StepSpeed, S.StepSpeed}, {Vars::QuietSpeed, S.QuietSpeed}, {Vars::CrouchDb, S.CrouchDb}, {Vars::HearAt, S.HearAt}, {Vars::HearSpan, S.HearSpan},
           {Vars::WallDb, S.WallDb}, {Vars::HearGain, S.HearGain}, {Vars::HearCap, S.HearCap}, {Vars::Stride, S.Stride}, {Vars::BodySpan, S.BodySpan}}) {
    Put<FDoubleProperty>(Guard, Each.Key, Each.Value);
  }
  Put<FIntProperty>(Guard, Vars::LightSamples, S.LightSamples);
  Put<FBoolProperty>(Guard, Vars::LightAware, S.bLight);
  Put<FBoolProperty>(Guard, Vars::Hear, S.bHear);
  if (const FArrayProperty *Surfaces = CastField<FArrayProperty>(Guard.GetClass()->FindPropertyByName(Vars::SurfaceDb)); Surfaces && CastField<FDoubleProperty>(Surfaces->Inner)) {
    FScriptArrayHelper Array(Surfaces, Surfaces->ContainerPtrToValuePtr<void>(&Guard));
    Array.Resize(S.SurfaceDb.Num());
    for (int32 I = 0; I < S.SurfaceDb.Num(); ++I) {
      *reinterpret_cast<double *>(Array.GetRawPtr(I)) = S.SurfaceDb[I];
    }
  }
  Put<FIntProperty>(Guard, Vars::ForgetSteps, S.ForgetSteps());
  const FArrayProperty *Route = CastField<FArrayProperty>(Guard.GetClass()->FindPropertyByName(Vars::Route));
  if (Route && CastField<FStructProperty>(Route->Inner)) {
    FScriptArrayHelper Array(Route, Route->ContainerPtrToValuePtr<void>(&Guard));
    Array.Resize(S.Route.Num());
    for (int32 I = 0; I < S.Route.Num(); ++I) {
      *reinterpret_cast<FVector *>(Array.GetRawPtr(I)) = S.Route[I];
    }
  }
}

bool CallStep(AActor &Guard, double Seen, double Heard, double HeardFor) {
  return Call(Guard, TEXT("StealthStep"), [Seen, Heard, HeardFor](UFunction &Fn, uint8 *Data) {
    for (const TPair<const TCHAR *, double> &In :
         {TPair<const TCHAR *, double>(TEXT("Seen"), Seen), TPair<const TCHAR *, double>(TEXT("Heard"), Heard), TPair<const TCHAR *, double>(TEXT("For"), HeardFor)}) {
      if (const FDoubleProperty *P = CastField<FDoubleProperty>(Fn.FindPropertyByName(In.Key))) {
        P->SetPropertyValue_InContainer(Data, In.Value);
      }
    }
  });
}

bool CallNamed(AActor &Guard, const TCHAR *Function) { return Call(Guard, Function, [](UFunction &, uint8 *) {}); }

bool CallHear(AActor &Guard, const FVector &At, double Level) {
  return Call(Guard, TEXT("StealthHear"), [&At, Level](UFunction &Fn, uint8 *Data) {
    if (const FStructProperty *P = CastField<FStructProperty>(Fn.FindPropertyByName(TEXT("Location")))) {
      *P->ContainerPtrToValuePtr<FVector>(Data) = At;
    }
    if (const FDoubleProperty *P = CastField<FDoubleProperty>(Fn.FindPropertyByName(TEXT("Loudness")))) {
      P->SetPropertyValue_InContainer(Data, Level);
    }
  });
}

bool CallPose(AActor &Guard) { return Call(Guard, TEXT("StealthPose"), [](UFunction &, uint8 *) {}); }

bool CallSee(AActor &Guard, double &OutSeen) {
  const McpRecipeSteps::FVars V(*Guard.GetClass(), &Guard);
  return Call(Guard, TEXT("StealthSee"), [](UFunction &, uint8 *) {}) && V.Scalar(Vars::Seen, OutSeen);
}
bool CallLight(AActor &Guard, const FVector &At, AActor *Watched, double &OutLux, double &OutLit) {
  if (const FObjectProperty *P = CastField<FObjectProperty>(Guard.GetClass()->FindPropertyByName(Vars::Watched))) {
    P->SetObjectPropertyValue_InContainer(&Guard, Watched);
  }
  const McpRecipeSteps::FVars V(*Guard.GetClass(), &Guard);
  return Call(Guard, TEXT("StealthLight"), [&At](UFunction &Fn, uint8 *Data) {
           if (const FStructProperty *P = CastField<FStructProperty>(Fn.FindPropertyByName(TEXT("At")))) {
             *P->ContainerPtrToValuePtr<FVector>(Data) = At;
           }
         }) &&
         V.Scalar(Vars::Lux, OutLux) && V.Scalar(Vars::Lit, OutLit);
}
bool CallBodyLight(AActor &Guard, const FVector &At, double HalfHeight, AActor *Watched, double &OutLux, double &OutLit) {
  if (const FObjectProperty *P = CastField<FObjectProperty>(Guard.GetClass()->FindPropertyByName(Vars::Watched))) {
    P->SetObjectPropertyValue_InContainer(&Guard, Watched);
  }
  const McpRecipeSteps::FVars V(*Guard.GetClass(), &Guard);
  return Call(Guard, TEXT("StealthBodyLight"), [&At, HalfHeight](UFunction &Fn, uint8 *Data) {
           if (const FStructProperty *P = CastField<FStructProperty>(Fn.FindPropertyByName(TEXT("At")))) {
             *P->ContainerPtrToValuePtr<FVector>(Data) = At;
           }
           if (const FDoubleProperty *P = CastField<FDoubleProperty>(Fn.FindPropertyByName(TEXT("HalfHeight")))) {
             P->SetPropertyValue_InContainer(Data, HalfHeight);
           }
         }) &&
         V.Scalar(Vars::Lux, OutLux) && V.Scalar(Vars::Lit, OutLit);
}
} // namespace McpStealth

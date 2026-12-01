// Copyright (c) 2025 EngineWire Contributors
// A spawned boss driven from C++: its compiled functions called, its state read and written through its variables.
#include "Domains/Combat/Boss/McpBoss.h"
#include "Domains/Combat/Boss/McpBossVars.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "GameFramework/Actor.h"
#include "UObject/Script.h"

namespace McpBoss {
namespace {
template <typename TProp, typename TValue> void Put(AActor &Boss, const TCHAR *Name, TValue Value) {
  if (const TProp *P = CastField<TProp>(Boss.GetClass()->FindPropertyByName(Name))) {
    P->SetPropertyValue_InContainer(&Boss, Value);
  }
}

bool Call(AActor &Boss, const TCHAR *Name, TFunctionRef<void(UFunction &, uint8 *)> Fill) {
  UFunction *Fn = Boss.FindFunction(Name);
  if (!Fn) {
    return false;
  }
  FMcpScopedParamBlock Params(Fn);
  Fill(*Fn, Params.Data());
  FEditorScriptExecutionGuard Guarded;
  Boss.ProcessEvent(Fn, Params.Data());
  return true;
}
} // namespace

FState ReadState(const AActor &Boss) {
  const McpRecipeSteps::FVars V(*Boss.GetClass(), &Boss);
  FState S;
  V.Scalar(Vars::Health, S.Health);
  V.Scalar(Vars::Phase, S.Phase);
  V.Scalar(Vars::Slot, S.Slot);
  V.Scalar(Vars::Stage, S.Stage);
  V.Scalar(Vars::Left, S.Left);
  V.Scalar(Vars::Dead, S.bDead);
  V.Scalar(Vars::Turned, S.bTurned);
  V.Scalar(Vars::Fired, S.Fired);
  V.Scalar(Vars::Warned, S.Warned);
  return S;
}

void WriteState(AActor &Boss, const FState &S) {
  Put<FDoubleProperty>(Boss, Vars::Health, S.Health);
  Put<FIntProperty>(Boss, Vars::Phase, S.Phase);
  Put<FIntProperty>(Boss, Vars::Slot, S.Slot);
  Put<FIntProperty>(Boss, Vars::Stage, S.Stage);
  Put<FIntProperty>(Boss, Vars::Left, S.Left);
  Put<FBoolProperty>(Boss, Vars::Dead, S.bDead);
  Put<FBoolProperty>(Boss, Vars::Turned, S.bTurned);
  Put<FIntProperty>(Boss, Vars::Fired, S.Fired);
  Put<FIntProperty>(Boss, Vars::Warned, S.Warned);
}

bool CallStep(AActor &Boss) { return Call(Boss, TEXT("BossStep"), [](UFunction &, uint8 *) {}); }

bool CallHurt(AActor &Boss, double Damage, AActor *Causer) {
  return Call(Boss, TEXT("BossHurt"), [Damage, Causer](UFunction &Fn, uint8 *Data) {
    if (const FDoubleProperty *P = CastField<FDoubleProperty>(Fn.FindPropertyByName(TEXT("Damage")))) {
      P->SetPropertyValue_InContainer(Data, Damage);
    }
    if (const FObjectProperty *P = CastField<FObjectProperty>(Fn.FindPropertyByName(TEXT("Causer")))) {
      P->SetObjectPropertyValue_InContainer(Data, Causer);
    }
  });
}
} // namespace McpBoss

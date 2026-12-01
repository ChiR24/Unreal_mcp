// Copyright (c) 2025 EngineWire Contributors
// A placed pawn's weapon driven from C++: its compiled WeaponStep called with the keys, its state read and written
// through its variables.
#include "Domains/Combat/Weapon/McpWeapon.h"
#include "Domains/Combat/Weapon/McpWeaponVars.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "GameFramework/Actor.h"
#include "UObject/Script.h"

namespace McpWeapon {
namespace {
template <typename TProp, typename TValue> void Put(AActor &Pawn, const TCHAR *Name, TValue Value) {
  if (const TProp *P = CastField<TProp>(Pawn.GetClass()->FindPropertyByName(Name))) {
    P->SetPropertyValue_InContainer(&Pawn, Value);
  }
}
} // namespace

FState ReadState(const AActor &Pawn) {
  const McpRecipeSteps::FVars V(*Pawn.GetClass(), &Pawn);
  FState S;
  V.Scalar(Vars::Cooldown, S.Cooldown);
  V.Scalar(Vars::Spread, S.Spread);
  V.Scalar(Vars::RecoilPitch, S.RecoilPitch);
  V.Scalar(Vars::RecoilYaw, S.RecoilYaw);
  V.Scalar(Vars::Ammo, S.Ammo);
  V.Scalar(Vars::Reload, S.Reload);
  V.Scalar(Vars::Shot, S.Shot);
  V.Scalar(Vars::BurstLeft, S.Burst);
  V.Scalar(Vars::Since, S.Since);
  V.Scalar(Vars::Shots, S.Shots);
  V.Scalar(Vars::Held, S.bHeld);
  return S;
}

void WriteState(AActor &Pawn, const FState &S) {
  for (const TPair<const TCHAR *, double> &Each : TArray<TPair<const TCHAR *, double>>{
           {Vars::Cooldown, S.Cooldown}, {Vars::Spread, S.Spread}, {Vars::RecoilPitch, S.RecoilPitch}, {Vars::RecoilYaw, S.RecoilYaw},
           {Vars::AppliedPitch, S.RecoilPitch}, {Vars::AppliedYaw, S.RecoilYaw}}) {
    Put<FDoubleProperty>(Pawn, Each.Key, Each.Value);
  }
  for (const TPair<const TCHAR *, int32> &Each : TArray<TPair<const TCHAR *, int32>>{
           {Vars::Ammo, S.Ammo}, {Vars::Reload, S.Reload}, {Vars::Shot, S.Shot}, {Vars::BurstLeft, S.Burst}, {Vars::Since, S.Since}, {Vars::Shots, S.Shots}}) {
    Put<FIntProperty>(Pawn, Each.Key, Each.Value);
  }
  Put<FBoolProperty>(Pawn, Vars::Held, S.bHeld);
}

bool Drive(AActor &Pawn, const FInput &In) {
  UFunction *Step = Pawn.FindFunction(TEXT("WeaponStep"));
  const FBoolProperty *Fire = Step ? CastField<FBoolProperty>(Step->FindPropertyByName(TEXT("Fire"))) : nullptr;
  const FBoolProperty *Reload = Step ? CastField<FBoolProperty>(Step->FindPropertyByName(TEXT("Reload"))) : nullptr;
  if (!Fire || !Reload) {
    return false;
  }
  FMcpScopedParamBlock Params(Step);
  Fire->SetPropertyValue_InContainer(Params.Data(), In.bFire);
  Reload->SetPropertyValue_InContainer(Params.Data(), In.bReload);
  FEditorScriptExecutionGuard Guard;
  Pawn.ProcessEvent(Step, Params.Data());
  return true;
}
} // namespace McpWeapon

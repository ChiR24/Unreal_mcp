// Copyright (c) 2025 EngineWire Contributors
// A compile request's companion, checked, and the companion a compiled class or a placed one holds.
#include "Domains/AI/Companion/McpCompanion.h"
#include "Domains/AI/Companion/McpCompanionVars.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"

namespace McpCompanion {
namespace {
struct FField {
  const TCHAR *Param, *Var;
  double FSpec::*Value;
  double Min, Max;
};
const FField Fields[] = {
    {TEXT("followForward"), Vars::Forward, &FSpec::Forward, -5000, 5000},      {TEXT("followRight"), Vars::Right, &FSpec::Right, -5000, 5000},
    {TEXT("arriveDistance"), Vars::Arrive, &FSpec::Arrive, 1, 5000},           {TEXT("runDistance"), Vars::RunAt, &FSpec::RunAt, 1, 50000},
    {TEXT("leashDistance"), Vars::Leash, &FSpec::Leash, 1, 100000},            {TEXT("walkSpeed"), Vars::Walk, &FSpec::Walk, 1, 5000},
    {TEXT("runSpeed"), Vars::Run, &FSpec::Run, 1, 10000},                      {TEXT("clearance"), Vars::Clearance, &FSpec::Clearance, 0, 2000},
    {TEXT("idleAfterSeconds"), Vars::IdleAfter, &FSpec::IdleAfter, 0, 600},    {TEXT("wanderRadius"), Vars::WanderRadius, &FSpec::WanderRadius, 0, 10000},
    {TEXT("wanderSeconds"), Vars::WanderSeconds, &FSpec::WanderSeconds, 0.1, 600}, {TEXT("viewAngle"), Vars::ViewAngle, &FSpec::ViewAngle, 1, 360},
    {TEXT("sightRange"), Vars::SightRange, &FSpec::SightRange, 1, 1000000},    {TEXT("repathDistance"), Vars::Repath, &FSpec::Repath, 1, 10000},
    {TEXT("mountReach"), Vars::MountReach, &FSpec::MountReach, 1, 5000},       {TEXT("seatHeight"), Vars::SeatHeight, &FSpec::SeatHeight, -1000, 1000},
    {TEXT("dismountSide"), Vars::DismountSide, &FSpec::DismountSide, -2000, 2000},
};
} // namespace

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out = FSpec();
  for (const FField &F : Fields) {
    double V = 0;
    if (!Payload.IsValid() || !Payload->TryGetNumberField(F.Param, V)) {
      continue;
    }
    if (!FMath::IsFinite(V) || V < F.Min || V > F.Max) {
      OutWhy = FString::Printf(TEXT("%s %g is outside [%g, %g]"), F.Param, V, F.Min, F.Max);
      return false;
    }
    Out.*F.Value = V;
  }
  Out.bMount = GetJsonBoolField(Payload, TEXT("mount"), false);
  return CheckSpec(Out, OutWhy);
}

bool CheckSpec(const FSpec &S, FString &OutWhy) {
  const TPair<bool, FString> Checks[] = {
      {S.Arrive < S.RunAt, FString::Printf(TEXT("arriveDistance %g must be below runDistance %g"), S.Arrive, S.RunAt)},
      {S.RunAt < S.Leash, FString::Printf(TEXT("runDistance %g must be below leashDistance %g"), S.RunAt, S.Leash)},
      {S.Walk <= S.Run, FString::Printf(TEXT("walkSpeed %g must not exceed runSpeed %g"), S.Walk, S.Run)},
      {FVector2D(S.Forward, S.Right).Size() > S.Arrive, TEXT("the slot must lie further from the leader than arriveDistance")},
  };
  for (const TPair<bool, FString> &Check : Checks) {
    if (!Check.Key) {
      OutWhy = Check.Value;
      return false;
    }
  }
  return true;
}

bool ReadObject(const UClass &Class, const void *Object, FSpec &Out) {
  const McpRecipeSteps::FVars V(Class, Object);
  Out = FSpec();
  bool bAll = V.Scalar(Vars::HalfHeight, Out.HalfHeight);
  for (const FField &F : Fields) {
    bAll = V.Scalar(F.Var, Out.*F.Value) && bAll;
  }
  Out.bMount = Class.FindFunctionByName(TEXT("CompanionMount")) != nullptr;
  return bAll;
}
} // namespace McpCompanion

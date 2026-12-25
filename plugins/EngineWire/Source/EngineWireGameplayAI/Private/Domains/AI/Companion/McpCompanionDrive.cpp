// Copyright (c) 2025 EngineWire Contributors
// A spawned companion driven from C++: its compiled functions called, its state and tuning read and written through
// its variables.
#include "Domains/AI/Companion/McpCompanion.h"
#include "Domains/AI/Companion/McpCompanionVars.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "GameFramework/Actor.h"
#include "UObject/Script.h"

namespace McpCompanion {
namespace {
template <typename TProp, typename TValue> void Put(AActor &Companion, const TCHAR *Name, TValue Value) {
  if (const TProp *P = CastField<TProp>(Companion.GetClass()->FindPropertyByName(Name))) {
    P->SetPropertyValue_InContainer(&Companion, Value);
  }
}

void PutVector(AActor &Companion, const TCHAR *Name, const FVector &Value) {
  const FStructProperty *P = CastField<FStructProperty>(Companion.GetClass()->FindPropertyByName(Name));
  if (P && P->Struct == TBaseStructure<FVector>::Get()) {
    *P->ContainerPtrToValuePtr<FVector>(&Companion) = Value;
  }
}

bool GetVector(const AActor &Companion, const TCHAR *Name, FVector &Out) {
  const FStructProperty *P = CastField<FStructProperty>(Companion.GetClass()->FindPropertyByName(Name));
  if (!P || P->Struct != TBaseStructure<FVector>::Get()) {
    return false;
  }
  Out = *P->ContainerPtrToValuePtr<FVector>(&Companion);
  return true;
}

void Arg(UFunction &Fn, uint8 *Data, const TCHAR *Name, const FVector &Value) {
  if (const FStructProperty *P = CastField<FStructProperty>(Fn.FindPropertyByName(Name)); P && P->Struct == TBaseStructure<FVector>::Get()) {
    *P->ContainerPtrToValuePtr<FVector>(Data) = Value;
  }
}
void Arg(UFunction &Fn, uint8 *Data, const TCHAR *Name, double Value) {
  if (const FDoubleProperty *P = CastField<FDoubleProperty>(Fn.FindPropertyByName(Name))) {
    P->SetPropertyValue_InContainer(Data, Value);
  }
}
void Arg(UFunction &Fn, uint8 *Data, const TCHAR *Name, bool Value) {
  if (const FBoolProperty *P = CastField<FBoolProperty>(Fn.FindPropertyByName(Name))) {
    P->SetPropertyValue_InContainer(Data, Value);
  }
}

void Nothing(UFunction &, uint8 *) {}

// Fills the parameters, calls, then lets After read the outputs.
bool Call(AActor &Companion, const TCHAR *Name, TFunctionRef<void(UFunction &, uint8 *)> Fill, TFunctionRef<void(UFunction &, uint8 *)> After = Nothing) {
  UFunction *Fn = Companion.FindFunction(Name);
  if (!Fn) {
    return false;
  }
  FMcpScopedParamBlock Params(Fn);
  Fill(*Fn, Params.Data());
  FEditorScriptExecutionGuard Guarded;
  Companion.ProcessEvent(Fn, Params.Data());
  After(*Fn, Params.Data());
  return true;
}
} // namespace

FState ReadState(const AActor &Companion) {
  const McpRecipeSteps::FVars V(*Companion.GetClass(), &Companion);
  FState S;
  V.Scalar(Vars::Mode, S.Mode);
  V.Scalar(Vars::Still, S.Still);
  V.Scalar(Vars::WanderClock, S.WanderClock);
  V.Scalar(Vars::Speed, S.Speed);
  V.Scalar(Vars::Teleported, S.bTeleported);
  V.Scalar(Vars::Changed, S.bChanged);
  GetVector(Companion, Vars::Goal, S.Goal);
  return S;
}

void WriteState(AActor &Companion, const FState &S) {
  Put<FIntProperty>(Companion, Vars::Mode, S.Mode);
  Put<FDoubleProperty>(Companion, Vars::Still, S.Still);
  Put<FDoubleProperty>(Companion, Vars::WanderClock, S.WanderClock);
  Put<FDoubleProperty>(Companion, Vars::Speed, S.Speed);
  Put<FBoolProperty>(Companion, Vars::Teleported, S.bTeleported);
  Put<FBoolProperty>(Companion, Vars::Changed, S.bChanged);
  PutVector(Companion, Vars::Goal, S.Goal);
}

void WriteSpec(AActor &Companion, const FSpec &S) {
  for (const TPair<const TCHAR *, double> &Each : TArray<TPair<const TCHAR *, double>>{
           {Vars::Forward, S.Forward}, {Vars::Right, S.Right}, {Vars::Arrive, S.Arrive}, {Vars::RunAt, S.RunAt}, {Vars::Leash, S.Leash}, {Vars::Walk, S.Walk},
           {Vars::Run, S.Run}, {Vars::Clearance, S.Clearance}, {Vars::IdleAfter, S.IdleAfter}, {Vars::WanderRadius, S.WanderRadius},
           {Vars::WanderSeconds, S.WanderSeconds}, {Vars::ViewAngle, S.ViewAngle}, {Vars::SightRange, S.SightRange}, {Vars::Repath, S.Repath},
           {Vars::HalfHeight, S.HalfHeight}, {Vars::MountReach, S.MountReach}, {Vars::SeatHeight, S.SeatHeight}, {Vars::DismountSide, S.DismountSide}}) {
    Put<FDoubleProperty>(Companion, Each.Key, Each.Value);
  }
}

bool CallDecide(AActor &Companion, const FInput &In) {
  return Call(Companion, TEXT("CompanionDecide"), [&In](UFunction &Fn, uint8 *Data) {
    Arg(Fn, Data, TEXT("Here"), In.Here);
    Arg(Fn, Data, TEXT("LeaderAt"), In.LeaderAt);
    Arg(Fn, Data, TEXT("Wander"), In.Wander);
    Arg(Fn, Data, TEXT("LeaderYaw"), In.LeaderYaw);
    Arg(Fn, Data, TEXT("LeaderSpeed"), In.LeaderSpeed);
    Arg(Fn, Data, TEXT("SeenHere"), In.bSeenHere);
    Arg(Fn, Data, TEXT("SeenSlot"), In.bSeenSlot);
  });
}

bool CallSeen(AActor &Companion, const FVector &Point, const FVector &Eye, const FVector &Forward, bool &OutSeen) {
  const McpRecipeSteps::FVars V(*Companion.GetClass(), &Companion);
  return Call(Companion, TEXT("CompanionSeen"),
              [&](UFunction &Fn, uint8 *Data) {
                Arg(Fn, Data, TEXT("Point"), Point);
                Arg(Fn, Data, TEXT("Eye"), Eye);
                Arg(Fn, Data, TEXT("Forward"), Forward);
              }) &&
         V.Scalar(Vars::Seen, OutSeen);
}

bool CallSlot(AActor &Companion, const FVector &LeaderAt, double Yaw, FVector &OutSlot) {
  bool bRead = false;
  const bool bCalled = Call(
      Companion, TEXT("CompanionSlot"),
      [&](UFunction &Fn, uint8 *Data) {
        Arg(Fn, Data, TEXT("LeaderAt"), LeaderAt);
        Arg(Fn, Data, TEXT("LeaderYaw"), Yaw);
      },
      [&](UFunction &Fn, uint8 *Data) {
        if (const FStructProperty *P = CastField<FStructProperty>(Fn.FindPropertyByName(TEXT("Slot")))) {
          OutSlot = *P->ContainerPtrToValuePtr<FVector>(Data);
          bRead = true;
        }
      });
  return bCalled && bRead;
}
} // namespace McpCompanion

// Copyright (c) 2025 EngineWire Contributors
// A placed pawn's combat feel driven from C++: its compiled CombatStep called with an input, its state read and written
// through its variables (targets by their index in the list the audit keeps).
#include "Domains/Combat/Feel/McpFeel.h"
#include "Domains/Combat/Feel/McpFeelVars.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "GameFramework/Actor.h"
#include "UObject/Script.h"

namespace McpFeel {
namespace {
TArray<int32> Indices(const TArray<UObject *> &Objects, const TArray<AActor *> &Targets) {
  TArray<int32> Out;
  for (UObject *Object : Objects) {
    // An actor outside the list reads as -1, which no model index equals.
    Out.Add(Targets.IndexOfByKey(Cast<AActor>(Object)));
  }
  return Out;
}

template <typename TProp, typename TValue> void Put(AActor &Pawn, const TCHAR *Name, TValue Value) {
  if (const TProp *P = CastField<TProp>(Pawn.GetClass()->FindPropertyByName(Name))) {
    P->SetPropertyValue_InContainer(&Pawn, Value);
  }
}

void PutActors(AActor &Pawn, const TCHAR *Name, const TArray<int32> &Which, const TArray<AActor *> &Targets) {
  const FArrayProperty *P = CastField<FArrayProperty>(Pawn.GetClass()->FindPropertyByName(Name));
  const FObjectPropertyBase *Inner = P ? CastField<FObjectPropertyBase>(P->Inner) : nullptr;
  if (!Inner) {
    return;
  }
  FScriptArrayHelper Array(P, P->ContainerPtrToValuePtr<void>(&Pawn));
  Array.Resize(Which.Num());
  for (int32 I = 0; I < Which.Num(); ++I) {
    Inner->SetObjectPropertyValue(Array.GetRawPtr(I), Targets.IsValidIndex(Which[I]) ? Targets[Which[I]] : nullptr);
  }
}
} // namespace

FState ReadState(const AActor &Pawn, const TArray<AActor *> &Targets) {
  const McpRecipeSteps::FVars V(*Pawn.GetClass(), &Pawn);
  FState S;
  V.Scalar(Vars::Move, S.Move);
  V.Scalar(Vars::Frame, S.Frame);
  V.Scalar(Vars::Buffered, S.Buffered);
  V.Scalar(Vars::BufferAge, S.BufferAge);
  V.Scalar(Vars::Freeze, S.Freeze);
  V.Scalar(Vars::Hits, S.Hits);
  V.Scalar(Vars::Trauma, S.Trauma);
  S.HitThisSwing = Indices(V.Objects(Vars::HitThisSwing), Targets);
  S.Frozen = Indices(V.Objects(Vars::Frozen), Targets);
  return S;
}

void WriteState(AActor &Pawn, const FState &S, const TArray<AActor *> &Targets) {
  for (const TPair<const TCHAR *, int32> &Each : TArray<TPair<const TCHAR *, int32>>{{Vars::Move, S.Move}, {Vars::Frame, S.Frame}, {Vars::Buffered, S.Buffered},
                                                                                  {Vars::BufferAge, S.BufferAge}, {Vars::Freeze, S.Freeze}, {Vars::Hits, S.Hits},
                                                                                  {Vars::Pending, INDEX_NONE}}) {
    Put<FIntProperty>(Pawn, Each.Key, Each.Value);
  }
  Put<FDoubleProperty>(Pawn, Vars::Trauma, S.Trauma);
  PutActors(Pawn, Vars::HitThisSwing, S.HitThisSwing, Targets);
  PutActors(Pawn, Vars::Frozen, S.Frozen, Targets);
  PutActors(Pawn, Vars::NewHits, {}, Targets);
  double Slow = 1.0;
  McpRecipeSteps::FVars(*Pawn.GetClass(), &Pawn).Scalar(Vars::FreezeDilation, Slow);
  Pawn.CustomTimeDilation = S.Freeze > 0 ? Slow : 1.0f;
  for (int32 I = 0; I < Targets.Num(); ++I) {
    Targets[I]->CustomTimeDilation = S.Frozen.Contains(I) ? Slow : 1.0f;
  }
}

bool Drive(AActor &Pawn, int32 Input) {
  UFunction *Step = Pawn.FindFunction(TEXT("CombatStep"));
  const FIntProperty *In = Step ? CastField<FIntProperty>(Step->FindPropertyByName(TEXT("Input"))) : nullptr;
  if (!In) {
    return false;
  }
  FMcpScopedParamBlock Params(Step);
  In->SetPropertyValue_InContainer(Params.Data(), Input);
  FEditorScriptExecutionGuard Guard;
  Pawn.ProcessEvent(Step, Params.Data());
  return true;
}
} // namespace McpFeel

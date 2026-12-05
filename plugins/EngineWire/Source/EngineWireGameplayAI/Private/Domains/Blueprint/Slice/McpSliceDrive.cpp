// Copyright (c) 2025 EngineWire Contributors
// The placed director driven from C++: its compiled DirectorStep called at a location, its state read and written
// through its variables, and the actors it hides put back.
#include "Domains/Blueprint/Slice/McpSlice.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "GameFramework/Actor.h"
#include "UObject/Script.h"
#include "UObject/UnrealType.h"

namespace McpSlice {
namespace {
const TCHAR *const FlagNames[] = {TEXT("Taken"), TEXT("Opened"), TEXT("Reached"), TEXT("Got")};

int32 IntOf(const AActor &Director, const FString &Name) {
  const FIntProperty *P = CastField<FIntProperty>(Director.GetClass()->FindPropertyByName(*Name));
  return P ? P->GetPropertyValue_InContainer(&Director) : 0;
}

bool BoolOf(const AActor &Director, const FString &Name) {
  const FBoolProperty *P = CastField<FBoolProperty>(Director.GetClass()->FindPropertyByName(*Name));
  return P && P->GetPropertyValue_InContainer(&Director);
}

void SetInt(AActor &Director, const FString &Name, int32 Value) {
  if (const FIntProperty *P = CastField<FIntProperty>(Director.GetClass()->FindPropertyByName(*Name))) {
    P->SetPropertyValue_InContainer(&Director, Value);
  }
}

void SetBool(AActor &Director, const FString &Name, bool bValue) {
  if (const FBoolProperty *P = CastField<FBoolProperty>(Director.GetClass()->FindPropertyByName(*Name))) {
    P->SetPropertyValue_InContainer(&Director, bValue);
  }
}

TArray<bool> *FlagsOf(FState &State, int32 Kind) {
  TArray<bool> *All[] = {&State.Taken, &State.Opened, &State.Reached, &State.Got};
  return All[Kind];
}
} // namespace

FState ReadState(const FSpec &Spec, const AActor &Director) {
  FState S = Initial(Spec);
  for (int32 T = 0; T < S.Held.Num(); ++T) {
    S.Held[T] = IntOf(Director, FString::Printf(TEXT("Held%d"), T));
  }
  for (int32 K = 0; K < 4; ++K) {
    TArray<bool> &Into = *FlagsOf(S, K);
    for (int32 I = 0; I < Into.Num(); ++I) {
      Into[I] = BoolOf(Director, FString::Printf(TEXT("%s%d"), FlagNames[K], I));
    }
  }
  S.Score = IntOf(Director, TEXT("Score"));
  S.bWon = BoolOf(Director, TEXT("Won"));
  return S;
}

void WriteState(const FSpec &Spec, const FState &State, AActor &Director) {
  FState S = State;
  for (int32 T = 0; T < Spec.Types.Num(); ++T) {
    SetInt(Director, FString::Printf(TEXT("Held%d"), T), S.Held.IsValidIndex(T) ? S.Held[T] : 0);
  }
  for (int32 K = 0; K < 4; ++K) {
    const TArray<bool> &From = *FlagsOf(S, K);
    for (int32 I = 0; I < From.Num(); ++I) {
      SetBool(Director, FString::Printf(TEXT("%s%d"), FlagNames[K], I), From[I]);
    }
  }
  SetInt(Director, TEXT("Score"), S.Score);
  SetBool(Director, TEXT("Won"), S.bWon);
  SetBool(Director, TEXT("Done"), false);
}

bool Drive(AActor &Director, const FVector &At) {
  UFunction *Step = Director.FindFunction(TEXT("DirectorStep"));
  const FStructProperty *Where = Step ? CastField<FStructProperty>(Step->FindPropertyByName(TEXT("At"))) : nullptr;
  if (!Where || Where->Struct != TBaseStructure<FVector>::Get()) {
    return false;
  }
  FMcpScopedParamBlock Params(Step);
  *Where->ContainerPtrToValuePtr<FVector>(Params.Data()) = At;
  FEditorScriptExecutionGuard Guard;
  Director.ProcessEvent(Step, Params.Data());
  return true;
}

FSnapshot Snap(const FSpec &Spec) {
  FSnapshot Out;
  for (const TArray<FEntity> *Entities : {&Spec.Keys, &Spec.Locks, &Spec.Goals, &Spec.Treasures}) {
    for (const FEntity &E : *Entities) {
      if (E.Actor && !Out.Actors.Contains(E.Actor)) {
        Out.Actors.Add(E.Actor);
        Out.Hidden.Add(E.Actor->IsHidden());
        Out.Colliding.Add(E.Actor->GetActorEnableCollision());
      }
    }
  }
  return Out;
}

void Restore(const FSnapshot &Snapshot) {
  for (int32 I = 0; I < Snapshot.Actors.Num(); ++I) {
    AActor *Actor = Snapshot.Actors[I];
    if (Actor->IsHidden() != Snapshot.Hidden[I]) {
      Actor->SetActorHiddenInGame(Snapshot.Hidden[I]);
    }
    if (Actor->GetActorEnableCollision() != Snapshot.Colliding[I]) {
      Actor->SetActorEnableCollision(Snapshot.Colliding[I]);
    }
  }
}
} // namespace McpSlice

// Copyright (c) 2025 EngineWire Contributors
// The slice's level checked by verify_lock_and_key (off the game thread, McpLevelLocks::VerifyLater): every goal and treasure reached in every order of play, with the
// player's own movement over the level's collision, and the shortest play that does it.
#include "Domains/AI/LockKey/McpLevelLocks.h"
#include "Domains/AI/Reach/McpReachGraph.h"
#include "Domains/Blueprint/Slice/McpSlice.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Components/CapsuleComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"

namespace McpSlice {
FVector CentreOf(const AActor *Actor) {
  FVector Origin = FVector::ZeroVector, Extent;
  if (Actor) {
    Actor->GetActorBounds(false, Origin, Extent);
  }
  return Origin;
}

TSharedPtr<FJsonObject> LevelAsk(const FSpec &Spec, const TSharedPtr<FJsonObject> &Payload) {
  const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
  TArray<TSharedPtr<FJsonValue>> Locks, Keys, Goals;
  for (const FEntity &E : Spec.Locks) {
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("actor"), E.Name);
    Row->SetStringField(TEXT("key"), Spec.Types[E.Type]);
    Row->SetBoolField(TEXT("consumesKey"), E.bConsumes);
    Locks.Add(MakeShared<FJsonValueObject>(Row));
  }
  for (const FEntity &E : Spec.Keys) {
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("actor"), E.Name);
    Row->SetStringField(TEXT("key"), Spec.Types[E.Type]);
    Keys.Add(MakeShared<FJsonValueObject>(Row));
  }
  for (const TArray<FEntity> *Entities : {&Spec.Goals, &Spec.Treasures}) {
    for (const FEntity &E : *Entities) {
      Goals.Add(MakeShared<FJsonValueString>(E.Name));
    }
  }
  Ask->SetArrayField(TEXT("locks"), Locks);
  Ask->SetArrayField(TEXT("keys"), Keys);
  Ask->SetArrayField(TEXT("goals"), Goals);
  for (const TCHAR *Field : {TEXT("startActor"), TEXT("pawnClass"), TEXT("maxStates"), TEXT("budgetMs"), TEXT("maxCells")}) {
    if (const TSharedPtr<FJsonValue> Value = Payload.IsValid() ? Payload->TryGetField(Field) : nullptr) {
      Ask->SetField(Field, Value);
    }
  }
  return Ask;
}

TSharedPtr<FJsonObject> LevelRow(UWorld &World, const TSharedPtr<FJsonObject> &Payload, const McpLevelLocks::FVerified &Checked,
                                 TArray<FMove> &OutPlay, FString &OutVerdict) {
  const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
  const TSharedPtr<FJsonObject> &Result = Checked.Result;
  const FString &Message = Checked.Message;
  if (Checked.Timing) {
    Row->SetObjectField(TEXT("timing"), Checked.Timing);
  }
  if (!Checked.bOk || !Result) {
    OutVerdict = TEXT("inconclusive");
    Row->SetStringField(TEXT("verdict"), TEXT("not_run"));
    Row->SetStringField(TEXT("errorCode"), Checked.Code);
    Row->SetStringField(TEXT("message"), Message);
    return Row;
  }
  const FString Level = GetJsonStringField(Result, TEXT("verdict"));
  OutVerdict = Level == TEXT("playable") ? TEXT("pass") : Level == TEXT("inconclusive") ? TEXT("inconclusive") : TEXT("fail");
  Row->SetStringField(TEXT("verdict"), Level);
  Row->SetStringField(TEXT("message"), Message);
  for (const TCHAR *Field : {TEXT("states"), TEXT("rooms")}) {
    Row->SetNumberField(Field, GetJsonNumberField(Result, Field));
  }
  if (const TSharedPtr<FJsonValue> SoftLock = Result->TryGetField(TEXT("softLock"))) {
    Row->SetField(TEXT("softLock"), SoftLock);
  }
  // The pawn stands with its centre a capsule half height above the floor the legs name.
  FString PawnName;
  const ACharacter *Pawn = McpReachDetail::PawnDefaults(&World, Payload, PawnName);
  const double HalfHeight = Pawn && Pawn->GetCapsuleComponent() ? Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 88.0;
  const TArray<TSharedPtr<FJsonValue>> *Witness = nullptr;
  TArray<TSharedPtr<FJsonValue>> Steps;
  if (Result->TryGetArrayField(TEXT("witness"), Witness)) {
    for (const TSharedPtr<FJsonValue> &Value : *Witness) {
      const TSharedPtr<FJsonObject> Step = Value.IsValid() ? Value->AsObject() : nullptr;
      const TSharedPtr<FJsonObject> *Leg = nullptr, *Goal = nullptr;
      if (!Step || !Step->TryGetObjectField(TEXT("playtest"), Leg) || !(*Leg)->TryGetObjectField(TEXT("goal"), Goal)) {
        continue;
      }
      FMove &Move = OutPlay.AddDefaulted_GetRef();
      Move.Do = GetJsonStringField(Step, TEXT("do"));
      Move.Actor = GetJsonStringField(Step, TEXT("actor"));
      Move.At = FVector(GetJsonNumberField(*Goal, TEXT("x")), GetJsonNumberField(*Goal, TEXT("y")), GetJsonNumberField(*Goal, TEXT("z")) + HalfHeight);
      Steps.Add(MakeShared<FJsonValueString>(GetJsonStringField(Step, TEXT("text"))));
    }
  }
  Row->SetArrayField(TEXT("play"), Steps);
  return Row;
}
} // namespace McpSlice

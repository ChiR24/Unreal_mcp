// Copyright (c) 2025 EngineWire Contributors
// What a vertical slice is made of, read from the level: verify_lock_and_key's locks, keys and goals, the treasures,
// and the director's options; and what a location touches, as the director's SliceNear decides it.
#include "Domains/AI/LockKey/McpLevelLocks.h"
#include "Domains/Blueprint/Slice/McpSlice.h"
#include "Domains/Blueprint/Slice/McpSlicePlace.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"

namespace McpSlice {
namespace {
// The level's own (mutable) actor behind a spec entry: the director hides and moves what it takes. McpLevelLocks reads
// the level through const pointers to actors of this world, so the const is only that reader's: cast away here.
AActor *Own(UWorld &World, const AActor *Actor) { return IsValid(Actor) && Actor->GetWorld() == &World ? const_cast<AActor *>(Actor) : nullptr; }

int32 TypeOf(FSpec &Spec, const FString &Key) {
  const int32 Found = Spec.Types.IndexOfByPredicate([&Key](const FString &Type) { return Type.Equals(Key, ESearchCase::IgnoreCase); });
  return Found != INDEX_NONE ? Found : Spec.Types.Add(Key);
}

bool Treasures(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  const TArray<TSharedPtr<FJsonValue>> *Names = nullptr;
  if (Payload->TryGetArrayField(TEXT("treasures"), Names)) {
    for (const TSharedPtr<FJsonValue> &Value : *Names) {
      const FString Name = Value.IsValid() ? Value->AsString() : FString();
      AActor *Actor = FindActorByNameInWorldForMcp(&World, Name, true);
      if (!Actor) {
        OutWhy = FString::Printf(TEXT("treasures: no actor named %s"), *Name);
        return false;
      }
      Out.Treasures.Add({Actor, Actor->GetActorLabel()});
    }
  }
  for (TActorIterator<AActor> It(&World); It; ++It) {
    const bool bTagged = It->Tags.ContainsByPredicate([](const FName &Tag) { return Tag.ToString().Equals(TEXT("mcp.treasure"), ESearchCase::IgnoreCase); });
    if (bTagged && !Out.Treasures.ContainsByPredicate([&It](const FEntity &E) { return E.Actor == *It; })) {
      Out.Treasures.Add({*It, It->GetActorLabel()});
    }
  }
  return true;
}
} // namespace

bool ReadSpec(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy, FString &OutCode) {
  McpLevelLocks::FSpec Level;
  OutCode = TEXT("INVALID_ARGUMENT");
  if (!McpLevelLocks::ReadSpec(&World, Payload, Level, OutWhy) || !Treasures(World, Payload, Out, OutWhy)) {
    OutCode = OutWhy.Contains(TEXT("no actor"), ESearchCase::IgnoreCase) || OutWhy.Contains(TEXT("not found"), ESearchCase::IgnoreCase) ? TEXT("ACTOR_NOT_FOUND") : OutCode;
    return false;
  }
  for (const McpLevelLocks::FKeySpec &Key : Level.Keys) {
    Out.Keys.Add({Own(World, Key.Actor), Key.Name, TypeOf(Out, Key.Key)});
  }
  for (const McpLevelLocks::FLockSpec &Lock : Level.Locks) {
    Out.Locks.Add({Own(World, Lock.Actor), Lock.Name, TypeOf(Out, Lock.Key), Lock.bConsumesKey});
  }
  for (const McpLevelLocks::FGoalSpec &Goal : Level.Goals) {
    Out.Goals.Add({Own(World, Goal.Actor), Goal.Name});
  }
  if (Out.Num() > 64) {
    OutWhy = FString::Printf(TEXT("A slice drives at most 64 keys, doors, goals and treasures; the level gives %d"), Out.Num());
    return false;
  }
  Out.bRequireTreasures = GetJsonBoolField(Payload, TEXT("requireTreasures"), false);
  Out.Reach = FMath::Clamp(GetJsonNumberField(Payload, TEXT("reach"), Out.Reach), 10.0, 1000.0);
  Out.TimeLimit = FMath::Clamp(GetJsonNumberField(Payload, TEXT("timeLimit"), 0.0), 0.0, 86400.0);
  Out.NextLevel = GetJsonStringField(Payload, TEXT("nextLevel"), TEXT(""));
  return true;
}

bool Near(const AActor *Actor, const FVector &At, double Reach) {
  if (!Actor) {
    return false;
  }
  FVector Origin, Extent;
  Actor->GetActorBounds(false, Origin, Extent);
  return FBox(Origin - Extent - FVector(Reach), Origin + Extent + FVector(Reach)).IsInsideOrOn(At);
}

FTouch TouchAt(const FSpec &Spec, const FVector &At) {
  FTouch Touch;
  for (const FEntity &E : Spec.Keys) {
    Touch.Keys.Add(Near(E.Actor, At, Spec.Reach));
  }
  for (const FEntity &E : Spec.Locks) {
    Touch.Locks.Add(Near(E.Actor, At, Spec.Reach));
  }
  for (const FEntity &E : Spec.Goals) {
    Touch.Goals.Add(Near(E.Actor, At, Spec.Reach));
  }
  for (const FEntity &E : Spec.Treasures) {
    Touch.Treasures.Add(Near(E.Actor, At, Spec.Reach));
  }
  return Touch;
}

FString Slot(EKindOf Kind, int32 Index) {
  const TCHAR *Name = Kind == EKindOf::Key ? TEXT("Key") : Kind == EKindOf::Lock ? TEXT("Lock") : Kind == EKindOf::Goal ? TEXT("Goal") : TEXT("Treasure");
  return FString::Printf(TEXT("%s%d"), Name, Index);
}
bool ReadSolver(const TSharedPtr<FJsonObject> &Place, FPlaceJob &Job, FString &OutWhy) {
  double Spacing = 200.0, Budget = 8.0, Seed = 1.0;
  Place->TryGetNumberField(TEXT("spacingCm"), Spacing);
  Place->TryGetNumberField(TEXT("budgetSeconds"), Budget);
  Place->TryGetNumberField(TEXT("seed"), Seed);
  // The spacing is laid in whole centimetres; a wider one than a kilometre spaces nothing a level holds.
  if (!(Spacing >= 0.0 && Spacing <= 100000.0) || !(Budget >= 0.5 && Budget <= 60.0) || !FMath::IsFinite(Seed) || Seed != FMath::RoundToDouble(Seed) || Seed < MIN_int32 ||
      Seed > MAX_int32) {
    OutWhy = TEXT("place.spacingCm is 0-100000 cm, place.budgetSeconds 0.5-60 and place.seed a 32-bit whole number.");
    return false;
  }
  Job.Spacing = Spacing;
  Job.Budget = Budget;
  Job.Seed = static_cast<int32>(Seed);
  return true;
}
} // namespace McpSlice

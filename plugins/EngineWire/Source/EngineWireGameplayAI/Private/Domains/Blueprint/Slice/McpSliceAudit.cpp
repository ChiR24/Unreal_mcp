// Copyright (c) 2025 EngineWire Contributors
// audit_vertical_slice: a compiled director judged as it stands. Its spec comes from the class (SliceSpec). Rules:
// slots (the placed director holds each actor the spec names), wiring (DirectorStep and the SliceTick timer event are
// compiled), level (verify_lock_and_key: every goal and treasure reached in every order of play), reach (along the
// level's witness, each key is taken and each door opened from where the player stands), wins (the witness ends in the
// win), conformance (the compiled DirectorStep holds McpSlice::Step's state after every touch: the witness, each door
// tried before its key, and seeded random orders) and restored (every actor and the director put back).
#include "Domains/Blueprint/Slice/McpSlice.h"
#include "Domains/AI/LockKey/McpLevelLocks.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Foundation/Blueprint/McpAuditPreview.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "Math/RandomStream.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace McpSlice {
namespace {
using FJudge = FMcpRuleJudge;

// The actors the spec names: from the director's slots when it is placed (each held to the actor of that name).
void Resolve(UWorld &World, FSpec &Spec, const AActor *Director, FJudge &Judge) {
  const TPair<EKindOf, TArray<FEntity> *> Kinds[] = {{EKindOf::Key, &Spec.Keys}, {EKindOf::Lock, &Spec.Locks}, {EKindOf::Goal, &Spec.Goals}, {EKindOf::Treasure, &Spec.Treasures}};
  for (const TPair<EKindOf, TArray<FEntity> *> &Kind : Kinds) {
    for (int32 I = 0; I < Kind.Value->Num(); ++I) {
      FEntity &E = (*Kind.Value)[I];
      AActor *ByName = FindActorByNameInWorldForMcp(&World, E.Name, true);
      const FString Name = Slot(Kind.Key, I);
      const FObjectProperty *Held = Director ? CastField<FObjectProperty>(Director->GetClass()->FindPropertyByName(*Name)) : nullptr;
      AActor *InSlot = Held ? Cast<AActor>(Held->GetObjectPropertyValue_InContainer(Director)) : nullptr;
      if (Director) {
        Judge(TEXT("slots"), InSlot && InSlot == ByName, FString::Printf(TEXT("%s on the director is %s, not %s"), *Name, *GetNameSafe(InSlot), *E.Name));
      }
      E.Actor = InSlot ? InSlot : ByName;
    }
  }
}

int32 Named(const TArray<FEntity> &Entities, const FString &Name) {
  return Entities.IndexOfByPredicate([&Name](const FEntity &E) { return E.Name == Name; });
}

// One audit while its level is checked off the game thread.
struct FAudit {
  FSpec Spec;
  FJudge Judge;
  TWeakObjectPtr<UWorld> World;
  TWeakObjectPtr<AActor> Director;
  bool bDirector = false;
  TArray<TWeakObjectPtr<AActor>> Actors; // the slice's, as resolved
};

// The proof once the level is checked: the level's rule, then the director driven along its play and held to the model.
TSharedPtr<FJsonObject> Finish(UWorld &World, FAudit &Job, const TSharedPtr<FJsonObject> &Payload, const McpLevelLocks::FVerified &Checked) {
  FSpec Spec = Job.Spec;
  FJudge &Judge = Job.Judge;
  AActor *Director = Job.bDirector ? Job.Director.Get() : nullptr;
  TArray<FMove> Play;
  FString Level;
  const TSharedPtr<FJsonObject> LevelCheck = LevelRow(World, Payload, Checked, Play, Level);
  Judge(TEXT("level"), Level != TEXT("fail"), FString::Printf(TEXT("the level: %s"), *GetJsonStringField(LevelCheck, TEXT("message"))));

  int32 Runs = 0, Touches = 0;
  FMcpAuditPreview Preview;
  const FString OriginalLabel = Director ? Director->GetActorLabel() : FString();
  if (Director) {
    Director = Preview.Actor(Director);
    const TPair<EKindOf, TArray<FEntity>*> Groups[] = {{EKindOf::Key, &Spec.Keys}, {EKindOf::Lock, &Spec.Locks}, {EKindOf::Goal, &Spec.Goals}, {EKindOf::Treasure, &Spec.Treasures}};
    for (const auto& Group : Groups) {
      for (int32 I = 0; I < Group.Value->Num(); ++I) {
        FEntity& Entity = (*Group.Value)[I];
        Entity.Actor = Cast<AActor>(Preview.Bind(Director, Slot(Group.Key, I), Entity.Actor));
        if (!Entity.Actor) Director = nullptr;
      }
    }
    Judge(TEXT("slots"), Director != nullptr, TEXT("Cannot isolate every director slot"));
  }
  if (Director) {
    const FState Before = ReadState(Spec, *Director);
    const FSnapshot Snapshot = Snap(Spec);
    // One order of touches from the start: the director held to the model after each.
    auto Run = [&](const FString &Label, const TArray<FVector> &Points, TFunctionRef<void(int32, const FState &)> After) {
      Restore(Snapshot);
      WriteState(Spec, Initial(Spec), *Director);
      FState Model = Initial(Spec);
      ++Runs;
      for (int32 I = 0; I < Points.Num(); ++I) {
        const bool bDriven = Drive(*Director, Points[I]);
        Step(Spec, TouchAt(Spec, Points[I]), Model);
        FString Why;
        ++Touches;
        const bool bSame = bDriven && Same(Spec, Model, ReadState(Spec, *Director), Why);
        Judge(TEXT("conformance"), bSame, FString::Printf(TEXT("%s, touch %d: %s"), *Label, I + 1, bDriven ? *Why : TEXT("DirectorStep did not run")));
        After(I, Model);
        if (!bSame) {
          return;
        }
      }
    };
    if (Level != TEXT("inconclusive")) {
      TArray<FVector> Points;
      for (const FMove &Move : Play) {
        Points.Add(Move.At);
      }
      // The level proves every goal and treasure reached on the way: the play ends by touching each.
      for (const TArray<FEntity> *Ends : {&Spec.Treasures, &Spec.Goals}) {
        for (const FEntity &E : *Ends) {
          Points.Add(CentreOf(E.Actor));
        }
      }
      bool bWon = false;
      Run(TEXT("the level's play"), Points, [&](int32 I, const FState &Model) {
        const FMove *Move = Play.IsValidIndex(I) ? &Play[I] : nullptr;
        const int32 Key = Move && Move->Do == TEXT("take") ? Named(Spec.Keys, Move->Actor) : INDEX_NONE;
        const int32 Lock = Move && Move->Do == TEXT("open") ? Named(Spec.Locks, Move->Actor) : INDEX_NONE;
        if (Key != INDEX_NONE || Lock != INDEX_NONE) {
          Judge(TEXT("reach"), Key != INDEX_NONE ? Model.Taken[Key] : Model.Opened[Lock],
                FString::Printf(TEXT("%s is out of reach (%.0f cm) from where the player stands to %s it"), *Move->Actor, Spec.Reach, *Move->Do));
        }
        bWon = Model.bWon;
      });
      Judge(TEXT("wins"), Level != TEXT("pass") || bWon, TEXT("the level's play reaches every goal but the director does not win"));
    }
    for (int32 I = 0; I < Spec.Locks.Num(); ++I) {
      Run(FString::Printf(TEXT("%s before its key"), *Spec.Locks[I].Name), {CentreOf(Spec.Locks[I].Actor)}, [](int32, const FState &) {});
    }
    TArray<FVector> All;
    for (const TArray<FEntity> *Entities : {&Spec.Keys, &Spec.Treasures, &Spec.Locks, &Spec.Goals}) {
      for (const FEntity &E : *Entities) {
        All.Add(CentreOf(E.Actor));
      }
    }
    FRandomStream Random(20261123);
    for (int32 R = 0; R < 12; ++R) {
      for (int32 I = All.Num() - 1; I > 0; --I) {
        All.Swap(I, Random.RandRange(0, I));
      }
      Run(FString::Printf(TEXT("random order %d"), R + 1), All, [](int32, const FState &) {});
    }
    Restore(Snapshot);
    WriteState(Spec, Before, *Director);
    bool bBack = true;
    for (int32 I = 0; I < Snapshot.Actors.Num(); ++I) {
      bBack = bBack && Snapshot.Actors[I]->IsHidden() == Snapshot.Hidden[I] && Snapshot.Actors[I]->GetActorEnableCollision() == Snapshot.Colliding[I];
    }
    FString Why;
    Judge(TEXT("restored"), bBack && Same(Spec, Before, ReadState(Spec, *Director), Why), Why.IsEmpty() ? TEXT("an actor was left hidden or without collision") : Why);

  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  const FString Verdict = Judge.Failed() > 0 ? TEXT("fail") : (!Director || Level == TEXT("inconclusive")) ? TEXT("inconclusive") : TEXT("pass");
  Out->SetStringField(TEXT("verdict"), Verdict);
  Out->SetStringField(TEXT("director"), OriginalLabel);
  Out->SetBoolField(TEXT("isolated"), true);
  Out->SetNumberField(TEXT("keys"), Spec.Keys.Num());
  Out->SetNumberField(TEXT("doors"), Spec.Locks.Num());
  Out->SetNumberField(TEXT("goals"), Spec.Goals.Num());
  Out->SetNumberField(TEXT("treasures"), Spec.Treasures.Num());
  Out->SetNumberField(TEXT("runs"), Runs);
  Out->SetNumberField(TEXT("touches"), Touches);
  Judge.WriteInto(Out, {TEXT("slots"), TEXT("wiring"), TEXT("level"), TEXT("reach"), TEXT("wins"), TEXT("conformance"), TEXT("restored")});
  Out->SetObjectField(TEXT("level"), LevelCheck);
  return Out;
}
} // namespace

void AuditLater(const McpAnytime::FCall &Call, UWorld &World, UBlueprint &Blueprint, AActor *Director, const TSharedPtr<FJsonObject> &Payload, FAudited Done) {
  UClass *Class = Blueprint.GeneratedClass;
  const FStrProperty *Stored = Class ? CastField<FStrProperty>(Class->FindPropertyByName(TEXT("SliceSpec"))) : nullptr;
  const TSharedRef<FAudit> Job = MakeShared<FAudit>();
  FSpec &Spec = Job->Spec;
  FString Why;
  if (!Stored || !Parse(Stored->GetPropertyValue_InContainer(Class->GetDefaultObject()), Spec, Why)) {
    Done(nullptr, Stored ? Why : FString::Printf(TEXT("%s is no vertical slice director: compile_vertical_slice writes one"), *Blueprint.GetName()), TEXT("NOT_A_SLICE"));
    return;
  }
  for (TActorIterator<AActor> It(&World, Class); It && !Director; ++It) {
    Director = McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) ? *It : nullptr;
  }
  FJudge &Judge = Job->Judge;
  Resolve(World, Spec, Director, Judge);
  bool bTimer = false;
  for (const UEdGraph *Graph : Blueprint.UbergraphPages) {
    for (const UEdGraphNode *Node : Graph ? Graph->Nodes : TArray<UEdGraphNode *>()) {
      const UK2Node_CallFunction *Timer = Cast<UK2Node_CallFunction>(Node);
      bTimer = bTimer || (Timer && Timer->GetFunctionName() == TEXT("K2_SetTimerDelegate"));
    }
  }
  Judge(TEXT("wiring"), bTimer && Class->FindFunctionByName(TEXT("DirectorStep")) && Class->FindFunctionByName(TEXT("SliceTick")),
        TEXT("DirectorStep, the SliceTick event or the timer that runs it is missing"));
  // The level is checked off the game thread; the director is driven back on it, once every actor is still there.
  Job->World = &World;
  Job->Director = Director;
  Job->bDirector = Director != nullptr;
  for (const TArray<FEntity> *Entities : {&Spec.Keys, &Spec.Locks, &Spec.Goals, &Spec.Treasures}) {
    for (const FEntity &E : *Entities) {
      Job->Actors.Add(E.Actor);
    }
  }
  McpLevelLocks::VerifyLater(Call, LevelAsk(Spec, Payload), [Job, Payload, Done](McpLevelLocks::FVerified &Checked) {
    UWorld *World = Job->World.Get();
    if (!World || Job->Director.IsStale() || Job->Actors.ContainsByPredicate([](const TWeakObjectPtr<AActor> &A) { return A.IsStale(); })) {
      Done(nullptr, TEXT("An actor of the slice, its director or the level went while the level was checked: audit it again."), TEXT("CONFLICT"));
      return;
    }
    Done(Finish(*World, *Job, Payload, Checked), FString(), FString());
  });
}

} // namespace McpSlice

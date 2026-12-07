// Copyright (c) 2025 EngineWire Contributors
// audit_combat_feel: a compiled moveset judged as it stands. The moveset comes from the class's variables (so edited
// defaults are what is judged). Rules: frames, chains, hitstop, buffer, shake (McpFeelRules.cpp); wiring (CombatStep,
// its helpers, the CombatTick timer and every input's binding are compiled); reach (each move, played from idle along
// its shortest combo, strikes a target in front of it at half its range); team (with a team variable, that swing passes by
// an ally of the pawn's side standing where the rival it strikes stands); conformance (a probe of the class, placed
// out of the level's way with targets round it, has its compiled CombatStep held to McpFeel::Step after every frame:
// state, who the swing hit, and every time dilation of the hit pause; along each move's combo, each input pressed at
// every frame of each move's window and around it, mashing, and seeded random play); restored (the probe and its
// targets gone, every other target's time dilation and the level's dirty flag as they were).
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Combat/Feel/McpFeelRules.h"
#include "Domains/Combat/Feel/McpFeelVars.h"

#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/LevelBounds.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "Math/RandomStream.h"
#include "UObject/Package.h"

namespace McpFeel {
namespace {
struct FHarness {
  const FSpec &Spec;
  AActor &Pawn;
  TArray<AActor *> Targets;
  TArray<TArray<int32>> Shapes; // per move, the targets in its arc
  FMcpRuleJudge &Judge;
  float Slow = 1.0f;
  int32 Runs = 0, Steps = 0;

  // One run from idle: Policy gives each frame's input from the model's state before it; false at the first frame the
  // compiled CombatStep leaves the model. After sees the model after each frame, that last one too (a swing that strikes
  // an ally leaves the model on that frame, which the team rule reads off the level).
  bool Run(const FString &Label, int32 Frames, TFunctionRef<int32(int32, const FState &)> Policy, TFunctionRef<void(const FState &)> After) {
    FState S;
    WriteState(Pawn, S, Targets);
    ++Runs;
    for (int32 F = 0; F < Frames; ++F) {
      const int32 Input = Policy(F, S);
      const bool bDriven = Drive(Pawn, Input);
      Step(Spec, Input, [this](int32 Move) { return Shapes[Move]; }, S);
      ++Steps;
      FString Why = bDriven ? FString() : TEXT("CombatStep did not run");
      bool bSame = bDriven && Same(S, ReadState(Pawn, Targets), Why);
      for (int32 T = -1; bSame && T < Targets.Num(); ++T) {
        const bool bSlowed = T < 0 ? S.Freeze > 0 : S.Frozen.Contains(T);
        const float Is = (T < 0 ? &Pawn : Targets[T])->CustomTimeDilation;
        bSame = Is == (bSlowed ? Slow : 1.0f);
        Why = bSame ? Why : FString::Printf(TEXT("%s runs at time dilation %g, the model says %g"), T < 0 ? TEXT("the pawn") : *Targets[T]->GetName(), Is, bSlowed ? Slow : 1.0f);
      }
      After(S);
      if (!bSame) {
        Judge(TEXT("conformance"), false, FString::Printf(TEXT("%s, frame %d (input %d): %s"), *Label, F + 1, Input, *Why));
        return false;
      }
    }
    Judge(TEXT("conformance"), true, FString());
    return true;
  }
};

// The presses of Way, then (once Move is under way) Input at Offset frames into it.
int32 Press(const FSpec &Spec, const FPath &Way, int32 Frame, const FState &S, int32 &Hop, int32 &Began, int32 Move, int32 Input, int32 Offset) {
  if (Frame == 0) {
    return Way.Start;
  }
  if (Way.Hops.IsValidIndex(Hop) && S.Move == Way.Hops[Hop].Key && S.Frame + 1 >= Spec.Moves[S.Move].CancelFrom) {
    return Way.Hops[Hop++].Value;
  }
  Began = Began == INDEX_NONE && S.Move == Move ? Frame : Began;
  return Began != INDEX_NONE && Input != INDEX_NONE && Frame == Began + Offset ? Input : INDEX_NONE;
}

int32 Length(const FSpec &Spec) {
  int32 N = 0;
  for (const FMove &M : Spec.Moves) {
    N += M.Total() + M.Hitstop;
  }
  return N + Spec.Buffer + 30;
}

AActor *SpawnAt(UWorld &World, UClass *Class, const FVector &At) {
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Params.ObjectFlags |= RF_Transient;
  return World.SpawnActor<AActor>(Class, At, FRotator::ZeroRotator, Params);
}

// A probe whose body's centre (CentreOf) stands at At: a root whose bounds sit off the actor's pivot is moved back by
// that offset, so each probe is where its range, height and arc edge say.
AActor *SpawnBodyAt(UWorld &World, UClass *Class, const FVector &At) {
  AActor *Actor = SpawnAt(World, Class, At);
  if (Actor) {
    Actor->SetActorLocation(At - (CentreOf(*Actor) - Actor->GetActorLocation()));
  }
  return Actor;
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> & /*Payload*/, FString &OutWhy, FString &OutCode) {
  UClass *Class = Blueprint.GeneratedClass;
  FSpec Spec;
  if (!Class || !ReadClass(*Class, Spec)) {
    OutCode = TEXT("NOT_A_COMBAT_FEEL");
    OutWhy = FString::Printf(TEXT("%s holds no combat feel: compile_combat_feel writes one"), *Blueprint.GetName());
    return nullptr;
  }
  FMcpRuleJudge Judge;
  const TArray<FPath> Ways = Paths(Spec);
  JudgeData(Spec, Ways, Judge);
  for (const TCHAR *Fn : {TEXT("CombatStep"), TEXT("FeelStart"), TEXT("FeelStrike"), TEXT("FeelUnfreeze"), TEXT("FeelInArc"), TEXT("CombatTick")}) {
    Judge(TEXT("wiring"), Class->FindFunctionByName(Fn) != nullptr, FString::Printf(TEXT("%s is not compiled"), Fn));
  }
  for (int32 I = 0; I < Spec.Keys.Num(); ++I) {
    Judge(TEXT("wiring"), McpBlueprintBehaviour::FindOwned(&Blueprint, FString::Printf(TEXT("CombatFeelInput%d"), I)).Num() > 0,
          FString::Printf(TEXT("input %d (%s) has no binding"), I, *Spec.Keys[I]));
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  const TPair<int32, int32> *Chains = Judge.Rules.Find(TEXT("chains"));
  int32 Runs = 0, Steps = 0;
  FString TeamWhy, ReachWhy; // why a rule could not be checked
  bool bTeamOpen = false;    // the team rule applies (an ally can be a target) and was not checked
  if (Chains && Chains->Value == 0 && Class->IsChildOf(APawn::StaticClass())) {
    UPackage *Package = World.PersistentLevel ? World.PersistentLevel->GetOutermost() : nullptr;
    const bool bWasDirty = Package && Package->IsDirty();
    const FBox Bounds = World.PersistentLevel ? ALevelBounds::CalculateLevelBounds(World.PersistentLevel) : FBox(ForceInit);
    const FVector Site = Bounds.IsValid ? FVector(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Max.Z + 20000.0) : FVector(0, 0, 20000.0);
    const FClassProperty *TargetProp = CastField<FClassProperty>(Class->FindPropertyByName(Vars::TargetClass));
    UClass *TargetClass = TargetProp ? Cast<UClass>(TargetProp->GetObjectPropertyValue_InContainer(Class->GetDefaultObject())) : nullptr;
    TargetClass = TargetClass ? TargetClass : APawn::StaticClass();
    // Dummies are Characters where the targets include them, else the target class itself (one under it when abstract).
    UClass *DummyClass = PlaceableOf(ACharacter::StaticClass()->IsChildOf(TargetClass) ? ACharacter::StaticClass() : TargetClass, *Class);
    AActor *Pawn = SpawnAt(World, Class, Site);
    // With a team variable, dummies of the team class are made rivals, and an ally of the pawn's side stands on the spot
    // of the rival straight ahead: of the team class when it is a target, of the target class when that is of the side.
    UClass *Side = Pawn ? TeamClassOf(Spec, *Pawn) : nullptr;
    UClass *AllyOf = !Side ? nullptr : Side->IsChildOf(TargetClass) ? Side : TargetClass->IsChildOf(Side) ? TargetClass : nullptr;
    UClass *AllyClass = PlaceableOf(AllyOf, *Class);
    static constexpr TCHAR Abstract[] = TEXT("not checked: %s is abstract and no class under it that can be placed is loaded, so no %s can stand in front");
    TeamWhy = !Side || AllyClass ? FString()
              : !AllyOf ? FString(TEXT("not checked: the target class is neither the team class nor a parent or child of it, so no target can be on the pawn's side"))
                        : FString::Printf(Abstract, *AllyOf->GetName(), TEXT("ally"));
    ReachWhy = Pawn && !DummyClass ? FString::Printf(Abstract, *TargetClass->GetName(), TEXT("target")) : FString();
    TArray<AActor *> Spawned, Inside, Allies;
    // The dummies' body (range and height reach it, not its centre), read off one placed far below the probes.
    FVector Body = FVector::ZeroVector;
    if (AActor *Sizer = Pawn && DummyClass ? SpawnAt(World, DummyClass, Site - FVector(0, 0, 10000.0)) : nullptr) {
      Body = BodyOf(*Sizer);
      Sizer->Destroy();
    }
    const double Girth = FMath::Min(Body.X, Body.Y);
    for (const FMove &M : Spec.Moves) {
      // Straight ahead at half range, just inside the arc's edge, just outside it, past the range, and above.
      const double Edge = FMath::DegreesToRadians(M.Arc / 2.0);
      const FVector Probes[] = {{M.Range * 0.5, 0, 0}, FVector(FMath::Cos(Edge - 0.035), FMath::Sin(Edge - 0.035), 0) * (M.Range + Girth - 2.0),
                                FVector(FMath::Cos(Edge + 0.035), FMath::Sin(Edge + 0.035), 0) * (M.Range * 0.5), {M.Range + Girth + 5.0, 0, 0},
                                {M.Range * 0.5, 0, M.Height + Body.Z + 5.0}};
      Inside.Add(nullptr);
      for (int32 P = 0; Pawn && DummyClass && P < UE_ARRAY_COUNT(Probes); ++P) {
        if (AActor *Dummy = SpawnBodyAt(World, DummyClass, Site + Probes[P])) {
          SetTeam(Spec, *Pawn, *Dummy, false);
          Spawned.Add(Dummy);
          Inside.Last() = P == 0 ? Dummy : Inside.Last();
        }
      }
      // Without the target straight ahead there is no reach to judge: a failed check would blame the move.
      ReachWhy = Pawn && DummyClass && !Inside.Last() ? FString::Printf(TEXT("not checked: no %s could be placed %.0f cm in front for %s"), *DummyClass->GetName(), M.Range * 0.5, *M.Name) : ReachWhy;
      // An ally where the rival straight ahead stands: the swing that strikes the rival passes it by.
      AActor *Ally = Pawn && AllyClass ? SpawnBodyAt(World, AllyClass, Site + Probes[0]) : nullptr;
      if (Ally) {
        SetTeam(Spec, *Pawn, *Ally, true);
        Spawned.Add(Ally);
      }
      Allies.Add(Ally);
    }
    // Where an ally could be a target but none stood on a move's rival spot, the team rule is open: not a pass.
    bTeamOpen = AllyOf && Allies.Contains(nullptr);
    TeamWhy = bTeamOpen && AllyClass ? FString::Printf(TEXT("not checked: an ally of %s could not be placed"), *AllyClass->GetName()) : TeamWhy;
    if (Pawn) {
      FHarness H{Spec, *Pawn, {}, {}, Judge};
      for (TActorIterator<AActor> It(&World, TargetClass); It; ++It) {
        if (*It != Pawn) {
          H.Targets.Add(*It);
        }
      }
      TArray<float> Before;
      for (AActor *T : H.Targets) {
        Before.Add(T->CustomTimeDilation);
      }
      double Slow = 1.0;
      McpRecipeSteps::FVars(*Class, Class->GetDefaultObject()).Scalar(Vars::FreezeDilation, Slow);
      H.Slow = static_cast<float>(Slow);
      for (const FMove &M : Spec.Moves) {
        TArray<int32> &Shape = H.Shapes.AddDefaulted_GetRef();
        for (int32 T = 0; T < H.Targets.Num(); ++T) {
          if (InArc(M, Pawn->GetActorForwardVector(), CentreOf(*H.Targets[T]) - Pawn->GetActorLocation(), BodyOf(*H.Targets[T])) && Rivals(Spec, *Pawn, *H.Targets[T])) {
            Shape.Add(T);
          }
        }
      }
      const int32 Frames = Length(Spec);
      for (int32 M = 0; M < Spec.Moves.Num(); ++M) {
        const int32 Probe = Inside[M] ? H.Targets.IndexOfByKey(Inside[M]) : INDEX_NONE;
        const int32 Friend = Allies[M] ? H.Targets.IndexOfByKey(Allies[M]) : INDEX_NONE;
        bool bStruck = false, bSpared = true;
        int32 Hop = 0, Began = INDEX_NONE;
        // A run the compiled step leaves early says nothing of reach: conformance has the failure.
        const bool bRan = H.Run(FString::Printf(TEXT("%s from idle"), *Spec.Moves[M].Name), Frames,
                                [&](int32 F, const FState &S) { return Press(Spec, Ways[M], F, S, Hop, Began, M, INDEX_NONE, 0); },
                                [&](const FState &S) {
                                  bStruck = bStruck || (S.Move == M && S.HitThisSwing.Contains(Probe));
                                  bSpared = bSpared && !(Friend != INDEX_NONE && ReadState(*Pawn, H.Targets).HitThisSwing.Contains(Friend));
                                });
        // The ally struck fails the team rule, also on the frame the run leaves the model for it.
        if (Friend != INDEX_NONE && (bRan || !bSpared)) {
          H.Judge(TEXT("team"), bSpared, FString::Printf(TEXT("%s strikes an ally (same %s) %.0f cm in front"), *Spec.Moves[M].Name, *Spec.TeamVariable, Spec.Moves[M].Range * 0.5));
        }
        if (bRan && Inside[M]) {
          H.Judge(TEXT("reach"), bStruck, FString::Printf(TEXT("%s, played from idle, does not strike a target %.0f cm in front"), *Spec.Moves[M].Name, Spec.Moves[M].Range * 0.5));
        }
        for (int32 Input = 0; Input < Spec.Keys.Num(); ++Input) {
          for (int32 Offset = 0; Offset <= Spec.Moves[M].Total() + Spec.Buffer + 2; ++Offset) {
            int32 Hop2 = 0, Began2 = INDEX_NONE;
            if (!H.Run(FString::Printf(TEXT("%s, input %d pressed %d frames in"), *Spec.Moves[M].Name, Input, Offset), Frames,
                       [&](int32 F, const FState &S) { return Press(Spec, Ways[M], F, S, Hop2, Began2, M, Input, Offset); }, [](const FState &) {})) {
              break;
            }
          }
        }
      }
      for (int32 Input = 0; Input < Spec.Keys.Num(); ++Input) {
        H.Run(FString::Printf(TEXT("input %d mashed"), Input), 150, [Input](int32, const FState &) { return Input; }, [](const FState &) {});
      }
      H.Run(TEXT("inputs mashed in turn"), 150, [&Spec](int32 F, const FState &) { return F % Spec.Keys.Num(); }, [](const FState &) {});
      FRandomStream Random(20261123);
      for (int32 R = 0; R < 16; ++R) {
        H.Run(FString::Printf(TEXT("random play %d"), R + 1), 300,
              [&](int32, const FState &) { return Random.FRand() < 0.15f ? Random.RandRange(0, Spec.Keys.Num() - 1) : INDEX_NONE; }, [](const FState &) {});
      }
      Runs = H.Runs;
      Steps = H.Steps;
      bool bBack = true;
      for (int32 T = 0; T < H.Targets.Num(); ++T) {
        if (!Spawned.Contains(H.Targets[T])) {
          H.Targets[T]->CustomTimeDilation = Before[T];
        }
      }
      for (AActor *Actor : Spawned) {
        World.DestroyActor(Actor);
      }
      World.DestroyActor(Pawn);
      for (int32 T = 0; T < H.Targets.Num(); ++T) {
        bBack = bBack && (Spawned.Contains(H.Targets[T]) ? !IsValid(H.Targets[T]) : H.Targets[T]->CustomTimeDilation == Before[T]);
      }
      Judge(TEXT("restored"), bBack && !IsValid(Pawn), TEXT("a probe was left in the level, or a target's time dilation was not put back"));
    }
    if (Package) {
      Package->SetDirtyFlag(bWasDirty);
    }
  }
  Out->SetStringField(TEXT("verdict"), Judge.Failed() > 0 ? TEXT("fail") : Runs == 0 || !ReachWhy.IsEmpty() || bTeamOpen ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetNumberField(TEXT("moves"), Spec.Moves.Num());
  Out->SetNumberField(TEXT("inputs"), Spec.Keys.Num());
  if (!Spec.TeamVariable.IsEmpty()) {
    Out->SetStringField(TEXT("teamVariable"), Spec.TeamVariable);
  }
  Out->SetNumberField(TEXT("runs"), Runs);
  Out->SetNumberField(TEXT("frames"), Steps);
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (int32 I = 0; I < Spec.Moves.Num(); ++I) {
    const FMove &M = Spec.Moves[I];
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("name"), M.Name);
    Row->SetStringField(TEXT("frames"), FString::Printf(TEXT("%d/%d/%d"), M.Startup, M.Active, M.Recovery));
    Row->SetNumberField(TEXT("hitstop"), M.Hitstop);
    Row->SetNumberField(TEXT("damage"), M.Damage);
    Row->SetNumberField(TEXT("comboDepth"), Ways[I].bReachable ? Ways[I].Hops.Num() + 1 : 0);
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  Out->SetArrayField(TEXT("moveset"), Rows);
  Judge.WriteInto(Out, {TEXT("frames"), TEXT("chains"), TEXT("hitstop"), TEXT("buffer"), TEXT("shake"), TEXT("wiring"), TEXT("reach"), TEXT("team"), TEXT("conformance"), TEXT("restored")});
  const auto Unchecked = [&Out](const TCHAR *Rule, const FString &Why) {
    if (!Why.IsEmpty()) {
      Out->GetObjectField(TEXT("rules"))->GetObjectField(Rule)->SetStringField(TEXT("why"), Why);
    }
  };
  Unchecked(TEXT("team"), TeamWhy);
  Unchecked(TEXT("reach"), ReachWhy);
  return Out;
}
} // namespace McpFeel

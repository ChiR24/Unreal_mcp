// Copyright (c) 2025 EngineWire Contributors
// audit_boss_encounter: the compiled encounter judged as the class holds it and as each placed boss holds it. Rules:
// data (the attack, phase and loop arrays fit together, each phase begins below the one before); wiring (BossStep and
// BossHurt, the six dispatchers, the strike's Apply Radial Damage, the BeginPlay that starts the BossTick timer);
// fairness (each phase's loop against the encounter's rules: telegraph, gap, punish, variety, cover, length, idle);
// reach, termination, showcase and pacing (the encounter explored as a state machine against a player who each step
// hits for playerDps or not: every phase is reached, from every state the boss can still be beaten, no phase is left
// before its loop was seen once, with the shortest trace when one is, and the fastest win within the fight's bounds);
// conformance (a probe of the class, out of the level's way, has its compiled BossStep and BossHurt held to the model
// after every step over scripted and seeded damage, its own strikes among it); restored.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Combat/Boss/McpBoss.h"
#include "Domains/Combat/Boss/McpBossVars.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "K2Node_CallFunction.h"
#include "Math/RandomStream.h"
#include "UObject/Package.h"

namespace McpBoss {
namespace {
struct FBoss {
  FString Name;
  FSpec Spec;
};

void JudgeSteps(AActor &Probe, const FSpec &Spec, double Hit, FMcpRuleJudge &Judge, int32 &Runs, int32 &Steps) {
  FRandomStream Random(20261123);
  for (int32 Run = 0; Run < 12; ++Run) {
    FState S = Start(Spec);
    WriteState(Probe, S);
    ++Runs;
    bool bSame = true;
    for (int32 K = 0; K < 6000 && bSame && !S.bDead; ++K) {
      // Run 0 hits every step, run 1 waits and then bursts; the rest are seeded: any damage, none, a heal, its own.
      double Damage = Run == 0 ? Hit : Run == 1 ? (K > 300 && K % 7 == 0 ? Hit * 9 : 0.0) : 0.0;
      AActor *Causer = nullptr;
      if (Run >= 2 && Random.FRand() < 0.4f) {
        const float Roll = Random.FRand();
        Damage = Roll < 0.1f ? -Hit : Roll < 0.15f ? 0.0 : Random.FRandRange(0.f, float(Hit) * 4.f);
        Causer = Random.FRand() < 0.1f ? &Probe : nullptr;
      }
      FString Why;
      if (Damage != 0.0) {
        bSame = CallHurt(Probe, Damage, Causer);
        if (!Causer) {
          Hurt(Spec, Damage, S);
        }
        Why = bSame ? FString() : TEXT("BossHurt did not run");
        bSame = bSame && Same(S, ReadState(Probe), Why);
        Judge(TEXT("conformance"), bSame, FString::Printf(TEXT("run %d, step %d, hurt for %.4f%s: %s"), Run, K, Damage, Causer ? TEXT(" by itself") : TEXT(""), *Why));
      }
      bSame = bSame && CallStep(Probe);
      Step(Spec, S);
      ++Steps;
      Why = bSame ? FString() : TEXT("BossStep did not run");
      bSame = bSame && Same(S, ReadState(Probe), Why);
      Judge(TEXT("conformance"), bSame, FString::Printf(TEXT("run %d, step %d: %s"), Run, K + 1, *Why));
    }
  }
}

TSharedPtr<FJsonObject> Explored(const FBoss &Boss, double Dps, const TSharedPtr<FJsonObject> &Payload, FMcpRuleJudge &Judge, bool &bComplete) {
  const FSpec &Spec = Boss.Spec;
  const FExplore E = Explore(Spec, Dps * StepSeconds, 2000000);
  bComplete = bComplete && E.bComplete;
  for (int32 P = 0; P < Spec.Phases.Num(); ++P) {
    Judge(TEXT("reach"), E.Reach[P] >= 0 || !E.bComplete, FString::Printf(TEXT("%s: phase %s is never reached"), *Boss.Name, *Spec.Phases[P].Name));
  }
  Judge(TEXT("termination"), E.Stuck == 0 || !E.bComplete, FString::Printf(TEXT("%s: from %d reachable states the boss can no longer be beaten"), *Boss.Name, E.Stuck));
  const FString Trace = FString::JoinBy(E.SkipTrace, TEXT(", "), [](int32 S) { return FString::Printf(TEXT("%.1f s"), SecondsOf(S)); });
  Judge(TEXT("showcase"), E.Skipped < 0 || !GetJsonBoolField(Payload, TEXT("requireShowcase"), true),
        E.Skipped < 0 ? FString() : FString::Printf(TEXT("%s: at %g damage a second phase %s ends before its loop (%.1f s) is seen once, phases beginning at %s"), *Boss.Name, Dps,
                                                    *Spec.Phases[E.Skipped].Name, SecondsOf(Spec.LoopSteps(E.Skipped)), *Trace));
  const double Kill = SecondsOf(E.Kill), Least = GetJsonNumberField(Payload, TEXT("minFightSeconds"), 15), Most = GetJsonNumberField(Payload, TEXT("maxFightSeconds"), 600);
  Judge(TEXT("pacing"), (E.Kill >= 0 && Kill >= Least && Kill <= Most) || !E.bComplete,
        FString::Printf(TEXT("%s: at %g damage a second the fastest win takes %.1f s, outside [%g, %g]"), *Boss.Name, Dps, Kill, Least, Most));
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("boss"), Boss.Name);
  Out->SetBoolField(TEXT("complete"), E.bComplete);
  Out->SetNumberField(TEXT("states"), E.States);
  Out->SetNumberField(TEXT("killSeconds"), Kill);
  TArray<TSharedPtr<FJsonValue>> Reach;
  for (const int32 R : E.Reach) {
    Reach.Add(MakeShared<FJsonValueNumber>(SecondsOf(R)));
  }
  Out->SetArrayField(TEXT("phaseSeconds"), Reach);
  if (E.Skipped >= 0) {
    Out->SetStringField(TEXT("skipped"), Spec.Phases[E.Skipped].Name);
    Out->SetStringField(TEXT("trace"), Trace);
  }
  return Out;
}

bool Strikes(UBlueprint &Blueprint) {
  for (const UEdGraphNode *Node : McpBlueprintBehaviour::FindOwned(&Blueprint, TEXT("BossEncounter"))) {
    const UK2Node_CallFunction *Call = Cast<UK2Node_CallFunction>(Node);
    if (Call && Call->GetTargetFunction() && Call->GetTargetFunction()->GetFName() == TEXT("ApplyRadialDamage")) {
      return true;
    }
  }
  return false;
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  UClass *Class = Blueprint.GeneratedClass;
  FBoss Defaults{TEXT("the class")};
  FString Shape;
  if (!Class || (!ReadObject(*Class, Class->GetDefaultObject(), Defaults.Spec, Shape) && Shape.IsEmpty())) {
    OutWhy = FString::Printf(TEXT("%s holds no boss encounter: compile_boss_encounter writes it"), *Blueprint.GetName());
    OutCode = TEXT("NOT_COMPILED");
    return nullptr;
  }
  // Each boss is judged by the rules its class was compiled with; a rule the call sends overrides it.
  FRules Sent;
  if (!ReadRules(Payload, Sent, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  const double Dps = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playerDps"), 40.0), 0.1, 1e6);
  FMcpRuleJudge Judge;
  TArray<FBoss> Bosses;
  Judge(TEXT("data"), Shape.IsEmpty(), FString::Printf(TEXT("the class: %s"), *Shape));
  if (Shape.IsEmpty()) {
    Bosses.Add(Defaults);
  }
  for (TActorIterator<AActor> It(&World, Class); It; ++It) {
    FBoss Placed{It->GetActorLabel()};
    const bool bRead = ReadObject(*Class, *It, Placed.Spec, Shape);
    Judge(TEXT("data"), bRead, FString::Printf(TEXT("%s: %s"), *Placed.Name, *Shape));
    if (bRead) {
      Bosses.Add(Placed);
    }
  }
  for (FBoss &Boss : Bosses) {
    FString Ignored;
    ReadRules(Payload, Boss.Spec.Rules, Ignored);
    for (int32 P = 1; P < Boss.Spec.Phases.Num(); ++P) {
      const double Below = Boss.Spec.Phases[P].Below;
      Judge(TEXT("data"), Below > 0 && Below < Boss.Spec.Phases[P - 1].Below && Below <= 1,
            FString::Printf(TEXT("%s: phase %s begins at %g of the health, not below the phase before"), *Boss.Name, *Boss.Spec.Phases[P].Name, Below));
    }
    Judge(TEXT("data"), Boss.Spec.MaxHealth > 0, FString::Printf(TEXT("%s: the most health is %g"), *Boss.Name, Boss.Spec.MaxHealth));
    for (int32 P = 0; P < Boss.Spec.Phases.Num(); ++P) {
      const TArray<FString> Failed = Broken(Boss.Spec, P);
      Judge(TEXT("fairness"), Failed.Num() == 0, FString::Printf(TEXT("%s: phase %s breaks %s"), *Boss.Name, *Boss.Spec.Phases[P].Name, *FString::Join(Failed, TEXT(", "))));
    }
  }
  for (const TCHAR *Fn : {TEXT("BossStep"), TEXT("BossHurt")}) {
    Judge(TEXT("wiring"), Class->FindFunctionByName(Fn) != nullptr, FString::Printf(TEXT("the class has no %s"), Fn));
  }
  for (const TCHAR *D : {TEXT("OnBossEngaged"), TEXT("OnBossPhase"), TEXT("OnBossTelegraph"), TEXT("OnBossAttack"), TEXT("OnBossHurt"), TEXT("OnBossDefeated")}) {
    Judge(TEXT("wiring"), Class->FindPropertyByName(D) != nullptr, FString::Printf(TEXT("the class has no %s dispatcher"), D));
  }
  Judge(TEXT("wiring"), Strikes(Blueprint), TEXT("BossStep does not strike with Apply Radial Damage"));
  Judge(TEXT("wiring"), Class->FindFunctionByName(TEXT("BossTick")) != nullptr, TEXT("the boss's BeginPlay does not start its BossTick timer"));

  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  TArray<TSharedPtr<FJsonValue>> Checked;
  bool bComplete = true;
  for (const FBoss &Boss : Bosses) {
    Checked.Add(MakeShared<FJsonValueObject>(Explored(Boss, Dps, Payload, Judge, bComplete)));
  }
  Out->SetArrayField(TEXT("explored"), Checked);

  UPackage *Package = World.PersistentLevel ? World.PersistentLevel->GetOutermost() : nullptr;
  const bool bWasDirty = Package && Package->IsDirty();
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Params.ObjectFlags |= RF_Transient;
  AActor *Probe = Bosses.Num() > 0 && Bosses[0].Name == Defaults.Name ? World.SpawnActor<AActor>(Class, FVector(0, 0, 200000.0), FRotator::ZeroRotator, Params) : nullptr;
  int32 Runs = 0, Steps = 0;
  if (Probe) {
    JudgeSteps(*Probe, Bosses[0].Spec, Dps * StepSeconds, Judge, Runs, Steps);
    World.DestroyActor(Probe);
  }
  Judge(TEXT("restored"), !IsValid(Probe), TEXT("the probe was left in the level"));
  if (Package) {
    Package->SetDirtyFlag(bWasDirty);
  }
  Out->SetStringField(TEXT("verdict"), Judge.Failed() > 0 ? TEXT("fail") : Runs == 0 || !bComplete ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetNumberField(TEXT("bosses"), Bosses.Num());
  Out->SetNumberField(TEXT("runs"), Runs);
  Out->SetNumberField(TEXT("steps"), Steps);
  Out->SetNumberField(TEXT("playerDps"), Dps);
  Judge.WriteInto(Out, {TEXT("data"), TEXT("wiring"), TEXT("fairness"), TEXT("reach"), TEXT("termination"), TEXT("showcase"), TEXT("pacing"), TEXT("conformance"), TEXT("restored")});
  return Out;
}
} // namespace McpBoss

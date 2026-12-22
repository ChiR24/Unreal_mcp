// Copyright (c) 2025 EngineWire Contributors
// A compile request's encounter, checked, and the encounter a compiled class or a placed boss holds.
#include "Domains/Combat/Boss/McpBoss.h"
#include "Domains/Combat/Boss/McpBossVars.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"

namespace McpBoss {
namespace {
FAttack MakeAttack(const TCHAR *Name, int32 Tele, int32 Active, int32 Recovery, double Damage, double Radius, bool bPunish) {
  return {Name, Tele, Active, Recovery, Damage, Radius, bPunish};
}
FPhase MakePhase(const TCHAR *Name, double Below, int32 Transition, TArray<int32> Attacks) {
  FPhase P;
  P.Name = Name;
  P.Below = Below;
  P.Transition = Transition;
  P.Attacks = MoveTemp(Attacks);
  P.Slots = P.Attacks.Num();
  return P;
}

// A number field within [Min, Max]; false with the reason when it is outside.
bool Number(const TSharedPtr<FJsonObject> &From, const TCHAR *Name, double Min, double Max, double &InOut, FString &OutWhy) {
  double V = 0;
  if (!From.IsValid() || !From->TryGetNumberField(Name, V)) {
    return true;
  }
  if (!FMath::IsFinite(V) || V < Min || V > Max) {
    OutWhy = FString::Printf(TEXT("%s %g is outside [%g, %g]"), Name, V, Min, Max);
    return false;
  }
  InOut = V;
  return true;
}
bool Seconds(const TSharedPtr<FJsonObject> &From, const TCHAR *Name, double Min, double Max, int32 &InOut, FString &OutWhy) {
  double V = InOut * StepSeconds;
  const bool bOk = Number(From, Name, Min, Max, V, OutWhy);
  InOut = Steps(V);
  return bOk;
}

bool ReadAttacks(const TArray<TSharedPtr<FJsonValue>> &List, FSpec &Out, FString &OutWhy) {
  Out.Attacks.Reset();
  for (const TSharedPtr<FJsonValue> &Each : List) {
    const TSharedPtr<FJsonObject> A = Each.IsValid() ? Each->AsObject() : nullptr;
    FAttack &R = Out.Attacks.AddDefaulted_GetRef();
    R.Name = A.IsValid() ? GetJsonStringField(A, TEXT("name")) : FString();
    if (R.Name.IsEmpty() || Out.Attacks.FilterByPredicate([&](const FAttack &O) { return O.Name == R.Name; }).Num() > 1) {
      OutWhy = TEXT("each attack has a name of its own");
      return false;
    }
    R.bPunish = GetJsonBoolField(A, TEXT("punish"), false);
    if (!Seconds(A, TEXT("telegraphSeconds"), 0.1, 10, R.Tele, OutWhy) || !Seconds(A, TEXT("activeSeconds"), 0.1, 10, R.Active, OutWhy) ||
        !Seconds(A, TEXT("recoverySeconds"), 0.1, 10, R.Recovery, OutWhy) || !Number(A, TEXT("damage"), 0, 1e6, R.Damage, OutWhy) ||
        !Number(A, TEXT("radius"), 1, 100000, R.Radius, OutWhy)) {
      OutWhy = FString::Printf(TEXT("attack %s: %s"), *R.Name, *OutWhy);
      return false;
    }
  }
  return true;
}

// Attack names into indexes.
bool Named(const FSpec &Spec, const TArray<TSharedPtr<FJsonValue>> *List, TArray<int32> &Out, FString &OutWhy) {
  for (int32 I = 0; List && I < List->Num(); ++I) {
    const FString Name = (*List)[I]->AsString();
    const int32 At = Spec.Attacks.IndexOfByPredicate([&](const FAttack &A) { return A.Name == Name; });
    if (At == INDEX_NONE) {
      OutWhy = FString::Printf(TEXT("no attack named %s"), *Name);
      return false;
    }
    Out.Add(At);
  }
  return true;
}

bool ReadPhases(const TArray<TSharedPtr<FJsonValue>> &List, FSpec &Out, FString &OutWhy) {
  Out.Phases.Reset();
  for (int32 I = 0; I < List.Num(); ++I) {
    const TSharedPtr<FJsonObject> P = List[I].IsValid() ? List[I]->AsObject() : nullptr;
    FPhase &R = Out.Phases.AddDefaulted_GetRef();
    R.Name = P.IsValid() ? GetJsonStringField(P, TEXT("name"), FString::Printf(TEXT("Phase%d"), I + 1)) : FString();
    const TArray<TSharedPtr<FJsonValue>> *Attacks = nullptr, *Loop = nullptr, *Idle = nullptr;
    const bool bOk = P.IsValid() && Number(P, TEXT("below"), 0.001, 1, R.Below, OutWhy) && Seconds(P, TEXT("transitionSeconds"), 0, 10, R.Transition, OutWhy) &&
                     (!P->TryGetArrayField(TEXT("attacks"), Attacks) || Named(Out, Attacks, R.Attacks, OutWhy)) &&
                     (!P->TryGetArrayField(TEXT("loop"), Loop) || Named(Out, Loop, R.Fixed, OutWhy));
    if (!bOk) {
      OutWhy = FString::Printf(TEXT("phase %d: %s"), I + 1, P.IsValid() ? *OutWhy : TEXT("is an object"));
      return false;
    }
    R.Below = I == 0 ? 1.0 : R.Below;
    for (const int32 A : R.Attacks.Num() > 0 ? TArray<int32>() : R.Fixed.Num() > 0 ? R.Fixed : TArray<int32>()) {
      R.Attacks.AddUnique(A);
    }
    // Neither attacks nor a loop: the phase may use every attack (testing the list inside the loop stopped at the first).
    if (R.Attacks.Num() == 0) {
      for (int32 A = 0; A < Out.Attacks.Num(); ++A) {
        R.Attacks.Add(A);
      }
    }
    R.Slots = R.Fixed.Num() > 0 ? R.Fixed.Num() : FMath::RoundToInt(GetJsonNumberField(P, TEXT("slots"), R.Attacks.Num()));
    if (P->TryGetArrayField(TEXT("idleSeconds"), Idle)) {
      for (const TSharedPtr<FJsonValue> &Each : *Idle) {
        R.FixedIdle.Add(Steps(Each->AsNumber()));
      }
    }
    const TPair<bool, FString> Checks[] = {
        {R.Slots >= 1 && R.Slots <= 12, TEXT("a loop has 1 to 12 slots")},
        {R.FixedIdle.Num() == 0 || R.FixedIdle.Num() == R.Slots, TEXT("idleSeconds gives one idle for each slot of the loop")},
        {!R.FixedIdle.ContainsByPredicate([](int32 D) { return D < 0 || D > 100; }), TEXT("each idle is 0 to 10 seconds")},
        {!R.Fixed.ContainsByPredicate([&](int32 A) { return !R.Attacks.Contains(A); }), TEXT("the loop uses an attack the phase does not have")},
        {I == 0 || R.Below < Out.Phases[I - 1].Below, TEXT("each phase begins below the one before it")},
    };
    for (const TPair<bool, FString> &Check : Checks) {
      if (!Check.Key) {
        OutWhy = FString::Printf(TEXT("phase %d: %s"), I + 1, *Check.Value);
        return false;
      }
    }
  }
  return true;
}
} // namespace

FSpec Defaults() {
  FSpec S;
  S.Attacks = {MakeAttack(TEXT("Slam"), 8, 3, 12, 25, 400, true), MakeAttack(TEXT("Sweep"), 6, 5, 6, 15, 600, false),
               MakeAttack(TEXT("Burst"), 10, 4, 8, 35, 800, false), MakeAttack(TEXT("Charge"), 7, 8, 10, 20, 300, true)};
  S.Phases = {MakePhase(TEXT("Opening"), 1.0, 15, {0, 1}), MakePhase(TEXT("Fury"), 0.65, 20, {0, 1, 3}), MakePhase(TEXT("Desperation"), 0.3, 25, {1, 2, 3, 0})};
  return S;
}

bool ReadRules(const TSharedPtr<FJsonObject> &Payload, FRules &R, FString &OutWhy) {
  return Seconds(Payload, TEXT("minTelegraphSeconds"), 0, 10, R.MinTelegraph, OutWhy) && Seconds(Payload, TEXT("minGapSeconds"), 0, 10, R.MinGap, OutWhy) &&
         Seconds(Payload, TEXT("minPunishSeconds"), 0, 10, R.MinPunish, OutWhy) && Seconds(Payload, TEXT("minLoopSeconds"), 0, 120, R.MinLoop, OutWhy) &&
         Seconds(Payload, TEXT("maxLoopSeconds"), 0.1, 120, R.MaxLoop, OutWhy) && Seconds(Payload, TEXT("maxIdleSeconds"), 0, 10, R.MaxIdle, OutWhy);
}

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out = Defaults();
  if (!ReadRules(Payload, Out.Rules, OutWhy)) {
    return false;
  }
  const TArray<TSharedPtr<FJsonValue>> *Attacks = nullptr, *Phases = nullptr;
  if (!Number(Payload, TEXT("maxHealth"), 1, 1e7, Out.MaxHealth, OutWhy) || !Number(Payload, TEXT("engageRadius"), 0, 100000, Out.EngageRadius, OutWhy)) {
    return false;
  }
  if (Payload->TryGetArrayField(TEXT("attacks"), Attacks) && (Attacks->Num() < 1 || Attacks->Num() > 12 || !ReadAttacks(*Attacks, Out, OutWhy))) {
    OutWhy = OutWhy.IsEmpty() ? TEXT("attacks lists 1 to 12 attacks") : OutWhy;
    return false;
  }
  if (Payload->TryGetArrayField(TEXT("phases"), Phases) && (Phases->Num() < 1 || Phases->Num() > 6 || !ReadPhases(*Phases, Out, OutWhy))) {
    OutWhy = OutWhy.IsEmpty() ? TEXT("phases lists 1 to 6 phases") : OutWhy;
    return false;
  }
  if (Attacks && !Phases) {
    Out.Phases = {MakePhase(TEXT("Opening"), 1.0, 15, {})};
    for (int32 A = 0; A < Out.Attacks.Num(); ++A) {
      Out.Phases[0].Attacks.Add(A);
    }
    Out.Phases[0].Slots = Out.Attacks.Num();
  }
  if (Out.Rules.MinLoop > Out.Rules.MaxLoop) {
    OutWhy = TEXT("minLoopSeconds must not exceed maxLoopSeconds");
    return false;
  }
  return true;
}

bool ReadObject(const UClass &Class, const void *Object, FSpec &Out, FString &OutWhy) {
  const McpRecipeSteps::FVars V(Class, Object);
  Out = FSpec();
  TArray<FString> Names, Phases;
  TArray<int32> Tele, Active, Recovery, Punish, Transition, Start, Length, LoopAttack, LoopIdle;
  TArray<double> Damage, Radius, Below;
  const bool bAll = V.Scalar(Vars::MaxHealth, Out.MaxHealth) && V.Scalar(Vars::EngageRadius, Out.EngageRadius) && V.Strings(Vars::AttackName, Names) &&
                    V.Ints(Vars::Tele, Tele) && V.Ints(Vars::Active, Active) && V.Ints(Vars::Recovery, Recovery) && V.Ints(Vars::Punish, Punish) &&
                    V.ArrayOf<FDoubleProperty>(Vars::Damage, Damage) && V.ArrayOf<FDoubleProperty>(Vars::Radius, Radius) && V.Strings(Vars::PhaseName, Phases) &&
                    V.ArrayOf<FDoubleProperty>(Vars::Below, Below) && V.Ints(Vars::Transition, Transition) && V.Ints(Vars::Start, Start) &&
                    V.Ints(Vars::Length, Length) && V.Ints(Vars::LoopAttack, LoopAttack) && V.Ints(Vars::LoopIdle, LoopIdle);
  OutWhy.Reset();
  if (!bAll) {
    return false;
  }
  const int32 A = Names.Num(), P = Phases.Num();
  if (A < 1 || Tele.Num() != A || Active.Num() != A || Recovery.Num() != A || Punish.Num() != A || Damage.Num() != A || Radius.Num() != A) {
    OutWhy = TEXT("the attack arrays are not all as long as BossAttackName (at least 1)");
    return false;
  }
  if (P < 1 || Below.Num() != P || Transition.Num() != P || Start.Num() != P || Length.Num() != P || LoopIdle.Num() != LoopAttack.Num()) {
    OutWhy = TEXT("the phase arrays are not all as long as BossPhaseName (at least 1), or BossLoopIdle not as long as BossLoopAttack");
    return false;
  }
  // The rules it was compiled with (a class compiled before they were kept judges by the defaults).
  TArray<int32> Kept;
  if (V.Ints(Vars::Rules, Kept) && Kept.Num() == 6) {
    Out.Rules = {Kept[0], Kept[1], Kept[2], Kept[3], Kept[4], Kept[5]};
  }
  for (int32 I = 0; I < A; ++I) {
    Out.Attacks.Add({Names[I], Tele[I], Active[I], Recovery[I], Damage[I], Radius[I], Punish[I] != 0});
  }
  for (int32 I = 0; I < P; ++I) {
    FPhase &R = Out.Phases.AddDefaulted_GetRef();
    R.Name = Phases[I];
    R.Below = Below[I];
    R.Transition = Transition[I];
    if (Transition[I] < 0) {
      OutWhy = FString::Printf(TEXT("phase %s's transition (%d steps) is negative"), *R.Name, Transition[I]);
      return false;
    }
    if (Length[I] < 1 || Start[I] < 0 || Start[I] + Length[I] > LoopAttack.Num()) {
      OutWhy = FString::Printf(TEXT("phase %s's loop (start %d, length %d) is not within BossLoopAttack (%d slots)"), *R.Name, Start[I], Length[I], LoopAttack.Num());
      return false;
    }
    for (int32 S = Start[I]; S < Start[I] + Length[I]; ++S) {
      if (!Out.Attacks.IsValidIndex(LoopAttack[S]) || LoopIdle[S] < 0) {
        OutWhy = FString::Printf(TEXT("loop slot %d names attack %d (there are %d) or idles %d steps"), S, LoopAttack[S], A, LoopIdle[S]);
        return false;
      }
      R.Loop.Add({LoopAttack[S], LoopIdle[S]});
      R.Attacks.AddUnique(LoopAttack[S]);
    }
    R.Slots = R.Loop.Num();
  }
  for (const FAttack &Each : Out.Attacks) {
    if (Each.Tele < 1 || Each.Active < 1 || Each.Recovery < 1) {
      OutWhy = FString::Printf(TEXT("attack %s has a part shorter than a step (telegraph %d, active %d, recovery %d)"), *Each.Name, Each.Tele, Each.Active, Each.Recovery);
      return false;
    }
  }
  return true;
}
} // namespace McpBoss

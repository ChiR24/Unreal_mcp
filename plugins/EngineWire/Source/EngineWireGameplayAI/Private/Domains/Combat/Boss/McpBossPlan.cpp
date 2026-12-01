// Copyright (c) 2025 EngineWire Contributors
// The phases' attack loops scheduled by clingo (McpAsp): each slot's attack and idle chosen under the rules, the least
// idle in all, proved least by a second solve that asks for less. An impossible encounter's conflict is shrunk to the
// rules it needs. Broken checks a loop against the same rules without the solver, for the schedule and the audit.
#include "Domains/Combat/Boss/McpBoss.h"

#include "HAL/PlatformTime.h"
#include "McpAsp.h"

namespace McpBoss {
namespace {
const TCHAR *const Rules = TEXT(R"ASP(
rulename(gap; punish; variety; cover; length; idle).
{ rule(R) : rulename(R) }.
slot(P, 1..N) :- slots(P, N).
idleopt(P, S, 0..100) :- slot(P, S).
idleopt(P, S, D) :- fixidle(P, S, D).
1 { seq(P, S, A) : allowed(P, A) } 1 :- slot(P, S).
1 { idle(P, S, D) : idleopt(P, S, D) } 1 :- slot(P, S).
:- fixseq(P, S, A), not seq(P, S, A).
:- fixidle(P, S, D), not idle(P, S, D).
next(P, S, S + 1) :- slot(P, S), slot(P, S + 1).
next(P, N, 1) :- slots(P, N).
many(P) :- allowed(P, A), allowed(P, B), A != B.
:- rule(gap), next(P, S, T), seq(P, S, A), idle(P, S, D), seq(P, T, B), rec(A, R), tele(B, W), mingap(G), R + D + W < G.
open(P) :- seq(P, S, A), punish(A), idle(P, S, D), rec(A, R), minpunish(W), R + D >= W.
:- rule(punish), phase(P), not open(P).
:- rule(variety), many(P), next(P, S, T), S != T, seq(P, S, A), seq(P, T, A).
used(P, A) :- seq(P, _, A).
:- rule(cover), allowed(P, A), not used(P, A).
len(P, S, T + X + R + D) :- seq(P, S, A), idle(P, S, D), tele(A, T), active(A, X), rec(A, R).
:- rule(length), phase(P), minloop(M), #sum { V, S : len(P, S, V) } < M.
:- rule(length), phase(P), maxloop(M), #sum { V, S : len(P, S, V) } > M.
:- rule(idle), idle(P, S, D), maxidle(M), D > M.
#minimize { D, P, S : idle(P, S, D) }.
#show seq/3.
#show idle/3.
)ASP");

FString Program(const FSpec &Spec) {
  FString Out = Rules;
  const FRules &R = Spec.Rules;
  Out += FString::Printf(TEXT("maxidle(%d). mingap(%d). minpunish(%d). minloop(%d). maxloop(%d).\n"), R.MaxIdle, R.MinGap, R.MinPunish, R.MinLoop, R.MaxLoop);
  for (int32 A = 0; A < Spec.Attacks.Num(); ++A) {
    const FAttack &X = Spec.Attacks[A];
    Out += FString::Printf(TEXT("tele(%d, %d). active(%d, %d). rec(%d, %d).%s\n"), A, X.Tele, A, X.Active, A, X.Recovery, X.bPunish ? *FString::Printf(TEXT(" punish(%d)."), A) : TEXT(""));
  }
  for (int32 P = 0; P < Spec.Phases.Num(); ++P) {
    const FPhase &Phase = Spec.Phases[P];
    Out += FString::Printf(TEXT("phase(%d). slots(%d, %d).\n"), P, P, Phase.Slots);
    for (const int32 A : Phase.Attacks) {
      Out += FString::Printf(TEXT("allowed(%d, %d). "), P, A);
    }
    for (int32 S = 0; S < Phase.Fixed.Num(); ++S) {
      Out += FString::Printf(TEXT("fixseq(%d, %d, %d). "), P, S + 1, Phase.Fixed[S]);
    }
    for (int32 S = 0; S < Phase.FixedIdle.Num(); ++S) {
      Out += FString::Printf(TEXT("fixidle(%d, %d, %d). "), P, S + 1, Phase.FixedIdle[S]);
    }
    Out += TEXT("\n");
  }
  return Out;
}

McpAsp::FResult Run(const FSpec &Spec, const TArray<FString> &Active, double Budget, const FString &Extra = FString()) {
  McpAsp::FRequest Request;
  Request.Program = Program(Spec) + Extra;
  Request.MaxModels = 0; // every better schedule, the last the least idle
  Request.BudgetSeconds = Budget;
  for (const FString &Name : RuleNames()) {
    (Active.Contains(Name) ? Request.Assume : Request.AssumeNot).Add(FString::Printf(TEXT("rule(%s)"), *Name));
  }
  return McpAsp::Solve(Request);
}

int32 Arg(const McpAsp::FAtom &Atom, int32 I) { return Atom.Args.IsValidIndex(I) ? FCString::Atoi(*Atom.Args[I]) : -1; }
} // namespace

TArray<FString> RuleNames() { return {TEXT("gap"), TEXT("punish"), TEXT("variety"), TEXT("cover"), TEXT("length"), TEXT("idle")}; }

TArray<FString> Broken(const FSpec &Spec, int32 Phase) {
  const FPhase &P = Spec.Phases[Phase];
  const FRules &R = Spec.Rules;
  const int32 N = P.Loop.Num();
  bool bTele = false, bGap = false, bOpen = false, bSame = false, bIdle = false;
  for (int32 S = 0; S < N; ++S) {
    const FAttack &A = Spec.Attacks[P.Loop[S].Attack];
    const int32 T = (S + 1) % N;
    bTele |= A.Tele < R.MinTelegraph;
    bGap |= A.Recovery + P.Loop[S].Idle + Spec.Attacks[P.Loop[T].Attack].Tele < R.MinGap;
    bOpen |= A.bPunish && A.Recovery + P.Loop[S].Idle >= R.MinPunish;
    bSame |= T != S && P.Loop[T].Attack == P.Loop[S].Attack;
    bIdle |= P.Loop[S].Idle > R.MaxIdle;
  }
  TSet<int32> Distinct(P.Attacks);
  const int32 Length = Spec.LoopSteps(Phase);
  TArray<FString> Out;
  const TPair<bool, const TCHAR *> Checks[] = {
      {bTele, TEXT("telegraph")}, {bGap, TEXT("gap")}, {!bOpen, TEXT("punish")}, {bSame && Distinct.Num() > 1, TEXT("variety")},
      {P.Attacks.ContainsByPredicate([&](int32 A) { return !P.Loop.ContainsByPredicate([A](const FSlot &S) { return S.Attack == A; }); }), TEXT("cover")},
      {Length < R.MinLoop || Length > R.MaxLoop, TEXT("length")}, {bIdle, TEXT("idle")},
  };
  for (const TPair<bool, const TCHAR *> &Check : Checks) {
    if (Check.Key) {
      Out.Add(Check.Value);
    }
  }
  return Out;
}

FPlan Plan(FSpec &Spec, double Budget) {
  FPlan Out;
  const double Began = FPlatformTime::Seconds();
  for (const FPhase &P : Spec.Phases) {
    for (const int32 A : P.Attacks) {
      if (Spec.Attacks[A].Tele < Spec.Rules.MinTelegraph) {
        // No schedule mends a telegraph too short to react to: the attack itself breaks the rule.
        Out.Outcome = EPlan::Impossible;
        Out.Conflict = {TEXT("telegraph")};
        Out.bMinimal = true;
        Out.Why = FString::Printf(TEXT("%s telegraphs for %.1f s, under the %.1f s a player needs"), *Spec.Attacks[A].Name, Spec.Attacks[A].Tele * StepSeconds, Spec.Rules.MinTelegraph * StepSeconds);
        return Out;
      }
    }
  }
  const McpAsp::FResult First = Run(Spec, RuleNames(), Budget);
  if (First.Outcome == McpAsp::EOutcome::Sat && First.Models.Num() > 0) {
    for (FPhase &P : Spec.Phases) {
      P.Loop.SetNum(P.Slots);
    }
    for (const McpAsp::FAtom &Atom : First.Models.Last()) {
      const int32 P = Arg(Atom, 0), S = Arg(Atom, 1) - 1, V = Arg(Atom, 2);
      if (Spec.Phases.IsValidIndex(P) && Spec.Phases[P].Loop.IsValidIndex(S)) {
        (Atom.Name == TEXT("seq") ? Spec.Phases[P].Loop[S].Attack : Spec.Phases[P].Loop[S].Idle) = V;
        Out.Idle += Atom.Name == TEXT("idle") ? V : 0;
      }
    }
    const double Left = Began + Budget - FPlatformTime::Seconds();
    // Proved least when nothing with less idle exists.
    Out.bOptimal = Out.Idle == 0 || (Left > 0.05 && Run(Spec, RuleNames(), Left, FString::Printf(TEXT(":- #sum { D, P, S : idle(P, S, D) } >= %d.\n"), Out.Idle)).Outcome == McpAsp::EOutcome::Unsat);
    Out.Outcome = EPlan::Solved;
    for (int32 P = 0; P < Spec.Phases.Num(); ++P) {
      const TArray<FString> Failed = Broken(Spec, P);
      if (Failed.Num() > 0) {
        Out.Outcome = EPlan::Error;
        Out.Why = FString::Printf(TEXT("The schedule failed the independent check in phase %s (%s)"), *Spec.Phases[P].Name, *FString::Join(Failed, TEXT(", ")));
      }
    }
    Out.Seconds = FPlatformTime::Seconds() - Began;
    return Out;
  }
  if (First.Outcome != McpAsp::EOutcome::Unsat) {
    Out.Outcome = First.Outcome == McpAsp::EOutcome::Timeout ? EPlan::Timeout : EPlan::Error;
    Out.Why = First.Error;
    return Out;
  }
  // Shrink the conflict: a rule whose removal leaves it impossible is not needed for it.
  Out.Outcome = EPlan::Impossible;
  for (const FString &Atom : First.Core) {
    Out.Conflict.Add(Atom.Mid(5).LeftChop(1));
  }
  Out.bMinimal = true;
  for (int32 I = 0; I < Out.Conflict.Num();) {
    TArray<FString> Without = Out.Conflict;
    Without.RemoveAt(I);
    const double Left = Began + Budget - FPlatformTime::Seconds();
    const McpAsp::FResult Try = Left > 0.05 ? Run(Spec, Without, Left) : McpAsp::FResult();
    if (Try.Outcome == McpAsp::EOutcome::Unsat) {
      Out.Conflict = Without;
      continue;
    }
    Out.bMinimal &= Try.Outcome == McpAsp::EOutcome::Sat;
    ++I;
  }
  const TArray<FString> Order = RuleNames();
  Out.Conflict.Sort([&](const FString &A, const FString &B) { return Order.IndexOfByKey(A) < Order.IndexOfByKey(B); });
  Out.Why = Out.Conflict.Num() > 0 ? FString::Printf(TEXT("No loop keeps %s together"), *FString::Join(Out.Conflict, TEXT(", "))) : TEXT("The request's own loops admit no schedule");
  Out.Seconds = FPlatformTime::Seconds() - Began;
  return Out;
}
} // namespace McpBoss

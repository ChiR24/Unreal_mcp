// Copyright (c) 2025 EngineWire Contributors
// The moveset judged as data.
//   frames: startup, active and recovery are at least a frame; the cancel window lies in the move, after its startup.
//   chains: starts and chains name moves; every move can be reached from idle.
//   hitstop: each pause at most 20 frames (a third of a second reads as a hitch), and a move that deals more damage
//     never pauses less than one that deals less (a heavier blow lands harder; Sakurai's hitlag rule).
//   buffer: 3 to 12 frames (50 to 200 ms): shorter drops presses made just early, longer fires stale ones.
//   shake: trauma per hit in [0, 1], and a shake angle of at most 10 degrees.
#include "Domains/Combat/Feel/McpFeelRules.h"

namespace McpFeel {
TArray<FPath> Paths(const FSpec &Spec) {
  TArray<FPath> Ways;
  Ways.SetNum(Spec.Moves.Num());
  TArray<int32> Queue;
  for (int32 I = 0; I < Spec.Starts.Num(); ++I) {
    const int32 M = Spec.Starts[I];
    if (Spec.Moves.IsValidIndex(M) && !Ways[M].bReachable) {
      Ways[M].bReachable = true;
      Ways[M].Start = I;
      Queue.Add(M);
    }
  }
  for (int32 Head = 0; Head < Queue.Num(); ++Head) {
    const int32 From = Queue[Head];
    for (int32 Input = 0; Input < Spec.Moves[From].Chain.Num(); ++Input) {
      const int32 To = Spec.Moves[From].Chain[Input];
      if (Spec.Moves.IsValidIndex(To) && !Ways[To].bReachable) {
        Ways[To] = Ways[From];
        Ways[To].Hops.Add({From, Input});
        Queue.Add(To);
      }
    }
  }
  return Ways;
}

void JudgeData(const FSpec &Spec, const TArray<FPath> &Ways, FMcpRuleJudge &Judge) {
  for (int32 I = 0; I < Spec.Moves.Num(); ++I) {
    const FMove &M = Spec.Moves[I];
    Judge(TEXT("frames"), M.Startup >= 1 && M.Active >= 1 && M.Recovery >= 1,
          FString::Printf(TEXT("%s: startup %d, active %d, recovery %d (each at least 1)"), *M.Name, M.Startup, M.Active, M.Recovery));
    Judge(TEXT("frames"), M.CancelFrom >= M.Startup && M.CancelFrom <= M.CancelTo && M.CancelTo < M.Total(),
          FString::Printf(TEXT("%s: the cancel window %d..%d is not within frames %d..%d"), *M.Name, M.CancelFrom, M.CancelTo, M.Startup, M.Total() - 1));
    bool bChains = M.Chain.Num() == Spec.Keys.Num();
    for (const int32 To : M.Chain) {
      bChains = bChains && (To == INDEX_NONE || Spec.Moves.IsValidIndex(To));
    }
    Judge(TEXT("chains"), bChains, FString::Printf(TEXT("%s: a chain names no move, or there is not one per input"), *M.Name));
    Judge(TEXT("chains"), Ways[I].bReachable, FString::Printf(TEXT("%s cannot be reached: no input starts it and no chain leads to it"), *M.Name));
    Judge(TEXT("hitstop"), M.Hitstop >= 0 && M.Hitstop <= 20, FString::Printf(TEXT("%s pauses %d frames (at most 20)"), *M.Name, M.Hitstop));
    for (const FMove &Other : Spec.Moves) {
      if (Other.Damage < M.Damage) {
        Judge(TEXT("hitstop"), M.Hitstop >= Other.Hitstop,
              FString::Printf(TEXT("%s deals %g and pauses %d frames, less than %s (%g, %d frames)"), *M.Name, M.Damage, M.Hitstop, *Other.Name, Other.Damage, Other.Hitstop));
      }
    }
    Judge(TEXT("shake"), M.Shake >= 0 && M.Shake <= 1, FString::Printf(TEXT("%s adds trauma %g (0 to 1)"), *M.Name, M.Shake));
  }
  for (int32 I = 0; I < Spec.Starts.Num(); ++I) {
    Judge(TEXT("chains"), Spec.Starts[I] == INDEX_NONE || Spec.Moves.IsValidIndex(Spec.Starts[I]), FString::Printf(TEXT("input %d starts no move that exists"), I));
  }
  Judge(TEXT("buffer"), Spec.Buffer >= 3 && Spec.Buffer <= 12, FString::Printf(TEXT("the buffer holds a press %d frames (3 to 12)"), Spec.Buffer));
  Judge(TEXT("shake"), Spec.ShakeAngle >= 0 && Spec.ShakeAngle <= 10, FString::Printf(TEXT("the shake turns the camera up to %g degrees (at most 10)"), Spec.ShakeAngle));
}
} // namespace McpFeel

// Copyright (c) 2025 EngineWire Contributors
// compile_combat_feel's Play test (keepPlayTest, McpPlayTests::KeepCompiled): what the model says of each pawn with the
// moveset in the running game, the player's own among them when the level's game mode gives one, whatever is pressed.
// The move is idle (-1) or one of the moveset, its frame within the longest move, the buffer holds no input or one of
// them, the hit pause is at most the longest hitstop, and the camera trauma stays in 0..1.
// The pawn the player plays (the game mode's pawn, or one placed to be possessed by player 0) is also driven: the test
// presses the first input that starts a move from idle, and states the model's trajectory from that press, stepped at
// 60 Hz (with a target in reach, only up to the move's first striking frame, which no target changes): the move it is
// in over time (idle before, the move, idle after) and its frame against the clock. The press reaches a step within two game frames, and the step clock's phase is unknown, so the trajectory
// holds where every such start agrees, and the frame within the spread of those starts.
#include "Domains/Combat/Feel/McpFeel.h"
#include "Domains/Combat/Feel/McpFeelVars.h"
#include "Domains/Play/Tests/McpPlayTests.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerStart.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpFeel {
namespace {
constexpr double PressAt = 1.0, GameFps = 20.0;

// The pawn the player drives, and where it begins: "player" from the level's one Player Start, or a placed pawn that
// player 0 possesses. False when none, or when the player could begin at several places.
bool Driven(UWorld &World, const UClass &Class, FString &OutName, FVector &OutFrom) {
  if (McpPlayTests::Subjects(World, Class).Contains(TEXT("player"))) {
    int32 Starts = 0;
    for (TActorIterator<APlayerStart> It(&World); It; ++It, ++Starts) {
      OutFrom = It->GetActorLocation();
    }
    OutName = TEXT("player");
    return Starts == 1;
  }
  for (TActorIterator<APawn> It(&World, const_cast<UClass *>(&Class)); It; ++It) {
    if (It->AutoPossessPlayer == EAutoReceiveInput::Player0) {
      OutName = It->GetActorLabel();
      OutFrom = It->GetActorLocation();
      return true;
    }
  }
  return false;
}

// Whether a target's body could be in reach of the driven pawn: a pawn of the target class placed near where it begins, or a
// Player Start near it where the game mode may spawn its default pawn. Near is any move's range and height to the body,
// as the strike rule measures them (InArc, in any direction), with 300 cm of room on each for either to move. The game
// strikes a target in any level: with one loaded that the caller may not read, a target may be near, and nothing says where.
bool TargetNear(UWorld &World, const FSpec &Spec, const FString &Name, const FVector &From) {
  constexpr double Room = 300.0;
  UClass *Target = LoadObject<UClass>(nullptr, *Spec.TargetClass);
  for (TActorIterator<AActor> It(&World); It; ++It) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      return true;
    }
    const bool bCandidate = (Target && It->IsA(Target)) || It->IsA<APlayerStart>();
    if (!bCandidate || It->GetActorLabel() == Name || (Name == TEXT("player") && It->IsA<APlayerStart>())) {
      continue;
    }
    const FVector Offset = CentreOf(**It) - From, Body = BodyOf(**It);
    for (const FMove &M : Spec.Moves) {
      if (Offset.Size2D() - FMath::Min(Body.X, Body.Y) <= M.Range + Room && FMath::Abs(Offset.Z) - Body.Z <= M.Height + Room) {
        return true;
      }
    }
  }
  return false;
}

FString Offset(int32 D) { return D >= 0 ? FString::Printf(TEXT("- %d"), D) : FString::Printf(TEXT("+ %d"), -D); }

// The model's trajectory from a press of Input at PressAt: the move over time where every start agrees, the frame
// against floor((t - PressAt) * 60) within the starts' spread.
void Trajectory(const FSpec &Spec, int32 Input, const FString &Name, double Until, TArray<FString> &Out) {
  const int32 Lag = FMath::CeilToInt(2.0 * 60.0 / GameFps); // steps between the press and the step that takes it
  int32 Longest = 0;
  for (const FMove &M : Spec.Moves) {
    Longest = FMath::Max(Longest, M.Total());
  }
  TArray<FState> Traj = {FState()};
  for (int32 K = 1; K <= Longest * 3 + Lag + 60; ++K) {
    FState S = Traj.Last();
    Step(Spec, K == 1 ? Input : INDEX_NONE, [](int32) { return TArray<int32>(); }, S);
    Traj.Add(S);
  }
  const auto At = [&Traj](int32 K) { return Traj[FMath::Clamp(K, 0, Traj.Num() - 1)]; };
  const double From = 0.5, To = FMath::Min(Until, PressAt + (Traj.Num() - Lag - 4) / 60.0);
  int32 RunMove = -2, Dmin = 0, Dmax = 0;
  double RunFrom = 0, RunTo = 0;
  const auto Close = [&]() {
    if (RunMove >= -1 && RunTo - RunFrom >= 0.1) {
      Out.Add(FString::Printf(TEXT("inPlay during %.4f..%.4f: %s.%s == %d"), RunFrom, RunTo, *Name, Vars::Move, RunMove));
      if (RunMove >= 0) {
        Out.Add(FString::Printf(TEXT("inPlay during %.4f..%.4f: %s.%s in floor((t - %g) * 60) %s .. floor((t - %g) * 60) %s"), RunFrom, RunTo, *Name,
                                Vars::Frame, PressAt, *Offset(Dmax), PressAt, *Offset(Dmin)));
      }
    }
    RunMove = -2;
  };
  for (double T = From; T <= To; T += 1.0 / 120.0) {
    const int32 U = FMath::FloorToInt((T - PressAt) * 60.0 + 1e-9);
    int32 Move = At(U + 2).Move, Lo = TNumericLimits<int32>::Max(), Hi = TNumericLimits<int32>::Lowest();
    for (int32 K = U - Lag; K <= U + 2; ++K) {
      Move = At(K).Move == Move ? Move : -2;
      Lo = FMath::Min(Lo, U - At(K).Frame);
      Hi = FMath::Max(Hi, U - At(K).Frame);
    }
    if (Move != RunMove || Move == -2) {
      Close();
      RunMove = Move;
      RunFrom = T;
      Dmin = Lo;
      Dmax = Hi;
    }
    RunTo = T;
    Dmin = FMath::Min(Dmin, Lo);
    Dmax = FMath::Max(Dmax, Hi);
  }
  Close();
}
} // namespace

TArray<FString> PlayFacts(UWorld &World, const UClass &Class, TArray<McpPlayTests::FPress> &OutInputs) {
  TArray<FString> Out;
  FSpec Spec;
  if (!ReadClass(Class, Spec) || Spec.Moves.Num() == 0) {
    return Out;
  }
  int32 Longest = 0, Hitstop = 0;
  for (const FMove &M : Spec.Moves) {
    Longest = FMath::Max(Longest, M.Total());
    Hitstop = FMath::Max(Hitstop, M.Hitstop);
  }
  for (const FString &Name : McpPlayTests::Subjects(World, Class)) {
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in -1..%d"), *Name, Vars::Move, Spec.Moves.Num() - 1));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in 0..%d"), *Name, Vars::Frame, Longest));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in -1..%d"), *Name, Vars::Buffered, Spec.Keys.Num() - 1));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in 0..%d"), *Name, Vars::Freeze, Hitstop));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in 0..1"), *Name, Vars::Trauma));
  }
  FString Name;
  FVector From = FVector::ZeroVector;
  const int32 Input = Spec.Starts.IndexOfByPredicate([](int32 Move) { return Move >= 0; });
  if (Input == INDEX_NONE || !Driven(World, Class, Name, From)) {
    return Out;
  }
  // With a target in reach the swing may land, and a hit pause and knockback follow from where the target is then: the
  // trajectory is stated up to the first frame the move can strike, which no target changes.
  const double Until = TargetNear(World, Spec, Name, From) ? PressAt + Spec.Moves[Spec.Starts[Input]].Startup / 60.0 : TNumericLimits<double>::Max();
  McpPlayTests::FPress Press;
  Press.Key = Spec.Keys[Input];
  Press.At = PressAt;
  Press.HoldSeconds = 0.1;
  OutInputs.Add(Press);
  Trajectory(Spec, Input, Name, Until, Out);
  return Out;
}
} // namespace McpFeel

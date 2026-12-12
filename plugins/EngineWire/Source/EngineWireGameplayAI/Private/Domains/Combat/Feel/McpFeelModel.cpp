// Copyright (c) 2025 EngineWire Contributors
// The combat feel model: one 60 Hz step of the moveset, as the Blueprint's CombatStep runs it.
#include "Domains/Combat/Feel/McpFeel.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"

namespace McpFeel {
namespace {
void Start(int32 To, FState &S) {
  S.Move = To;
  S.Frame = 0;
  S.Buffered = INDEX_NONE;
  S.HitThisSwing.Reset();
}

void Strike(const FSpec &Spec, FShape InShape, FState &S) {
  const FMove &M = Spec.Moves[S.Move];
  TArray<int32> New;
  for (const int32 T : InShape(S.Move)) {
    if (!S.HitThisSwing.Contains(T)) {
      S.HitThisSwing.Add(T);
      New.Add(T);
    }
  }
  if (New.Num() == 0) {
    return;
  }
  S.Hits += New.Num();
  S.Trauma = FMath::Min(1.0, S.Trauma + M.Shake);
  if (M.Hitstop > 0) {
    S.Freeze = M.Hitstop;
    S.Frozen.Append(New);
  }
}

void Decay(const FSpec &Spec, FState &S) { S.Trauma = FMath::Max(0.0, S.Trauma - Spec.ShakeDecay * StepSeconds); }

bool SameSet(const TArray<int32> &A, const TArray<int32> &B) {
  if (A.Num() != B.Num()) {
    return false;
  }
  for (const int32 X : A) {
    if (!B.Contains(X)) {
      return false;
    }
  }
  return true;
}
} // namespace

void Step(const FSpec &Spec, int32 Input, FShape InShape, FState &S) {
  if (Input >= 0) {
    S.Buffered = Input;
    S.BufferAge = 0;
  }
  // A hit pause: time stands still for the swing; a press is still buffered.
  if (S.Freeze > 0) {
    if (--S.Freeze == 0) {
      S.Frozen.Reset();
    }
    Decay(Spec, S);
    return;
  }
  if (S.Move >= 0) {
    const FMove &M = Spec.Moves[S.Move];
    if (++S.Frame >= M.Total()) {
      S.Move = INDEX_NONE;
      S.Frame = 0;
    } else if (S.Buffered >= 0 && S.Frame >= M.CancelFrom && S.Frame <= M.CancelTo && M.Chain[S.Buffered] >= 0) {
      Start(M.Chain[S.Buffered], S);
    }
  }
  if (S.Move < 0 && S.Buffered >= 0 && Spec.Starts[S.Buffered] >= 0) {
    Start(Spec.Starts[S.Buffered], S);
  }
  if (S.Move >= 0 && S.Frame >= Spec.Moves[S.Move].Startup && S.Frame < Spec.Moves[S.Move].Startup + Spec.Moves[S.Move].Active) {
    Strike(Spec, InShape, S);
  }
  if (S.Buffered >= 0 && ++S.BufferAge > Spec.Buffer) {
    S.Buffered = INDEX_NONE;
  }
  Decay(Spec, S);
}

bool InArc(const FMove &Move, const FVector &Forward, const FVector &Offset, const FVector &Body) {
  const double Distance = Offset.Size2D();
  const double Cos = FMath::Cos(UE_DOUBLE_PI / (180.0) * (Move.Arc / 2.0));
  const double Dot = FVector2D::DotProduct(FVector2D(Forward), FVector2D(Offset));
  return FMath::Abs(Offset.Z) - Body.Z <= Move.Height && Distance - FMath::Min(Body.X, Body.Y) <= Move.Range && Dot >= Cos * Distance * FVector2D(Forward).Size();
}

FVector BodyOf(const AActor &Target) {
  const USceneComponent *Root = Target.GetRootComponent();
  return Root ? FVector(Root->Bounds.BoxExtent) : FVector::ZeroVector;
}

FVector CentreOf(const AActor &Target) {
  const USceneComponent *Root = Target.GetRootComponent();
  return Root ? FVector(Root->Bounds.Origin) : Target.GetActorLocation();
}

bool Same(const FState &Model, const FState &Real, FString &OutWhy) {
  struct FField {
    const TCHAR *Name;
    int32 Model, Real;
  };
  const FField Ints[] = {{TEXT("Move"), Model.Move, Real.Move},           {TEXT("Frame"), Model.Frame, Real.Frame},
                         {TEXT("Buffered"), Model.Buffered, Real.Buffered}, {TEXT("BufferAge"), Model.BufferAge, Real.BufferAge},
                         {TEXT("Freeze"), Model.Freeze, Real.Freeze},       {TEXT("Hits"), Model.Hits, Real.Hits}};
  for (const FField &Each : Ints) {
    if (Each.Model != Each.Real) {
      OutWhy = FString::Printf(TEXT("%s is %d, the model says %d"), Each.Name, Each.Real, Each.Model);
      return false;
    }
  }
  if (!FMath::IsNearlyEqual(Model.Trauma, Real.Trauma, 1e-6)) {
    OutWhy = FString::Printf(TEXT("Trauma is %.6f, the model says %.6f"), Real.Trauma, Model.Trauma);
    return false;
  }
  if (!SameSet(Model.HitThisSwing, Real.HitThisSwing)) {
    OutWhy = FString::Printf(TEXT("the swing hit %d target(s), the model says %d"), Real.HitThisSwing.Num(), Model.HitThisSwing.Num());
    return false;
  }
  if (!SameSet(Model.Frozen, Real.Frozen)) {
    OutWhy = FString::Printf(TEXT("%d target(s) are slowed by the hit pause, the model says %d"), Real.Frozen.Num(), Model.Frozen.Num());
    return false;
  }
  OutWhy.Reset();
  return true;
}

FSpec Defaults() {
  FSpec Spec;
  Spec.Keys = {TEXT("LeftMouseButton"), TEXT("RightMouseButton")};
  auto Add = [&Spec](const TCHAR *Name, int32 Startup, int32 Active, int32 Recovery, double Damage, double Range, double Arc, double Knock, double Lift,
                     int32 Hitstop, double Shake, int32 Light, int32 Heavy) {
    FMove &M = Spec.Moves.AddDefaulted_GetRef();
    M.Name = Name;
    M.Startup = Startup;
    M.Active = Active;
    M.Recovery = Recovery;
    M.CancelFrom = Startup + Active;
    M.CancelTo = M.Total() - 1;
    M.Damage = Damage;
    M.Range = Range;
    M.Arc = Arc;
    M.Knock = Knock;
    M.Lift = Lift;
    M.Hitstop = Hitstop;
    M.Shake = Shake;
    M.Chain = {Light, Heavy};
  };
  // Jab, Cross and Hook chain on the light input; Jab and Cross cancel into Heavy.
  Add(TEXT("Jab"), 4, 3, 12, 8, 150, 90, 150, 0, 5, 0.25, 1, 3);
  Add(TEXT("Cross"), 5, 3, 14, 10, 160, 90, 200, 0, 6, 0.3, 2, 3);
  Add(TEXT("Hook"), 7, 4, 20, 16, 170, 140, 600, 150, 8, 0.45, INDEX_NONE, INDEX_NONE);
  Add(TEXT("Heavy"), 14, 5, 26, 28, 190, 70, 900, 250, 11, 0.7, INDEX_NONE, INDEX_NONE);
  Spec.Starts = {0, 3};
  return Spec;
}
} // namespace McpFeel

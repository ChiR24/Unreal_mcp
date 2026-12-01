// Copyright (c) 2025 EngineWire Contributors
// The audit's drive of the soldier's planner graphs: its state arrays written and read by reflection, and its
// functions run on a probe in the editor world.
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "UObject/Script.h"

namespace McpTactics {
namespace {
bool Call(AActor &Soldier, const TCHAR *Name) {
  UFunction *Fn = Soldier.FindFunction(Name);
  if (!Fn) {
    return false;
  }
  FMcpScopedParamBlock Params(Fn);
  FEditorScriptExecutionGuard Guarded;
  Soldier.ProcessEvent(Fn, Params.Data());
  return true;
}

// An array variable of the soldier as a helper over its storage, or none when it is missing or of another inner type.
template <typename TInner> bool ArrayAt(AActor &Soldier, const TCHAR *Name, TFunctionRef<void(FScriptArrayHelper &, const TInner &)> Use) {
  const FArrayProperty *P = CastField<FArrayProperty>(Soldier.GetClass()->FindPropertyByName(Name));
  const TInner *Inner = P ? CastField<TInner>(P->Inner) : nullptr;
  if (!Inner) {
    return false;
  }
  FScriptArrayHelper Array(P, P->ContainerPtrToValuePtr<void>(&Soldier));
  Use(Array, *Inner);
  return true;
}
bool WriteBools(AActor &Soldier, const TCHAR *Name, const TArray<bool> &Values) {
  return ArrayAt<FBoolProperty>(Soldier, Name, [&](FScriptArrayHelper &A, const FBoolProperty &Inner) {
    A.Resize(Values.Num());
    for (int32 I = 0; I < Values.Num(); ++I) {
      Inner.SetPropertyValue(A.GetRawPtr(I), Values[I]);
    }
  });
}
bool ReadBools(AActor &Soldier, const TCHAR *Name, TArray<bool> &Out) {
  return ArrayAt<FBoolProperty>(Soldier, Name, [&](FScriptArrayHelper &A, const FBoolProperty &Inner) {
    Out.Reset();
    for (int32 I = 0; I < A.Num(); ++I) {
      Out.Add(Inner.GetPropertyValue(A.GetRawPtr(I)));
    }
  });
}
bool WriteInts(AActor &Soldier, const TCHAR *Name, const TArray<int32> &Values) {
  return ArrayAt<FIntProperty>(Soldier, Name, [&](FScriptArrayHelper &A, const FIntProperty &Inner) {
    A.Resize(Values.Num());
    for (int32 I = 0; I < Values.Num(); ++I) {
      Inner.SetPropertyValue(A.GetRawPtr(I), Values[I]);
    }
  });
}
bool ReadInts(AActor &Soldier, const TCHAR *Name, TArray<int32> &Out) {
  return ArrayAt<FIntProperty>(Soldier, Name, [&](FScriptArrayHelper &A, const FIntProperty &Inner) {
    Out.Reset();
    for (int32 I = 0; I < A.Num(); ++I) {
      Out.Add(Inner.GetPropertyValue(A.GetRawPtr(I)));
    }
  });
}
bool WriteReals(AActor &Soldier, const TCHAR *Name, const TArray<double> &Values) {
  return ArrayAt<FDoubleProperty>(Soldier, Name, [&](FScriptArrayHelper &A, const FDoubleProperty &Inner) {
    A.Resize(Values.Num());
    for (int32 I = 0; I < Values.Num(); ++I) {
      Inner.SetPropertyValue(A.GetRawPtr(I), Values[I]);
    }
  });
}
bool ReadReals(AActor &Soldier, const TCHAR *Name, TArray<double> &Out) {
  return ArrayAt<FDoubleProperty>(Soldier, Name, [&](FScriptArrayHelper &A, const FDoubleProperty &Inner) {
    Out.Reset();
    for (int32 I = 0; I < A.Num(); ++I) {
      Out.Add(Inner.GetPropertyValue(A.GetRawPtr(I)));
    }
  });
}
bool WriteVectors(AActor &Soldier, const TCHAR *Name, const TArray<FVector> &Values) {
  return ArrayAt<FStructProperty>(Soldier, Name, [&](FScriptArrayHelper &A, const FStructProperty &Inner) {
    A.Resize(Values.Num());
    for (int32 I = 0; I < Values.Num(); ++I) {
      Inner.CopySingleValue(A.GetRawPtr(I), &Values[I]);
    }
  });
}
// A scalar variable of the soldier: TProp's value at Name, written when Write, else read into Value.
template <typename TProp, typename TValue> bool Scalar(AActor &Soldier, const TCHAR *Name, TValue &Value, bool bWrite) {
  const TProp *P = CastField<TProp>(Soldier.GetClass()->FindPropertyByName(Name));
  if (P && bWrite) {
    P->SetPropertyValue_InContainer(&Soldier, Value);
  } else if (P) {
    Value = P->GetPropertyValue_InContainer(&Soldier);
  }
  return P != nullptr;
}
} // namespace

bool CallAssign(AActor &Soldier, const FSquad &Squad, int32 Budget, FAssignment &Out) {
  TArray<FVector> At;
  TArray<int32> Owner, PointOf;
  TArray<double> Cost;
  for (int32 M = 0; M < Squad.Cost.Num(); ++M) {
    for (int32 P = 0; P < Squad.Cost[M].Num(); ++P) {
      if (Squad.Cost[M][P] >= 0) {
        At.Add(Squad.Points[P]);
        Owner.Add(M);
        Cost.Add(Squad.Cost[M][P]);
        PointOf.Add(P);
      }
    }
  }
  int32 Soldiers = Squad.Cost.Num();
  double Spacing = Squad.Spacing;
  bool bSolving = false;
  if (!WriteVectors(Soldier, Vars::At, At) || !WriteInts(Soldier, Vars::Owner, Owner) || !WriteReals(Soldier, Vars::Cost, Cost) ||
      !Scalar<FIntProperty>(Soldier, Vars::Soldiers, Soldiers, true) || !Scalar<FIntProperty>(Soldier, Vars::Budget, Budget, true) ||
      !Scalar<FDoubleProperty>(Soldier, Vars::Spacing, Spacing, true) || !Call(Soldier, PlanGraph::Prepare)) {
    return false;
  }
  // A slice a call, as the leader runs it a frame at a time; the budget bounds the slices.
  for (int64 Slices = 0; Slices <= int64(Budget) + 1; ++Slices) {
    if (!Call(Soldier, PlanGraph::Search) || !Scalar<FBoolProperty>(Soldier, Vars::Solving, bSolving, false) || !bSolving) {
      break;
    }
  }
  TArray<int32> Pick;
  int32 Nodes = 0;
  if (bSolving || !ReadInts(Soldier, Vars::Pick, Pick) || Pick.Num() != Soldiers || !Scalar<FIntProperty>(Soldier, Vars::Nodes, Nodes, false)) {
    return false;
  }
  Out = FAssignment();
  Out.Nodes = Nodes;
  Out.bProved = Nodes <= Budget;
  for (int32 M = 0; M < Soldiers; ++M) {
    Out.Pick.Add(Pick[M] >= 0 && Pick[M] < PointOf.Num() ? PointOf[Pick[M]] : INDEX_NONE);
    if (Out.Pick.Last() != INDEX_NONE) {
      ++Out.Covered;
      Out.Total += Squad.Cost[M][Out.Pick.Last()];
    }
  }
  return true;
}

bool CallDecide(AActor &Soldier, const FSquadState &State, TArray<int32> &OutOrders) {
  const bool bWritten = WriteBools(Soldier, Vars::Hidden, State.Hidden) && WriteBools(Soldier, Vars::Peek, State.Peek) &&
                        WriteBools(Soldier, Vars::Moving, State.Moving) && WriteReals(Soldier, Vars::Dist, State.Dist) && WriteInts(Soldier, Vars::Now, State.Now);
  return bWritten && Call(Soldier, PlanGraph::Decide) && ReadInts(Soldier, Vars::Next, OutOrders);
}

bool CallGather(AActor &Soldier, TArray<APawn *> &OutSquad, FSquadState &OutState, AActor *&OutFoe) {
  if (!Call(Soldier, PlanGraph::Gather)) {
    return false;
  }
  OutSquad.Reset();
  const FArrayProperty *P = CastField<FArrayProperty>(Soldier.GetClass()->FindPropertyByName(Vars::Squad));
  const FObjectPropertyBase *Inner = P ? CastField<FObjectPropertyBase>(P->Inner) : nullptr;
  if (Inner) {
    FScriptArrayHelper Array(P, P->ContainerPtrToValuePtr<void>(&Soldier));
    for (int32 I = 0; I < Array.Num(); ++I) {
      OutSquad.Add(Cast<APawn>(Inner->GetObjectPropertyValue(Array.GetRawPtr(I))));
    }
  }
  const FObjectPropertyBase *Foe = CastField<FObjectPropertyBase>(Soldier.GetClass()->FindPropertyByName(Vars::Foe));
  OutFoe = Foe ? Cast<AActor>(Foe->GetObjectPropertyValue_InContainer(&Soldier)) : nullptr;
  return Inner && ReadBools(Soldier, Vars::Hidden, OutState.Hidden) && ReadBools(Soldier, Vars::Peek, OutState.Peek) &&
         ReadBools(Soldier, Vars::Moving, OutState.Moving) && ReadReals(Soldier, Vars::Dist, OutState.Dist) && ReadInts(Soldier, Vars::Now, OutState.Now);
}

bool CallFireAt(AActor &Soldier, double Now, bool &bOutFiring, bool &bOutTrigger, bool &bOutArmed) {
  UFunction *Fn = Soldier.FindFunction(PlanGraph::FireAt);
  const FDoubleProperty *At = Fn ? CastField<FDoubleProperty>(Fn->FindPropertyByName(TEXT("Now"))) : nullptr;
  if (!At) {
    return false;
  }
  FMcpScopedParamBlock Params(Fn);
  At->SetPropertyValue_InContainer(Params.Data(), Now);
  {
    FEditorScriptExecutionGuard Guarded;
    Soldier.ProcessEvent(Fn, Params.Data());
  }
  bOutTrigger = false;
  bOutArmed = Scalar<FBoolProperty>(Soldier, WeaponTrigger, bOutTrigger, false);
  return Scalar<FBoolProperty>(Soldier, Vars::Firing, bOutFiring, false);
}

bool ReadCrouch(AActor &Soldier, bool &bOutCrouching, bool &bOutWants) {
  const ACharacter *Character = Cast<ACharacter>(&Soldier);
  bOutWants = Character && Character->GetCharacterMovement() && Character->GetCharacterMovement()->bWantsToCrouch;
  return Scalar<FBoolProperty>(Soldier, Vars::Crouching, bOutCrouching, false);
}
} // namespace McpTactics

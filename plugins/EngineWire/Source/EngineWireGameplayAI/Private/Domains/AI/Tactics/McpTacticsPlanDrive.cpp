// Copyright (c) 2025 EngineWire Contributors
// The audit's drive of the soldier's planner graphs: its state arrays written and read by reflection, and its
// functions run on a probe in the editor world.
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "GameFramework/Actor.h"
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
} // namespace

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
} // namespace McpTactics

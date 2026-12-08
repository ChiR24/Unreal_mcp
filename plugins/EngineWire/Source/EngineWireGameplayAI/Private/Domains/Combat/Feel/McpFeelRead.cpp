// Copyright (c) 2025 EngineWire Contributors
// The moveset a request asks for (over the defaults), and the one a compiled class holds in its variables.
#include "Domains/Combat/Feel/McpFeel.h"
#include "Domains/Combat/Feel/McpFeelVars.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpFeel {
namespace {
// Field of Row, when present, into Out within [Min, Max]; false with the reason otherwise.
template <typename T> bool Number(const TSharedPtr<FJsonObject> &Row, const TCHAR *Field, double Min, double Max, T &Out, const FString &Where, FString &OutWhy) {
  double Value = 0;
  if (!Row->TryGetNumberField(Field, Value)) {
    return true;
  }
  if (!(Value >= Min && Value <= Max)) {
    OutWhy = FString::Printf(TEXT("%s%s must lie in [%g, %g]"), *Where, Field, Min, Max);
    return false;
  }
  Out = static_cast<T>(Value);
  return true;
}

int32 MoveNamed(const FSpec &Spec, const FString &Name) {
  return Spec.Moves.IndexOfByPredicate([&Name](const FMove &M) { return M.Name.Equals(Name, ESearchCase::IgnoreCase); });
}

bool ReadMoves(const TArray<TSharedPtr<FJsonValue>> &Rows, int32 Inputs, FSpec &Spec, FString &OutWhy) {
  Spec.Moves.Reset();
  for (int32 I = 0; I < Rows.Num(); ++I) {
    const TSharedPtr<FJsonObject> Row = Rows[I].IsValid() ? Rows[I]->AsObject() : nullptr;
    FMove &M = Spec.Moves.AddDefaulted_GetRef();
    M.Name = Row ? GetJsonStringField(Row, TEXT("name")) : FString();
    if (M.Name.IsEmpty() || MoveNamed(Spec, M.Name) != I) {
      OutWhy = FString::Printf(TEXT("moves[%d] needs a name of its own"), I);
      return false;
    }
    const FString W = FString::Printf(TEXT("moves[%d]."), I);
    bool bHitstop = Row->HasField(TEXT("hitstop"));
    if (!Number(Row, TEXT("startup"), 1, 120, M.Startup, W, OutWhy) || !Number(Row, TEXT("active"), 1, 120, M.Active, W, OutWhy) ||
        !Number(Row, TEXT("recovery"), 1, 240, M.Recovery, W, OutWhy) || !Number(Row, TEXT("damage"), 0, 100000, M.Damage, W, OutWhy) ||
        !Number(Row, TEXT("range"), 10, 5000, M.Range, W, OutWhy) || !Number(Row, TEXT("arc"), 1, 360, M.Arc, W, OutWhy) ||
        !Number(Row, TEXT("height"), 10, 2000, M.Height, W, OutWhy) || !Number(Row, TEXT("knockback"), 0, 10000, M.Knock, W, OutWhy) ||
        !Number(Row, TEXT("lift"), 0, 10000, M.Lift, W, OutWhy) || !Number(Row, TEXT("hitstop"), 0, 60, M.Hitstop, W, OutWhy) ||
        !Number(Row, TEXT("shake"), 0, 1, M.Shake, W, OutWhy)) {
      return false;
    }
    // Unset, the hit pause grows with damage, as a heavier blow should land harder.
    M.Hitstop = bHitstop ? M.Hitstop : FMath::Clamp(FMath::RoundToInt(4.0 + 0.25 * M.Damage), 2, 20);
    M.CancelFrom = M.Startup + M.Active;
    M.CancelTo = M.Total() - 1;
    if (!Number(Row, TEXT("cancelFrom"), 0, M.Total() - 1, M.CancelFrom, W, OutWhy) || !Number(Row, TEXT("cancelTo"), 0, M.Total() - 1, M.CancelTo, W, OutWhy)) {
      return false;
    }
    if (M.CancelFrom > M.CancelTo) {
      OutWhy = FString::Printf(TEXT("%scancelFrom is after cancelTo"), *W);
      return false;
    }
    M.Chain.Init(INDEX_NONE, Inputs);
  }
  // Chains name moves, so they are read once every move is known.
  for (int32 I = 0; I < Rows.Num(); ++I) {
    const TArray<TSharedPtr<FJsonValue>> *Links = nullptr;
    if (!Rows[I]->AsObject()->TryGetArrayField(TEXT("chain"), Links)) {
      continue;
    }
    for (const TSharedPtr<FJsonValue> &Value : *Links) {
      const TSharedPtr<FJsonObject> Link = Value.IsValid() ? Value->AsObject() : nullptr;
      const int32 Input = Link ? GetJsonIntField(Link, TEXT("input"), 0) : -1;
      const int32 To = Link ? MoveNamed(Spec, GetJsonStringField(Link, TEXT("to"))) : INDEX_NONE;
      if (Input < 0 || Input >= Inputs || To == INDEX_NONE) {
        OutWhy = FString::Printf(TEXT("moves[%d].chain needs {input: 0..%d, to: a move's name}"), I, Inputs - 1);
        return false;
      }
      Spec.Moves[I].Chain[Input] = To;
    }
  }
  return true;
}
} // namespace

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out = Defaults();
  const TArray<TSharedPtr<FJsonValue>> *Inputs = nullptr, *Moves = nullptr;
  const bool bInputs = Payload->TryGetArrayField(TEXT("inputs"), Inputs);
  const bool bMoves = Payload->TryGetArrayField(TEXT("moves"), Moves);
  if ((bInputs && (Inputs->Num() < 1 || Inputs->Num() > MaxInputs)) || (bMoves && (Moves->Num() < 1 || Moves->Num() > MaxMoves))) {
    OutWhy = FString::Printf(TEXT("inputs holds 1 to %d entries and moves 1 to %d"), MaxInputs, MaxMoves);
    return false;
  }
  const int32 InputCount = bInputs ? Inputs->Num() : (bMoves ? 1 : Out.Keys.Num());
  if (bMoves && !ReadMoves(*Moves, InputCount, Out, OutWhy)) {
    return false;
  }
  if (!bMoves && InputCount != Out.Keys.Num()) {
    OutWhy = TEXT("the default moveset takes two inputs (light, heavy); give moves to use another number");
    return false;
  }
  if (bMoves || bInputs) {
    Out.Keys.Init(TEXT("LeftMouseButton"), InputCount);
    Out.Starts.Init(bMoves ? INDEX_NONE : 0, InputCount);
    Out.Starts[0] = bMoves ? 0 : Out.Starts[0];
  }
  for (int32 I = 0; bInputs && I < Inputs->Num(); ++I) {
    const TSharedPtr<FJsonObject> Row = (*Inputs)[I].IsValid() ? (*Inputs)[I]->AsObject() : nullptr;
    Out.Keys[I] = Row ? GetJsonStringField(Row, TEXT("key")) : FString();
    const FString Starts = Row ? GetJsonStringField(Row, TEXT("starts")) : FString();
    Out.Starts[I] = Starts.IsEmpty() ? (bMoves ? INDEX_NONE : Defaults().Starts[I]) : MoveNamed(Out, Starts);
    if (Out.Keys[I].IsEmpty() || (!Starts.IsEmpty() && Out.Starts[I] == INDEX_NONE)) {
      OutWhy = FString::Printf(TEXT("inputs[%d] needs a key, and starts, when given, names a move"), I);
      return false;
    }
  }
  if (Out.Starts.FindByPredicate([](int32 S) { return S >= 0; }) == nullptr) {
    OutWhy = TEXT("no input starts a move from idle");
    return false;
  }
  const FString W;
  return Number(Payload, TEXT("buffer"), 0, 30, Out.Buffer, W, OutWhy) && Number(Payload, TEXT("shakeAngle"), 0, 30, Out.ShakeAngle, W, OutWhy) &&
         Number(Payload, TEXT("shakeDecay"), 0.1, 10, Out.ShakeDecay, W, OutWhy) &&
         Number(Payload, TEXT("freezeDilation"), 0.01, 1, Out.FreezeDilation, W, OutWhy);
}

bool ReadClass(const UClass &Class, FSpec &Out) {
  const UObject *Cdo = Class.GetDefaultObject();
  McpRecipeSteps::FVars V(Class, Cdo);
  TArray<FString> Names;
  if (!V.Strings(Vars::Names, Names) || Names.Num() == 0) {
    return false;
  }
  Out = FSpec();
  Out.Moves.SetNum(Names.Num());
  bool bOk = V.Strings(Vars::Keys, Out.Keys) && V.Ints(Vars::Starts, Out.Starts) && Out.Keys.Num() == Out.Starts.Num();
  TArray<int32> Chain;
  bOk = bOk && V.Ints(Vars::Chain, Chain) && Chain.Num() == Names.Num() * Out.Keys.Num();
  for (int32 I = 0; bOk && I < Names.Num(); ++I) {
    FMove &M = Out.Moves[I];
    M.Name = Names[I];
    bOk = V.Int(Vars::Startup, I, M.Startup) && V.Int(Vars::Active, I, M.Active) && V.Int(Vars::Recovery, I, M.Recovery) &&
          V.Int(Vars::CancelFrom, I, M.CancelFrom) && V.Int(Vars::CancelTo, I, M.CancelTo) && V.Int(Vars::Hitstop, I, M.Hitstop) &&
          V.Real(Vars::Damage, I, M.Damage) && V.Real(Vars::Range, I, M.Range) && V.Real(Vars::Arc, I, M.Arc) && V.Real(Vars::Height, I, M.Height) &&
          V.Real(Vars::Knock, I, M.Knock) && V.Real(Vars::Lift, I, M.Lift) && V.Real(Vars::Shake, I, M.Shake);
    for (int32 J = 0; bOk && J < Out.Keys.Num(); ++J) {
      M.Chain.Add(Chain[I * Out.Keys.Num() + J]);
    }
  }
  // A moveset compiled before teams existed has no team variable: it strikes every target.
  if (const FStrProperty *Team = CastField<FStrProperty>(Class.FindPropertyByName(Vars::TeamVariable))) {
    Out.TeamVariable = Team->GetPropertyValue_InContainer(Cdo);
  }
  return bOk && V.Scalar(Vars::Buffer, Out.Buffer) && V.Scalar(Vars::ShakeAngle, Out.ShakeAngle) && V.Scalar(Vars::ShakeDecay, Out.ShakeDecay) &&
         V.Scalar(Vars::FreezeDilation, Out.FreezeDilation);
}
} // namespace McpFeel

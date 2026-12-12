// Copyright (c) 2025 EngineWire Contributors
// The model's CpModelProto and the call (the library's loading: McpCpSatLibrary.cpp) (field numbers from OR-Tools 9.12's cp_model.proto:
// CpModelProto variables 2, constraints 3, objective 4, solution_hint 6; IntegerVariableProto name 1, domain 2;
// ConstraintProto enforcement_literal 2, bool_or 3, bool_and 4, int_prod 11 (LinearArgumentProto target 1, exprs 2), linear 12, interval 19, no_overlap_2d 21,
// at_most_one 26, exactly_one 29; LinearConstraintProto vars 1, coeffs 2, domain 3; LinearExpressionProto vars 1,
// coeffs 2, offset 3; IntervalConstraintProto start 4, end 5, size 6; NoOverlap2DConstraintProto x 1, y 2;
// CpModelProto assumptions 7; CpObjectiveProto vars 1, offset 2, coeffs 4; PartialVariableAssignment vars 1, values 2;
// CpSolverResponse status 1, solution 2, objective_value 3, best_objective_bound 4, wall_time 15,
// solution_info 20, sufficient_assumptions_for_infeasibility 23; SatParameters max_time_in_seconds 36,
// random_seed 31, num_workers 206, linearization_level 90).
#include "Foundation/Solvers/CpSat/McpCpSat.h"
#include "Foundation/Solvers/CpSat/McpCpSatLibrary.h"
#include "Foundation/Solvers/CpSat/McpCpSatWire.h"


#include <stdlib.h>

namespace McpCpSat {
namespace {
TArray<uint8> ExprBytes(const FExpr &E) {
  McpCpSatWire::FWriter W;
  W.Packed(1, E.Vars);
  W.Packed(2, E.Coeffs);
  W.Int(3, E.Offset);
  return W.Bytes;
}

TArray<uint8> Constraint(uint32 Field, const TArray<uint8> &Body, const TArray<int32> &Enforce) {
  McpCpSatWire::FWriter W;
  W.Packed(2, Enforce);
  W.Message(Field, Body);
  return W.Bytes;
}

TArray<uint8> Literals(const TArray<int32> &L) {
  McpCpSatWire::FWriter W;
  W.Packed(1, L);
  return W.Bytes;
}

} // namespace

const TCHAR *StatusName(EStatus Status) {
  switch (Status) {
  case EStatus::ModelInvalid: return TEXT("model_invalid");
  case EStatus::Feasible: return TEXT("feasible");
  case EStatus::Infeasible: return TEXT("infeasible");
  case EStatus::Optimal: return TEXT("optimal");
  case EStatus::Unavailable: return TEXT("unavailable");
  default: return TEXT("unknown");
  }
}

int32 FModel::NewInt(int64 Lo, int64 Hi, const FString &Name) {
  Domains.Add({Lo, Hi});
  Names.Add(Name);
  return Domains.Num() - 1;
}

void FModel::Linear(const FExpr &Expr, int64 Lo, int64 Hi, const TArray<int32> &Enforce) {
  McpCpSatWire::FWriter W;
  W.Packed(1, Expr.Vars);
  W.Packed(2, Expr.Coeffs);
  // The offset moves into the bounds: Lo <= a.x + c <= Hi is Lo - c <= a.x <= Hi - c.
  W.Packed(3, TArray<int64>{Lo - Expr.Offset, Hi - Expr.Offset});
  Constraints.Add(Constraint(12, W.Bytes, Enforce));
}

void FModel::BoolOr(const TArray<int32> &L, const TArray<int32> &Enforce) { Constraints.Add(Constraint(3, Literals(L), Enforce)); }
void FModel::AtMostOne(const TArray<int32> &L) { Constraints.Add(Constraint(26, Literals(L), {})); }
void FModel::ExactlyOne(const TArray<int32> &L) { Constraints.Add(Constraint(29, Literals(L), {})); }
void FModel::Product(const FExpr &Target, const FExpr &A, const FExpr &B) {
  McpCpSatWire::FWriter W;
  W.Message(1, ExprBytes(Target));
  W.Message(2, ExprBytes(A));
  W.Message(2, ExprBytes(B));
  Constraints.Add(Constraint(11, W.Bytes, {}));
}
void FModel::Implies(int32 Literal, const TArray<int32> &Then) { Constraints.Add(Constraint(4, Literals(Then), {Literal})); }

int32 FModel::Interval(const FExpr &Start, const FExpr &Size, int32 Presence) {
  FExpr End = Start;
  End.Vars.Append(Size.Vars);
  End.Coeffs.Append(Size.Coeffs);
  End.Offset += Size.Offset;
  if (End.Vars.Num() > 1) {
    // CP-SAT takes an interval's ends and size as one variable each at most: the end gets one of its own, tied to the
    // sum while the interval is present.
    int64 Lo = End.Offset, Hi = End.Offset;
    for (int32 K = 0; K < End.Vars.Num(); ++K) {
      const int64 A = End.Coeffs[K] * Domains[End.Vars[K]][0], B = End.Coeffs[K] * Domains[End.Vars[K]].Last();
      Lo += FMath::Min(A, B);
      Hi += FMath::Max(A, B);
    }
    const int32 Var = NewInt(Lo, Hi);
    Linear(FExpr(End).Add(Var, -1), 0, 0, Presence != Always ? TArray<int32>{Presence} : TArray<int32>{});
    End = FExpr::Var(Var);
  }
  McpCpSatWire::FWriter W;
  W.Message(4, ExprBytes(Start));
  W.Message(5, ExprBytes(End));
  W.Message(6, ExprBytes(Size));
  Constraints.Add(Constraint(19, W.Bytes, Presence != Always ? TArray<int32>{Presence} : TArray<int32>{}));
  IntervalConstraint.Add(Constraints.Num() - 1);
  int64 MinSize = Size.Offset;
  for (int32 K = 0; K < Size.Vars.Num(); ++K) {
    MinSize += FMath::Min(Size.Coeffs[K] * Domains[Size.Vars[K]][0], Size.Coeffs[K] * Domains[Size.Vars[K]].Last());
  }
  Spans.Add({Start, End, Presence, MinSize > 0});
  return Intervals++;
}

void FModel::NoOverlap2D(const TArray<int32> &X, const TArray<int32> &Y) {
  // Two boxes of positive size: the disjunction itself (one ends before the other starts, in x or in y), a clause of
  // four literals and four linear inequalities. It has the same feasible set as the no-overlap constraint, and a model
  // of many two-box no-overlaps (each zone against each piece) otherwise spends most of its search in the no-overlap
  // propagators' per-constraint upkeep, which plain clauses and inequalities do not carry.
  if (X.Num() == 2 && Y.Num() == 2 && Spans[X[0]].bPositive && Spans[X[1]].bPositive && Spans[Y[0]].bPositive && Spans[Y[1]].bPositive) {
    TArray<int32> Present;
    for (const int32 I : {X[0], X[1], Y[0], Y[1]}) {
      if (Spans[I].Presence != Always) Present.AddUnique(Spans[I].Presence);
    }
    TArray<int32> Apart;
    for (const TPair<int32, int32> &Pair : {TPair<int32, int32>(X[0], X[1]), TPair<int32, int32>(X[1], X[0]), TPair<int32, int32>(Y[0], Y[1]), TPair<int32, int32>(Y[1], Y[0])}) {
      // The first ends at or before the second starts: End(a) - Start(b) <= 0.
      FExpr Gap = Spans[Pair.Key].End;
      const FExpr &Next = Spans[Pair.Value].Start;
      for (int32 K = 0; K < Next.Vars.Num(); ++K) Gap.Add(Next.Vars[K], -Next.Coeffs[K]);
      Gap.Offset -= Next.Offset;
      Apart.Add(NewBool());
      Linear(Gap, MIN_int64 / 4, 0, {Apart.Last()});
    }
    BoolOr(Apart, Present);
    return;
  }
  TArray<int32> XC, YC;
  for (const int32 I : X) {
    XC.Add(IntervalConstraint[I]);
  }
  for (const int32 I : Y) {
    YC.Add(IntervalConstraint[I]);
  }
  McpCpSatWire::FWriter W;
  W.Packed(1, XC);
  W.Packed(2, YC);
  Constraints.Add(Constraint(21, W.Bytes, {}));
}

void FModel::Minimize(const FExpr &Expr) {
  Objective = Expr;
  bObjective = true;
}

void FModel::Hint(int32 Var, int64 Value) {
  HintVars.Add(Var);
  HintValues.Add(Value);
}

TArray<uint8> FModel::Encode() const {
  using McpCpSatWire::FWriter;
  FWriter W;
  for (int32 I = 0; I < Domains.Num(); ++I) {
    FWriter V;
    V.String(1, Names[I]);
    V.Packed(2, Domains[I]);
    W.Message(2, V.Bytes);
  }
  for (const TArray<uint8> &C : Constraints) {
    W.Message(3, C);
  }
  if (bObjective) {
    FWriter O;
    O.Packed(1, Objective.Vars);
    if (Objective.Offset != 0) {
      O.Double(2, static_cast<double>(Objective.Offset));
    }
    O.Packed(4, Objective.Coeffs);
    W.Message(4, O.Bytes);
  }
  if (HintVars.Num()) {
    FWriter H;
    H.Packed(1, HintVars);
    H.Packed(2, HintValues);
    W.Message(6, H.Bytes);
  }
  W.Packed(7, Assumptions);
  return W.Bytes;
}

bool Available(FString &OutWhy) {
  const FLibrary &Lib = Library();
  OutWhy = Lib.Solve ? FString() : Lib.Why;
  return Lib.Solve != nullptr;
}

FResult Solve(const FModel &Model, const FParams &Params) {
  FResult Out;
  FLibrary &Lib = Library();
  if (!Lib.Solve) {
    Out.Status = EStatus::Unavailable;
    Out.Why = Lib.Why;
    return Out;
  }
  const TArray<uint8> Request = Model.Encode();
  McpCpSatWire::FWriter P;
  P.Double(36, FMath::Max(0.01, Params.Seconds));
  P.Int(31, Params.Seed);
  P.Int(206, FMath::Max(1, Params.Workers));
  if (Params.LinearizationLevel != 1) {
    P.Int(90, FMath::Clamp(Params.LinearizationLevel, 0, 2));
  }
  void *Flag = Lib.NewBool();
  void *Response = nullptr;
  int Size = 0;
  Lib.Solve(Flag, Request.GetData(), Request.Num(), P.Bytes.GetData(), P.Bytes.Num(), &Response, &Size);
  Lib.DestroyBool(Flag);
  if (!Response) {
    Out.Status = EStatus::ModelInvalid;
    Out.Why = TEXT("CP-SAT answered nothing");
    return Out;
  }
  McpCpSatWire::FReader R(static_cast<const uint8 *>(Response), Size);
  while (!R.Done()) {
    const uint64 Key = R.Varint();
    const uint32 Field = static_cast<uint32>(Key >> 3), Wire = static_cast<uint32>(Key & 7);
    if (Field == 1 && Wire == 0) {
      Out.Status = static_cast<EStatus>(R.Varint());
    } else if (Field == 2 && Wire == 2) {
      for (McpCpSatWire::FReader S = R.Sub(); !S.Done();) {
        Out.Values.Add(static_cast<int64>(S.Varint()));
      }
    } else if (Field == 2 && Wire == 0) {
      Out.Values.Add(static_cast<int64>(R.Varint()));
    } else if (Field == 20 && Wire == 2) {
      // solution_info: for an invalid model, what is wrong with it.
      const McpCpSatWire::FReader Info = R.Sub();
      const FUTF8ToTCHAR Text(reinterpret_cast<const UTF8CHAR *>(Info.At), static_cast<int32>(Info.End - Info.At));
      Out.Why = FString(Text.Length(), Text.Get());
    } else if (Field == 23 && Wire == 2) {
      for (McpCpSatWire::FReader S = R.Sub(); !S.Done();) {
        Out.Core.Add(static_cast<int32>(S.Varint()));
      }
    } else if ((Field == 3 || Field == 4 || Field == 15) && Wire == 1) {
      (Field == 3 ? Out.Objective : Field == 4 ? Out.Bound : Out.WallSeconds) = R.Double();
    } else {
      R.Skip(Wire);
    }
  }
  // The C API allocates the response with the C runtime's malloc.
  ::free(Response);
  if (R.bBad) {
    Out.Status = EStatus::ModelInvalid;
    Out.Why = TEXT("CP-SAT's response did not parse");
  }
  return Out;
}
} // namespace McpCpSat

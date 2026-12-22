// Copyright (c) 2025 EngineWire Contributors
// Google OR-Tools CP-SAT, the constraint solver of the layout engines, reached through its C API
// (ortools/sat/c_api/cp_solver_c.h: SolveCpInterruptible takes a serialized CpModelProto and SatParameters and answers
// a serialized CpSolverResponse). Only plain bytes cross into the library, so no OR-Tools, protobuf or abseil header is
// compiled here and the library's own C++ runtime never meets the engine's. The model is built here and written in
// protobuf wire format by hand for the messages used (cp_model.proto and sat_parameters.proto of OR-Tools 9.12).
// The library is loaded on first use from ENGINEWIRE_ORTOOLS (a folder), else the plugin's
// Source/ThirdParty/ortools/<Platform>/ (scripts/fetch-ortools.mjs puts the official build there).
#pragma once

#include "CoreMinimal.h"

namespace McpCpSat {
// A linear expression: sum of Coeffs[i] * Vars[i] plus Offset.
struct FExpr {
  TArray<int32> Vars;
  TArray<int64> Coeffs;
  int64 Offset = 0;
  static FExpr Var(int32 V, int64 Coeff = 1) { return FExpr{{V}, {Coeff}, 0}; }
  static FExpr Const(int64 C) { return FExpr{{}, {}, C}; }
  FExpr &Add(int32 V, int64 Coeff) {
    Vars.Add(V);
    Coeffs.Add(Coeff);
    return *this;
  }
};

enum class EStatus : uint8 { Unknown = 0, ModelInvalid = 1, Feasible = 2, Infeasible = 3, Optimal = 4, Unavailable = 255 };
ENGINEWIRE_API const TCHAR *StatusName(EStatus Status);

// A literal is a Boolean variable's index, or its negation as -Index - 1 (CP-SAT's own convention).
inline int32 Not(int32 Literal) { return -Literal - 1; }
// No literal: an interval that is always present.
constexpr int32 Always = MIN_int32;

class ENGINEWIRE_API FModel {
public:
  int32 NewInt(int64 Lo, int64 Hi, const FString &Name = FString());
  int32 NewBool(const FString &Name = FString()) { return NewInt(0, 1, Name); }
  int32 NumVars() const { return Domains.Num(); }
  // Lo <= Expr <= Hi, only while every Enforce literal holds.
  void Linear(const FExpr &Expr, int64 Lo, int64 Hi, const TArray<int32> &Enforce = {});
  void BoolOr(const TArray<int32> &Literals, const TArray<int32> &Enforce = {});
  void AtMostOne(const TArray<int32> &Literals);
  void ExactlyOne(const TArray<int32> &Literals);
  // Target == A * B (CP-SAT's int_prod), e.g. a rectangle's area from its two sides.
  void Product(const FExpr &Target, const FExpr &A, const FExpr &B);
  // Literal => all of Then (bool_and with an enforcement literal).
  void Implies(int32 Literal, const TArray<int32> &Then);
  // An interval [Start, Start + Size) present while the Presence literal holds; its index for NoOverlap2D. The size may
  // itself be an expression of one variable (a box that turns).
  int32 Interval(const FExpr &Start, const FExpr &Size, int32 Presence = Always);
  int32 Interval(const FExpr &Start, int64 Size, int32 Presence = Always) { return Interval(Start, FExpr::Const(Size), Presence); }
  // No two boxes (X[i] x Y[i]) overlap; two boxes of positive size are kept apart by their disjunction instead.
  void NoOverlap2D(const TArray<int32> &X, const TArray<int32> &Y);
  // Minimise Expr (the constant offset included in the reported objective).
  void Minimize(const FExpr &Expr);
  // A starting assignment the search tries first.
  void Hint(int32 Var, int64 Value);
  // A literal assumed true; when the model is infeasible the answer names a subset of the assumptions that is.
  void Assume(int32 Literal) { Assumptions.Add(Literal); }
  void SetAssumptions(const TArray<int32> &Literals) { Assumptions = Literals; }
  void ClearHints() {
    HintVars.Reset();
    HintValues.Reset();
  }
  int32 NumConstraints() const { return Constraints.Num(); }
  // The CpModelProto bytes.
  TArray<uint8> Encode() const;

private:
  TArray<TArray<int64>> Domains;
  TArray<FString> Names;
  TArray<TArray<uint8>> Constraints; // each a serialized ConstraintProto
  int32 Intervals = 0;
  TArray<int32> IntervalConstraint; // interval index -> constraint index
  struct FSpan {
    FExpr Start, End;
    int32 Presence = Always;
    bool bPositive = false; // its size is above zero whatever its variable takes
  };
  TArray<FSpan> Spans; // interval index -> its ends
  FExpr Objective;
  bool bObjective = false;
  TArray<int32> HintVars;
  TArray<int64> HintValues;
  TArray<int32> Assumptions;
};

struct FParams {
  double Seconds = 10.0;
  int32 Workers = 8;
  int32 Seed = 1;
  /** CP-SAT's linearization_level: 1 (its default) keeps an LP relaxation of the linear and no-overlap constraints;
   *  0 drops it, which finds a first layout faster in models of many small no-overlaps. */
  int32 LinearizationLevel = 1;
};

struct FResult {
  EStatus Status = EStatus::Unknown;
  TArray<int64> Values;
  TArray<int32> Core; // infeasible: assumptions that cannot all hold
  double Objective = 0, Bound = 0, WallSeconds = 0;
  FString Why; // why it is Unavailable or invalid
  bool HasSolution() const { return Status == EStatus::Feasible || Status == EStatus::Optimal; }
  int64 Value(int32 Var) const { return Values.IsValidIndex(Var) ? Values[Var] : 0; }
  bool True(int32 Literal) const { return Literal >= 0 ? Value(Literal) != 0 : Value(-Literal - 1) == 0; }
  /** Expr's value on this solution. */
  double Evaluate(const FExpr &Expr) const {
    double Sum = static_cast<double>(Expr.Offset);
    for (int32 I = 0; I < Expr.Vars.Num(); ++I) Sum += static_cast<double>(Expr.Coeffs[I]) * static_cast<double>(Value(Expr.Vars[I]));
    return Sum;
  }
};

// Whether the library loads here; OutWhy says where it was looked for when it does not.
ENGINEWIRE_API bool Available(FString &OutWhy);
ENGINEWIRE_API FResult Solve(const FModel &Model, const FParams &Params = FParams());
} // namespace McpCpSat

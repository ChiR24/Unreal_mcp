// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/Validated/McpInterval.h"

// Taylor models (Foundation/Solvers/Validated; Makino and Berz, "Taylor models and other validated functional inclusion
// methods", 2003): a function of up to 8 variables, each ranging over [-1, 1], held as a polynomial P of total degree
// at most Order plus an interval remainder I, with the promise f(x) - P(x) in I for every x in the box. Arithmetic keeps
// the promise: the terms a product pushes past Order are bounded into I, intrinsic functions add their Lagrange
// remainder, and floating-point rounding of every coefficient is swept into I. Because P keeps the dependence on the
// variables, a long chain of operations stays tight where plain interval arithmetic would blow up (the dependency
// problem). FTaylorFlow builds validated solutions of ordinary differential equations on it.
namespace McpValidated
{
constexpr int32 MaxTaylorVars = 8;
constexpr int32 MaxTaylorOrder = 12;

struct ENGINEWIRE_API FTaylorModel
{
    int32 NumVars = 0;
    int32 Order = 0;
    TArray<uint64> Keys;  // one byte per variable's exponent, variable 0 in the low byte; ascending
    TArray<double> Coefs; // the coefficient of each key
    FInterval Rem;

    FTaylorModel() = default;
    FTaylorModel(int32 InNumVars, int32 InOrder) : NumVars(InNumVars), Order(InOrder) {}

    static FTaylorModel Constant(int32 InNumVars, int32 InOrder, double Value);
    /** Center + Radius * x_Var: a quantity known only to lie in [Center - Radius, Center + Radius]. */
    static FTaylorModel Variable(int32 InNumVars, int32 InOrder, int32 Var, double Center, double Radius);
    /** A model with the same variables and order holding the constant Value. */
    FTaylorModel Like(double Value) const { return Constant(NumVars, Order, Value); }

    double ConstantTerm() const;
    /** The coefficient of x_Var (the linear term). */
    double Linear(int32 Var) const;
    /** Every value the model may take over the box: the polynomial's range bound, plus the remainder. */
    FInterval Bound() const;
    /** The same over a part of the box: each variable in Box[i], a part of [-1, 1]. */
    FInterval BoundOver(const TArray<FInterval>& Box) const;
    /** x_Var fixed at Value (in [-1, 1]); the variable is gone from every term. */
    FTaylorModel Substitute(int32 Var, double Value) const;
    /** The antiderivative in x_Var from -1: integral from -1 to x_Var. */
    FTaylorModel Integrate(int32 Var) const;
    /** The polynomial's derivative in x_Var (the remainder is dropped: a derivative bound needs the polynomial only). */
    FTaylorModel Derivative(int32 Var) const;
    /** Every variable x_i replaced by Factors[i] * x_i (the box grown or shrunk about its centre). */
    FTaylorModel Rescale(const TArray<double>& Factors) const;
    /** The polynomial alone, remainder dropped (the iterate a Picard step refines). */
    FTaylorModel Polynomial() const;
    int32 NumTerms() const { return Keys.Num(); }

    static int32 Degree(uint64 Key);
    static int32 Exponent(uint64 Key, int32 Var) { return int32((Key >> (8 * Var)) & 0xFF); }
};

ENGINEWIRE_API FTaylorModel operator+(const FTaylorModel& A, const FTaylorModel& B);
ENGINEWIRE_API FTaylorModel operator-(const FTaylorModel& A, const FTaylorModel& B);
ENGINEWIRE_API FTaylorModel operator*(const FTaylorModel& A, const FTaylorModel& B);
ENGINEWIRE_API FTaylorModel operator*(const FTaylorModel& A, double B);
ENGINEWIRE_API FTaylorModel operator+(const FTaylorModel& A, double B);
/** Adds the interval to the remainder: the model of f + e for every e in Extra. */
ENGINEWIRE_API FTaylorModel AddInterval(const FTaylorModel& A, const FInterval& Extra);
inline FTaylorModel operator-(const FTaylorModel& A) { return A * -1.0; }
inline FTaylorModel operator*(double A, const FTaylorModel& B) { return B * A; }
inline FTaylorModel operator+(double A, const FTaylorModel& B) { return B + A; }
inline FTaylorModel operator-(const FTaylorModel& A, double B) { return A + (-B); }
inline FTaylorModel operator-(double A, const FTaylorModel& B) { return (-B) + A; }
inline FTaylorModel& operator+=(FTaylorModel& A, const FTaylorModel& B) { return A = A + B; }
inline FTaylorModel& operator-=(FTaylorModel& A, const FTaylorModel& B) { return A = A - B; }
inline FTaylorModel& operator*=(FTaylorModel& A, const FTaylorModel& B) { return A = A * B; }

// Intrinsic functions, each the Taylor polynomial of f about the model's constant term composed with the rest, plus
// the Lagrange remainder over the model's bound. A domain error (1/x or sqrt over a bound holding 0 or less) gives an
// infinite remainder: nothing proved, never a wrong claim.
ENGINEWIRE_API FTaylorModel Inverse(const FTaylorModel& A);
ENGINEWIRE_API FTaylorModel Sqrt(const FTaylorModel& A);
ENGINEWIRE_API FTaylorModel Exp(const FTaylorModel& A);
ENGINEWIRE_API FTaylorModel Sin(const FTaylorModel& A);
ENGINEWIRE_API FTaylorModel Cos(const FTaylorModel& A);
ENGINEWIRE_API FTaylorModel Atan(const FTaylorModel& A);
inline FTaylorModel operator/(const FTaylorModel& A, const FTaylorModel& B) { return A * Inverse(B); }
ENGINEWIRE_API FTaylorModel operator/(const FTaylorModel& A, double B);
inline FTaylorModel operator/(double A, const FTaylorModel& B) { return Inverse(B) * A; }
inline FTaylorModel Sqr(const FTaylorModel& A) { return A * A; }
inline double ValueOf(const FTaylorModel& A) { return A.ConstantTerm(); }
} // namespace McpValidated

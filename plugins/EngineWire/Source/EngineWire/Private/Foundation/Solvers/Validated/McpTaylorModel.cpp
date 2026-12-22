// Copyright (c) 2025 EngineWire Contributors
//
// Taylor model arithmetic (see McpTaylorModel.h): sums, products, scaling, bounds, substitution and integration. Every
// coefficient computed in floating point carries its rounding error into the remainder, bounded by gamma(k) times the
// sum of the magnitudes it was made from (Higham, Accuracy and Stability of Numerical Algorithms, 3.1), plus the least
// subnormal for each operation that may have underflowed: the monomial it multiplies is at most 1 in magnitude over the
// box, so that bound is an error bound on the function.

#include "Foundation/Solvers/Validated/McpTaylorModel.h"

#include "Foundation/Solvers/Validated/McpTaylorDetail.h"

namespace McpValidated
{
using namespace TaylorDetail;

namespace TaylorDetail
{
void Collect(TArray<FTerm>& Terms, FTaylorModel& Out)
{
    Terms.Sort([](const FTerm& L, const FTerm& R) { return L.Key < R.Key; });
    FInterval Error(0.0);
    for (int32 Index = 0; Index < Terms.Num();)
    {
        FTerm Sum = Terms[Index];
        for (++Index; Index < Terms.Num() && Terms[Index].Key == Sum.Key; ++Index)
        {
            Sum.Value += Terms[Index].Value;
            Sum.Magnitude += Terms[Index].Magnitude;
            Sum.Ops += Terms[Index].Ops + 1;
        }
        // gamma(k) times what the sum was made from, and the least subnormal for each operation that may have underflowed
        const double Slack = Gamma(Sum.Ops) * Sum.Magnitude + double(Sum.Ops) * LeastSubnormal;
        if (Slack > 0.0)
        {
            Error += FInterval(-Up(Slack), Up(Slack));
        }
        if (Sum.Value == 0.0)
        {
            continue;
        }
        if (FTaylorModel::Degree(Sum.Key) > Out.Order)
        {
            Error += FInterval(Sum.Value) * MonomialRange(Sum.Key);
            continue;
        }
        Out.Keys.Add(Sum.Key);
        Out.Coefs.Add(Sum.Value);
    }
    Out.Rem += Error;
}

void Append(TArray<FTerm>& Terms, const FTaylorModel& A, double Scale)
{
    for (int32 Index = 0; Index < A.Keys.Num(); ++Index)
    {
        const double Value = A.Coefs[Index] * Scale;
        Terms.Add({A.Keys[Index], Value, FMath::Abs(Value), Scale == 1.0 || Scale == -1.0 ? 0 : 1});
    }
}
} // namespace TaylorDetail


int32 FTaylorModel::Degree(uint64 Key)
{
    int32 Sum = 0;
    for (int32 Var = 0; Var < MaxTaylorVars; ++Var)
    {
        Sum += Exponent(Key, Var);
    }
    return Sum;
}

FTaylorModel FTaylorModel::Constant(int32 InNumVars, int32 InOrder, double Value)
{
    FTaylorModel Out(InNumVars, InOrder);
    if (Value != 0.0)
    {
        Out.Keys.Add(0);
        Out.Coefs.Add(Value);
    }
    return Out;
}

FTaylorModel FTaylorModel::Variable(int32 InNumVars, int32 InOrder, int32 Var, double Center, double Radius)
{
    FTaylorModel Out = Constant(InNumVars, InOrder, Center);
    if (Radius != 0.0 && InOrder >= 1)
    {
        Out.Keys.Add(uint64(1) << (8 * Var));
        Out.Coefs.Add(Radius);
    }
    return Out;
}

double FTaylorModel::ConstantTerm() const { return Keys.Num() > 0 && Keys[0] == 0 ? Coefs[0] : 0.0; }

double FTaylorModel::Linear(int32 Var) const
{
    const int32 Found = Keys.Find(uint64(1) << (8 * Var));
    return Found == INDEX_NONE ? 0.0 : Coefs[Found];
}

FInterval FTaylorModel::Bound() const
{
    FInterval Out = Rem;
    for (int32 Index = 0; Index < Keys.Num(); ++Index)
    {
        Out += FInterval(Coefs[Index]) * MonomialRange(Keys[Index]);
    }
    return Out;
}

FTaylorModel FTaylorModel::Polynomial() const
{
    FTaylorModel Out = *this;
    Out.Rem = FInterval(0.0);
    return Out;
}

FTaylorModel operator+(const FTaylorModel& A, const FTaylorModel& B)
{
    FTaylorModel Out(FMath::Max(A.NumVars, B.NumVars), FMath::Max(A.Order, B.Order));
    Out.Rem = A.Rem + B.Rem;
    TArray<FTerm> Terms;
    Append(Terms, A, 1.0);
    Append(Terms, B, 1.0);
    Collect(Terms, Out);
    return Out;
}

FTaylorModel operator-(const FTaylorModel& A, const FTaylorModel& B)
{
    FTaylorModel Out(FMath::Max(A.NumVars, B.NumVars), FMath::Max(A.Order, B.Order));
    Out.Rem = A.Rem - B.Rem;
    TArray<FTerm> Terms;
    Append(Terms, A, 1.0);
    Append(Terms, B, -1.0);
    Collect(Terms, Out);
    return Out;
}

FTaylorModel operator*(const FTaylorModel& A, double B)
{
    FTaylorModel Out(A.NumVars, A.Order);
    Out.Rem = A.Rem * FInterval(B);
    TArray<FTerm> Terms;
    Append(Terms, A, B);
    Collect(Terms, Out);
    return Out;
}

FTaylorModel operator/(const FTaylorModel& A, double B)
{
    FTaylorModel Out(A.NumVars, A.Order);
    Out.Rem = A.Rem / FInterval(B);
    TArray<FTerm> Terms;
    for (int32 Index = 0; Index < A.Keys.Num(); ++Index)
    {
        const double Value = A.Coefs[Index] / B;
        Terms.Add({A.Keys[Index], Value, FMath::Abs(Value), 1});
    }
    Collect(Terms, Out);
    return Out;
}

FTaylorModel operator+(const FTaylorModel& A, double B) { return A + A.Like(B); }

FTaylorModel AddInterval(const FTaylorModel& A, const FInterval& Extra)
{
    FTaylorModel Out = A;
    Out.Rem += Extra;
    return Out;
}

FTaylorModel operator*(const FTaylorModel& A, const FTaylorModel& B)
{
    // Sum += X for a magnitude X, rounded up: the sum never falls below the true one, however many terms it takes (a
    // magnitude that is no number bounds nothing: the sum is then infinite)
    const auto AddUp = [](double& Sum, double X) { Sum = X > 0.0 ? Up(Sum + X) : X == 0.0 ? Sum : HUGE_VAL; };
    // (Pa + Ia)(Pb + Ib) = Pa Pb + Pa Ib + Ia Pb + Ia Ib; the products of polynomial terms are summed exactly as
    // terms, the rest is bounded.
    FTaylorModel Out(FMath::Max(A.NumVars, B.NumVars), FMath::Max(A.Order, B.Order));
    const FInterval BoundA = A.Polynomial().Bound();
    const FInterval BoundB = B.Polynomial().Bound();
    Out.Rem = BoundA * B.Rem + A.Rem * BoundB + A.Rem * B.Rem;
    // Only pairs whose degrees sum to at most the order are kept as terms; the rest are bounded by degree: the sum of
    // the magnitudes of A's terms of degree d1 times B's of degree d2, for every d1 + d2 past the order (each monomial
    // is at most 1 in magnitude over the box).
    const int32 Order = Out.Order;
    TArray<int32> DegB;
    TArray<int32> ByDegB; // B's term indices sorted by degree
    TArray<double> MagA;
    TArray<double> MagB;
    MagA.SetNumZeroed(2 * MaxTaylorOrder * MaxTaylorVars + 2);
    MagB.SetNumZeroed(2 * MaxTaylorOrder * MaxTaylorVars + 2);
    for (int32 J = 0; J < B.Keys.Num(); ++J)
    {
        DegB.Add(FTaylorModel::Degree(B.Keys[J]));
        ByDegB.Add(J);
        AddUp(MagB[DegB[J]], FMath::Abs(B.Coefs[J]));
    }
    ByDegB.Sort([&DegB](int32 L, int32 R) { return DegB[L] < DegB[R]; });
    TArray<FTerm> Terms;
    for (int32 I = 0; I < A.Keys.Num(); ++I)
    {
        const int32 DegA = FTaylorModel::Degree(A.Keys[I]);
        AddUp(MagA[DegA], FMath::Abs(A.Coefs[I]));
        for (const int32 J : ByDegB)
        {
            if (DegA + DegB[J] > Order)
            {
                break;
            }
            const double Value = A.Coefs[I] * B.Coefs[J];
            Terms.Add({A.Keys[I] + B.Keys[J], Value, FMath::Abs(Value), 1});
        }
    }
    // every sum and product of these magnitudes (none below 0) is rounded up, so Dropped is at or above the true bound
    // however many terms went into it
    double Dropped = 0.0;
    for (int32 D1 = 0; D1 < MagA.Num(); ++D1)
    {
        for (int32 D2 = FMath::Max(0, Order + 1 - D1); D2 < MagB.Num(); ++D2)
        {
            if (MagA[D1] > 0.0 && MagB[D2] > 0.0)
            {
                AddUp(Dropped, Up(MagA[D1] * MagB[D2]));
            }
        }
    }
    if (Dropped > 0.0)
    {
        Out.Rem += FInterval(-Dropped, Dropped);
    }
    Collect(Terms, Out);
    return Out;
}
} // namespace McpValidated

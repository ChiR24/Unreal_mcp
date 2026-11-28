// Copyright (c) 2025 EngineWire Contributors
//
// Taylor model calculus (see McpTaylorModel.h): bounds over a part of the box, substitution of a variable, the
// antiderivative and derivative in one variable, and rescaling of the box. Rounding is swept into the remainder as in
// McpTaylorModel.cpp.

#include "Foundation/Solvers/Validated/McpTaylorDetail.h"

namespace McpValidated
{
using namespace TaylorDetail;

FInterval FTaylorModel::BoundOver(const TArray<FInterval>& Box) const
{
    FInterval Out = Rem;
    for (int32 Index = 0; Index < Keys.Num(); ++Index)
    {
        FInterval Term(Coefs[Index]);
        for (int32 Var = 0; Var < NumVars; ++Var)
        {
            const int32 E = Exponent(Keys[Index], Var);
            if (E > 0)
            {
                Term = Term * Pow(Box.IsValidIndex(Var) ? Box[Var] : FInterval::Unit(), E);
            }
        }
        Out += Term;
    }
    return Out;
}

FTaylorModel FTaylorModel::Substitute(int32 Var, double Value) const
{
    FTaylorModel Out(NumVars, Order);
    Out.Rem = Rem;
    TArray<FTerm> Terms;
    for (int32 Index = 0; Index < Keys.Num(); ++Index)
    {
        const int32 E = Exponent(Keys[Index], Var);
        double Power = 1.0;
        for (int32 Step = 0; Step < E; ++Step)
        {
            Power *= Value;
        }
        const double Term = Coefs[Index] * Power;
        const bool bExact = Value == 1.0 || Value == -1.0 || Value == 0.0 || E == 0;
        Terms.Add({Keys[Index] & ~(uint64(0xFF) << (8 * Var)), Term, FMath::Abs(Term), bExact ? 0 : E});
    }
    Collect(Terms, Out);
    return Out;
}

FTaylorModel FTaylorModel::Integrate(int32 Var) const
{
    // x^e integrates from -1 to x as (x^(e+1) - (-1)^(e+1)) / (e+1); the remainder, at most |Rem| over a length of
    // at most 2, lies in [0, 2] * Rem.
    FTaylorModel Out(NumVars, Order);
    Out.Rem = FInterval(0.0, 2.0) * Rem;
    TArray<FTerm> Terms;
    for (int32 Index = 0; Index < Keys.Num(); ++Index)
    {
        const int32 E = Exponent(Keys[Index], Var);
        const double Value = Coefs[Index] / double(E + 1);
        const int32 Ops = (E + 1) == 1 || (E + 1) == 2 || (E + 1) == 4 || (E + 1) == 8 ? 0 : 1;
        Terms.Add({Keys[Index] + (uint64(1) << (8 * Var)), Value, FMath::Abs(Value), Ops});
        const double AtMinusOne = (E % 2 == 0) ? Value : -Value; // -(-1)^(e+1) * c/(e+1)
        Terms.Add({Keys[Index] & ~(uint64(0xFF) << (8 * Var)), AtMinusOne, FMath::Abs(AtMinusOne), Ops});
    }
    Collect(Terms, Out);
    return Out;
}

FTaylorModel FTaylorModel::Derivative(int32 Var) const
{
    FTaylorModel Out(NumVars, Order);
    TArray<FTerm> Terms;
    for (int32 Index = 0; Index < Keys.Num(); ++Index)
    {
        const int32 E = Exponent(Keys[Index], Var);
        if (E > 0)
        {
            const double Value = Coefs[Index] * double(E);
            Terms.Add({Keys[Index] - (uint64(1) << (8 * Var)), Value, FMath::Abs(Value), E == 1 ? 0 : 1});
        }
    }
    Collect(Terms, Out);
    return Out;
}

FTaylorModel FTaylorModel::Rescale(const TArray<double>& Factors) const
{
    FTaylorModel Out(NumVars, Order);
    Out.Rem = Rem;
    TArray<FTerm> Terms;
    for (int32 Index = 0; Index < Keys.Num(); ++Index)
    {
        double Value = Coefs[Index];
        int32 Ops = 0;
        for (int32 Var = 0; Var < NumVars && Var < Factors.Num(); ++Var)
        {
            for (int32 Step = 0; Step < Exponent(Keys[Index], Var); ++Step)
            {
                Value *= Factors[Var];
                ++Ops;
            }
        }
        Terms.Add({Keys[Index], Value, FMath::Abs(Value), Ops});
    }
    Collect(Terms, Out);
    return Out;
}

} // namespace McpValidated

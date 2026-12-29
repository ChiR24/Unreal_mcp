// Copyright (c) 2025 EngineWire Contributors
//
// Comparisons in assertions (Cube.location.z in 0..10, Lamp.LightComponent.Intensity > 1000, S.Ammo == S.Magazine - 1):
// each side a term (McpContractsTerm.cpp) of reads of an actor's transform, a reflected property under an actor or a
// widget (the resolver get_property uses), numbers, bools, texts and the Play clock t.

#include "Domains/Debug/Contracts/McpContractsVerdict.h"

namespace McpContracts
{
bool CompareNumbers(const FString& Op, double Left, double Right)
{
    return Op == TEXT("==") ? FMath::IsNearlyEqual(Left, Right, 1e-4) : Op == TEXT("!=") ? !FMath::IsNearlyEqual(Left, Right, 1e-4)
        : Op == TEXT("<") ? Left < Right : Op == TEXT("<=") ? Left <= Right : Op == TEXT(">") ? Left > Right : Left >= Right;
}

FVerdict JudgeComparison(const McpPratt::FNode& Node)
{
    FVerdict Failed;
    TArray<FString> Shown;
    FValue Left;
    if (!EvalTerm(*Node.Args[0], true, Left, Shown, Failed))
    {
        return Failed;
    }
    if (Node.Op == TEXT("in"))
    {
        FValue Low, High;
        if (!EvalTerm(*Node.Args[1], false, Low, Shown, Failed) || !EvalTerm(*Node.Args[2], false, High, Shown, Failed))
        {
            return Failed;
        }
        const FString Actual = FString::Join(Shown, TEXT("; "));
        if (!Left.bNumber || !Low.bNumber || !High.bNumber)
        {
            return Unknown(Actual + TEXT(": a range holds numbers"));
        }
        return Decide(Left.Number >= Low.Number - 1e-9 && Left.Number <= High.Number + 1e-9,
                      Node.Args[1]->Op.IsEmpty() && Node.Args[2]->Op.IsEmpty() ? Actual
                          : FString::Printf(TEXT("%s (the range is %g..%g)"), *Actual, Low.Number, High.Number));
    }
    FValue Want;
    if (!EvalTerm(*Node.Args[1], false, Want, Shown, Failed))
    {
        return Failed;
    }
    FString Actual = FString::Join(Shown, TEXT("; "));
    // A bool reads True or False; true, false, 1 and 0 all compare with it.
    const bool bWantBool = !Want.bNumber && (Want.Text.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Want.Text.Equals(TEXT("false"), ESearchCase::IgnoreCase));
    if (Left.bNumber && (Want.bNumber || bWantBool))
    {
        const double Target = Want.bNumber ? Want.Number : Want.Text.Equals(TEXT("true"), ESearchCase::IgnoreCase) ? 1.0 : 0.0;
        Actual += Node.Args[1]->Op.IsEmpty() ? FString() : FString::Printf(TEXT(" (against %g)"), Target);
        return Decide(CompareNumbers(Node.Op, Left.Number, Target), Actual);
    }
    if (Node.Op == TEXT("==") || Node.Op == TEXT("!="))
    {
        const bool bSame = Left.Text.Equals(Want.Text, ESearchCase::IgnoreCase)
            || (!Left.Short.IsEmpty() && Left.Short.Equals(Want.Text, ESearchCase::IgnoreCase));
        return Decide(bSame == (Node.Op == TEXT("==")), Actual);
    }
    return Unknown(Actual + TEXT(": only numbers compare with < <= > >="));
}
} // namespace McpContracts

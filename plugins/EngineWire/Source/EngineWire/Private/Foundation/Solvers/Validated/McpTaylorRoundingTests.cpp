// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the Taylor models' rounding: every enclosure must hold the exact value, not a value within a fixed
// allowance of it. Each reference is exact: a product of two doubles is compared with its target through its exact
// two-double form (fma), and every target here is a dyadic or a small integer.
//   Products   the bound on the terms a product drops past its order, when thousands of them sum (the tiny ones lost
//              to rounding, as a fixed allowance of a few hundred units of rounding did not cover); and a product whose
//              every term underflows to 0.
//   Coefficients  each intrinsic's Taylor coefficients, as intervals, hold the exact f^(k)(a)/k! to order 12.
//   Intrinsics  1/x and sqrt(x) over a wide box hold the exact value at points across it, and tightly.

#include "Foundation/Solvers/Validated/McpTaylorDetail.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTaylorRoundingTest, "EngineWire.Foundation.Solvers.Validated.Rounding",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
using namespace McpValidated;

/** Whether A * M <= T exactly (A * M as P + E, the exact error of the rounded product P). */
bool TaylorTestProductAtMost(double A, double M, double T)
{
    const double P = A * M;
    return P < T || (P == T && std::fma(A, M, -P) <= 0.0);
}

/** Whether the exact T / M lies in I, for a double T and a double M above 0: I.Lo * M <= T <= I.Hi * M. */
bool TaylorTestHoldsQuotient(const FInterval& I, double T, double M)
{
    return M > 0.0 && TaylorTestProductAtMost(I.Lo, M, T) && TaylorTestProductAtMost(-I.Hi, M, -T);
}

/** Whether the exact sqrt(T) lies in I, I above 0: Lo^2 <= T <= Hi^2. */
bool TaylorTestHoldsRoot(const FInterval& I, double T)
{
    return I.Lo > 0.0 && TaylorTestProductAtMost(I.Lo, I.Lo, T) && TaylorTestProductAtMost(-I.Hi, I.Hi, -T);
}

/** The model's value at one point of its box: the polynomial over a box of zero width, plus the remainder. */
FInterval TaylorTestAt(const FTaylorModel& Model, const TArray<double>& Point)
{
    TArray<FInterval> Box;
    for (const double Each : Point)
    {
        Box.Add(FInterval(Each));
    }
    return Model.BoundOver(Box);
}

double TaylorTestFactorial(int32 K) { return K <= 1 ? 1.0 : double(K) * TaylorTestFactorial(K - 1); }

/** binom(1/2, k), a dyadic: (-1)^(k-1) Catalan(k-1) / 2^(2k-1) for k >= 1. */
double TaylorTestHalfBinomial(int32 K)
{
    double Catalan = 1.0;
    for (int32 N = 0; N + 1 < K; ++N)
    {
        Catalan = Catalan * 2.0 * double(2 * N + 1) / double(N + 2);
    }
    return K == 0 ? 1.0 : (K % 2 == 1 ? 1.0 : -1.0) * std::ldexp(Catalan, 1 - 2 * K);
}
} // namespace

bool FMcpTaylorRoundingTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // A = x0^6 + 2^-53 (every other degree-6 monomial in 8 variables, 1715 of them), B = x0^7, at order 12: every
    // pair is dropped, and at x = (1, ..., 1) A B is exactly 1 + 1715 2^-53. Summed in order, each 2^-53 is lost to
    // rounding against the 1, so the dropped bound must account for every sum it makes.
    FTaylorModel A(8, 12);
    for (int32 Code = 0; Code < 5764801; ++Code) // 7^8: each variable's exponent 0 to 6, keys ascending
    {
        uint64 Key = 0;
        for (int32 Var = 0, Rest = Code; Var < 8; ++Var, Rest /= 7)
        {
            Key |= uint64(Rest % 7) << (8 * Var);
        }
        if (FTaylorModel::Degree(Key) == 6)
        {
            A.Keys.Add(Key);
            A.Coefs.Add(Key == 6 ? 1.0 : std::ldexp(1.0, -53)); // x0^6 first
        }
    }
    TestEqual(TEXT("every degree-6 monomial of 8 variables"), A.Keys.Num(), 1716);
    const FTaylorModel B = FTaylorModel::Variable(8, 12, 0, 0.0, 1.0) * FTaylorModel::Variable(8, 12, 0, 0.0, 1.0) * FTaylorModel::Variable(8, 12, 0, 0.0, 1.0)
                           * FTaylorModel::Variable(8, 12, 0, 0.0, 1.0) * FTaylorModel::Variable(8, 12, 0, 0.0, 1.0) * FTaylorModel::Variable(8, 12, 0, 0.0, 1.0)
                           * FTaylorModel::Variable(8, 12, 0, 0.0, 1.0);
    TestTrue(TEXT("x0^7 exactly"), B.Keys.Num() == 1 && B.Keys[0] == 7 && B.Coefs[0] == 1.0);
    const FInterval Ones = TaylorTestAt(A * B, {1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0});
    TestTrue(FString::Printf(TEXT("A B at (1, ..., 1) holds 1 + 1715 2^-53 (bound %.17g)"), Ones.Hi), Ones.Hi - 1.0 >= 1715.0 * std::ldexp(1.0, -53) && Ones.Lo <= 1.0);
    TestTrue(TEXT("and stays tight (within 1e-12)"), Ones.Hi < 1.0 + 1e-12);

    // Every product of (2^-538 sum over k <= 6 of x^k) with itself underflows to 0; at x = 1 it is 49 2^-1076
    FTaylorModel Tiny(1, 12);
    for (uint64 Key = 0; Key <= 6; ++Key)
    {
        Tiny.Keys.Add(Key);
        Tiny.Coefs.Add(std::ldexp(1.0, -538));
    }
    const FInterval Underflowed = TaylorTestAt(Tiny * Tiny, {1.0});
    TestTrue(TEXT("a product whose every term underflows holds 49 2^-1076"), std::ldexp(Underflowed.Hi, 1076) >= 49.0 && Underflowed.Lo <= 0.0);

    // The coefficients each intrinsic composes, against exact values: 1/x at 3 is (-1)^k / 3^(k+1); sqrt at 1 is
    // binom(1/2, k) and at 2 its square is binom(1/2, k)^2 2^(1 - 2k); exp, sin, cos and atan at 0 are 1/k!, the
    // alternating 1/k! and 1/k
    using TaylorDetail::Coefficients;
    using TaylorDetail::EIntrinsic;
    const TArray<FInterval> Inv = Coefficients(EIntrinsic::Inverse, FInterval(3.0), 12);
    const TArray<FInterval> Root1 = Coefficients(EIntrinsic::Sqrt, FInterval(1.0), 12);
    const TArray<FInterval> Root2 = Coefficients(EIntrinsic::Sqrt, FInterval(2.0), 12);
    const TArray<FInterval> Ex = Coefficients(EIntrinsic::Exp, FInterval(0.0), 12);
    const TArray<FInterval> Si = Coefficients(EIntrinsic::Sin, FInterval(0.0), 12);
    const TArray<FInterval> Co = Coefficients(EIntrinsic::Cos, FInterval(0.0), 12);
    const TArray<FInterval> Arctan = Coefficients(EIntrinsic::Atan, FInterval(0.0), 12);
    bool bHeld = Inv.Num() == 13 && Root1.Num() == 13 && Root2.Num() == 13 && Ex.Num() == 13 && Si.Num() == 13 && Co.Num() == 13 && Arctan.Num() == 13;
    for (int32 K = 0; bHeld && K <= 12; ++K)
    {
        const double Sign = (K / 2) % 2 == 0 ? 1.0 : -1.0; // + + - - + + ...: sin's odd and cos's even terms
        const double Binom = TaylorTestHalfBinomial(K);
        const bool bRoot2 = Binom > 0.0 ? TaylorTestHoldsRoot(Root2[K], Binom * Binom * std::ldexp(1.0, 1 - 2 * K))
                                        : TaylorTestHoldsRoot(-Root2[K], Binom * Binom * std::ldexp(1.0, 1 - 2 * K));
        bHeld = TaylorTestHoldsQuotient(Inv[K], K % 2 == 0 ? 1.0 : -1.0, std::pow(3.0, K + 1)) && Root1[K].Contains(Binom) && bRoot2
                && TaylorTestHoldsQuotient(Ex[K], 1.0, TaylorTestFactorial(K))
                && (K % 2 == 0 ? Si[K].Contains(0.0) : TaylorTestHoldsQuotient(Si[K], Sign, TaylorTestFactorial(K)))
                && (K % 2 == 1 ? Co[K].Contains(0.0) : TaylorTestHoldsQuotient(Co[K], Sign, TaylorTestFactorial(K)))
                && (K % 2 == 0 ? Arctan[K].Contains(0.0) : TaylorTestHoldsQuotient(Arctan[K], Sign, double(K)));
        bHeld = bHeld && Inv[K].Width() < 1e-14 && Ex[K].Width() < 1e-14 && Root2[K].Width() < 1e-14;
        if (!bHeld)
        {
            AddError(FString::Printf(TEXT("coefficient %d does not hold its exact value"), K));
        }
    }
    TestTrue(TEXT("every coefficient of 1/x, sqrt, exp, sin, cos and atan to order 12 holds its exact value, tightly"), bHeld);

    // 1/x and sqrt(x) for x = 3 + u/2 and 2 + u/2, u in [-1, 1]: at 17 points the enclosure holds the exact value
    const FTaylorModel InvX = Inverse(FTaylorModel::Variable(1, 12, 0, 3.0, 0.5));
    const FTaylorModel RootX = Sqrt(FTaylorModel::Variable(1, 12, 0, 2.0, 0.5));
    bool bPoints = InvX.Rem.Width() < 1e-8 && RootX.Rem.Width() < 1e-7;
    for (int32 Step = -8; Step <= 8; ++Step)
    {
        const double U = Step / 8.0;
        bPoints = bPoints && TaylorTestHoldsQuotient(TaylorTestAt(InvX, {U}), 1.0, 3.0 + 0.5 * U) && TaylorTestHoldsRoot(TaylorTestAt(RootX, {U}), 2.0 + 0.5 * U);
    }
    TestTrue(FString::Printf(TEXT("1/(3 + u/2) and sqrt(2 + u/2) are enclosed at 17 points, tightly (%.3g, %.3g wide)"), InvX.Rem.Width(), RootX.Rem.Width()), bPoints);
    return true;
}
#endif

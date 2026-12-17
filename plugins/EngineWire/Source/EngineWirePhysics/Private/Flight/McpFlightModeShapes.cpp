// Copyright (c) 2025 EngineWire Contributors
//
// Naming the roots of a 4 x 4 Jacobian into flying-quality modes (McpFlight.h) by what each root's eigenvector moves,
// not by how fast it is or whether it oscillates. Longitudinally the short period is the motion in angle of attack
// (w) and the phugoid the motion in speed (u); laterally the Dutch roll is the sideslip motion (v / U0) and the roll and
// spiral modes move bank (phi). The roll mode is always the fastest real lateral root. A mode that is a pair stays one
// second-order mode once it splits into two real roots: an overdamped short period, phugoid or Dutch roll is the
// factor x^2 + a x + b of the characteristic polynomial its two roots make, judged by its equivalent damping
// a / (2 sqrt b) and frequency sqrt b. Where the roll and spiral roots join into a pair (a coupled roll-spiral
// oscillation, MIL-F-8785C 3.3.1.4), the real root left over is the directional one, the split Dutch roll's remnant.
//
// Each mode carries its gradients by the tuned derivatives. For a second-order mode, the factorization
// P = (x^2 + a x + b)(x^2 + c x + d) moved by dP gives (da, db, dc, dd) from the Sylvester system of the two factors;
// for a simple real root, d(lambda) = -dP(lambda) / P'(lambda).

#include "Flight/McpFlight.h"

#include "Foundation/Solvers/Validated/McpDualTune.h"

#include <complex>

namespace McpFlight
{
namespace
{
using FComplex = std::complex<double>;

/** A root of the polynomial with its eigenvector's share in angle of attack (longitudinal) or sideslip (lateral). */
struct FModeRoot
{
    FComplex Value;
    double Share = 0.5;
};

/** The determinant of A without row SkipRow and column SkipCol. */
FComplex ModeMinor(const FComplex A[4][4], int32 SkipRow, int32 SkipCol)
{
    int32 R[3], C[3];
    for (int32 I = 0, N = 0; I < 4; ++I)
    {
        if (I != SkipRow)
        {
            R[N++] = I;
        }
    }
    for (int32 J = 0, N = 0; J < 4; ++J)
    {
        if (J != SkipCol)
        {
            C[N++] = J;
        }
    }
    return A[R[0]][C[0]] * (A[R[1]][C[1]] * A[R[2]][C[2]] - A[R[1]][C[2]] * A[R[2]][C[1]]) - A[R[0]][C[1]] * (A[R[1]][C[0]] * A[R[2]][C[2]] - A[R[1]][C[2]] * A[R[2]][C[0]]) +
           A[R[0]][C[2]] * (A[R[1]][C[0]] * A[R[2]][C[1]] - A[R[1]][C[1]] * A[R[2]][C[0]]);
}

/** |each state| of the eigenvector of M at Lambda: the largest column of adj(M - Lambda I), which M - Lambda I sends
 *  to zero (for a simple root the adjugate has rank one, every nonzero column the eigenvector). */
void ModeShape(const double M[4][4], const FComplex& Lambda, double Out[4])
{
    FComplex A[4][4];
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            A[I][J] = FComplex(M[I][J]) - (I == J ? Lambda : FComplex(0.0));
        }
    }
    double Best = -1.0;
    for (int32 J = 0; J < 4; ++J)
    {
        FComplex Column[4];
        double Norm = 0.0;
        for (int32 I = 0; I < 4; ++I)
        {
            Column[I] = ModeMinor(A, J, I) * ((I + J) % 2 ? -1.0 : 1.0);
            Norm += std::norm(Column[I]);
        }
        if (Norm > Best)
        {
            Best = Norm;
            for (int32 I = 0; I < 4; ++I)
            {
                Out[I] = std::abs(Column[I]);
            }
        }
    }
}

/** The share of the motion in angle of attack, |w| against |u| (longitudinal), or in sideslip, |v| / U0 against bank
 *  |phi| (lateral). */
double ContentShare(const double Shape[4], bool bLateral, double U0)
{
    const double Mine = bLateral ? Shape[0] / FMath::Max(U0, 1.0) : Shape[1];
    const double Other = bLateral ? Shape[3] : Shape[0];
    return Mine + Other > 0.0 ? Mine / (Mine + Other) : 0.5;
}

/** d(root) / d(tuned derivative K) for a simple real root X of x^4 + C[3] x^3 + ... + C[0]. */
double RootMove(double X, const FDual C[4], int32 K)
{
    const double Slope = ((4.0 * X + 3.0 * C[3].V) * X + 2.0 * C[2].V) * X + C[1].V;
    const double Moved = ((C[3].D[K] * X + C[2].D[K]) * X + C[1].D[K]) * X + C[0].D[K];
    return Slope != 0.0 ? -Moved / Slope : 0.0;
}

FMode FirstOrderMode(const TCHAR* Name, double Root, const FDual C[4])
{
    FMode Mode;
    Mode.Name = Name;
    Mode.Re = Mode.Re2 = Root;
    Mode.Frequency = FMath::Abs(Root);
    for (int32 K = 0; K < NumTuned; ++K)
    {
        Mode.Gradient[K] = RootMove(Root, C, K);
        Mode.FreqGradient[K] = Root < 0.0 ? -Mode.Gradient[K] : Mode.Gradient[K];
    }
    return Mode;
}

/** The second-order mode of roots P and Q (a pair, or two real roots), the polynomial's other roots being R1 and R2. */
FMode SecondOrderMode(const TCHAR* Name, const FComplex& P, const FComplex& Q, const FComplex& R1, const FComplex& R2, const FDual C[4])
{
    FMode Mode;
    Mode.Name = Name;
    Mode.bSecondOrder = true;
    const bool bPair = P.imag() != 0.0;
    const bool bPFaster = FMath::Abs(P.real()) >= FMath::Abs(Q.real());
    Mode.Re = bPair || bPFaster ? P.real() : Q.real();
    Mode.Re2 = bPair || !bPFaster ? Q.real() : P.real();
    Mode.Im = FMath::Abs(P.imag());
    const double A = -(P + Q).real(), B = (P * Q).real();
    const double Cr = -(R1 + R2).real(), Dr = (R1 * R2).real();
    if (B <= 0.0)
    {
        // a root at or past zero: no damping or frequency, and the tuning moves the divergent root itself
        Mode.Damping = 0.0;
        for (int32 K = 0; K < NumTuned; ++K)
        {
            Mode.Gradient[K] = RootMove(FMath::Max(Mode.Re, Mode.Re2), C, K);
        }
        return Mode;
    }
    const double Root = FMath::Sqrt(B);
    Mode.Damping = A / (2.0 * Root);
    Mode.Frequency = Root;
    for (int32 K = 0; K < NumTuned; ++K)
    {
        // rows: the x^3, x^2, x and constant coefficients of (x^2 + a x + b)(x^2 + c x + d); unknowns da, db, dc, dd
        TArray<double> Move;
        if (McpValidated::SolveLinear({{1.0, 0.0, 1.0, 0.0}, {Cr, 1.0, A, 1.0}, {Dr, Cr, B, A}, {0.0, Dr, 0.0, B}}, {C[3].D[K], C[2].D[K], C[1].D[K], C[0].D[K]}, Move))
        {
            Mode.Gradient[K] = Move[0] / (2.0 * Root) - A * Move[1] / (4.0 * B * Root);
            Mode.FreqGradient[K] = Move[1] / (2.0 * Root);
        }
    }
    return Mode;
}
} // namespace

void NameModes(const double M[4][4], const FDual C[4], const TArray<double>& Re, const TArray<double>& Im, bool bLateral, double U0, TArray<FMode>& Out)
{
    TArray<FModeRoot> Pairs, Reals; // a pair by its upper root
    for (int32 R = 0; R < Re.Num(); ++R)
    {
        if (Im[R] < 0.0)
        {
            continue;
        }
        FModeRoot Root;
        Root.Value = FComplex(Re[R], Im[R]);
        double Shape[4];
        ModeShape(M, Root.Value, Shape);
        Root.Share = ContentShare(Shape, bLateral, U0);
        (Im[R] > 0.0 ? Pairs : Reals).Add(Root);
    }
    if (Pairs.Num() * 2 + Reals.Num() != 4)
    {
        return;
    }
    auto ByShare = [](const FModeRoot& X, const FModeRoot& Y) { return X.Share > Y.Share; };
    auto BySpeed = [](const FModeRoot& X, const FModeRoot& Y) { return FMath::Abs(X.Value.real()) > FMath::Abs(Y.Value.real()); };
    Pairs.Sort(ByShare);
    // two second-order modes, the first of roots P and Q, the second of roots R and S
    auto TwoModes = [&Out, C](const TCHAR* First, const FComplex& P, const FComplex& Q, const TCHAR* Second, const FComplex& R, const FComplex& S) {
        Out.Add(SecondOrderMode(First, P, Q, R, S, C));
        Out.Add(SecondOrderMode(Second, R, S, P, Q, C));
    };
    if (!bLateral)
    {
        // the short period is the angle-of-attack motion, the phugoid the speed motion, either one a pair or split
        Reals.Sort(ByShare);
        if (Pairs.Num() == 2)
        {
            TwoModes(TEXT("short_period"), Pairs[0].Value, std::conj(Pairs[0].Value), TEXT("phugoid"), Pairs[1].Value, std::conj(Pairs[1].Value));
        }
        else if (Pairs.Num() == 1 && Pairs[0].Share >= 0.5 * (Reals[0].Share + Reals[1].Share))
        {
            TwoModes(TEXT("short_period"), Pairs[0].Value, std::conj(Pairs[0].Value), TEXT("phugoid"), Reals[0].Value, Reals[1].Value);
        }
        else if (Pairs.Num() == 1)
        {
            TwoModes(TEXT("short_period"), Reals[0].Value, Reals[1].Value, TEXT("phugoid"), Pairs[0].Value, std::conj(Pairs[0].Value));
        }
        else
        {
            TwoModes(TEXT("short_period"), Reals[0].Value, Reals[1].Value, TEXT("phugoid"), Reals[2].Value, Reals[3].Value);
        }
        return;
    }
    if (Pairs.Num() == 2)
    {
        // no real root: the sideslip pair is the Dutch roll, the bank pair the coupled roll-spiral oscillation
        TwoModes(TEXT("dutch_roll"), Pairs[0].Value, std::conj(Pairs[0].Value), TEXT("roll_spiral"), Pairs[1].Value, std::conj(Pairs[1].Value));
        return;
    }
    Reals.Sort(BySpeed);
    Out.Add(FirstOrderMode(TEXT("roll"), Reals[0].Value.real(), C));
    if (Pairs.Num() == 1)
    {
        const FModeRoot& Pair = Pairs[0];
        const FModeRoot& Left = Reals[1];
        const bool bDutch = Pair.Share >= Left.Share;
        Out.Add(SecondOrderMode(bDutch ? TEXT("dutch_roll") : TEXT("roll_spiral"), Pair.Value, std::conj(Pair.Value), Reals[0].Value, Left.Value, C));
        Out.Add(FirstOrderMode(bDutch ? TEXT("spiral") : TEXT("directional"), Left.Value.real(), C));
        return;
    }
    // four real roots: past the roll mode, the one moving sideslip least is the spiral, the other two the split Dutch roll
    TArray<FModeRoot> Rest = {Reals[1], Reals[2], Reals[3]};
    Rest.Sort(ByShare);
    Out.Add(SecondOrderMode(TEXT("dutch_roll"), Rest[0].Value, Rest[1].Value, Reals[0].Value, Rest[2].Value, C));
    Out.Add(FirstOrderMode(TEXT("spiral"), Rest[2].Value.real(), C));
}
} // namespace McpFlight

// Copyright (c) 2025 EngineWire Contributors
//
// The flying-quality modes (McpFlight.h). At trim the longitudinal states (u, w, q, theta) and the lateral ones (v, p,
// r, phi) decouple, so each 4 x 4 Jacobian is taken exactly by running the model on nested dual numbers: the inner
// derivatives are by the four states, the outer ones by the tuned derivatives. Each Jacobian's characteristic
// polynomial (Faddeev-LeVerrier) then carries its coefficients' sensitivities, and its roots are named into the modes
// with their damping and frequency gradients (McpFlightModeShapes.cpp).

#include "Flight/McpFlight.h"

namespace McpFlight
{
namespace
{
/** A dual over the four states whose value and derivatives are duals over the tuned derivatives. */
struct FD2
{
    FDual V;
    FDual D[4];
    FD2() = default;
    FD2(double Value) : V(Value) {}
    FD2(const FDual& Value) : V(Value) {}
};
FD2 Chain(const FD2& A, const FDual& Value, const FDual& Slope)
{
    FD2 Out(Value);
    for (int32 I = 0; I < 4; ++I)
    {
        Out.D[I] = Slope * A.D[I];
    }
    return Out;
}
FD2 operator+(const FD2& A, const FD2& B)
{
    FD2 Out(A.V + B.V);
    for (int32 I = 0; I < 4; ++I)
    {
        Out.D[I] = A.D[I] + B.D[I];
    }
    return Out;
}
FD2 operator-(const FD2& A) { return Chain(A, -A.V, FDual(-1.0)); }
FD2 operator-(const FD2& A, const FD2& B) { return A + -B; }
FD2 operator*(const FD2& A, const FD2& B)
{
    FD2 Out(A.V * B.V);
    for (int32 I = 0; I < 4; ++I)
    {
        Out.D[I] = A.D[I] * B.V + A.V * B.D[I];
    }
    return Out;
}
FD2 operator/(const FD2& A, const FD2& B)
{
    const FDual Inv = 1.0 / B.V;
    return A * Chain(B, Inv, -Inv * Inv);
}
FD2 Sqrt(const FD2& A)
{
    const FDual Root = McpValidated::Sqrt(A.V);
    return Chain(A, Root, 0.5 / Root);
}
FD2 Sin(const FD2& A) { return Chain(A, McpValidated::Sin(A.V), McpValidated::Cos(A.V)); }
FD2 Cos(const FD2& A) { return Chain(A, McpValidated::Cos(A.V), -McpValidated::Sin(A.V)); }

/** The 4 x 4 Jacobian (as duals over the tuned derivatives) of the states Which picks, at trim. */
void Jacobian(const FAircraft& A, const FTrim& T, bool bLateral, FDual Out[4][4])
{
    TTuned<FDual> Tuned;
    const TTuned<double> Plain = TunedOf(A);
    for (int32 K = 0; K < NumTuned; ++K)
    {
        Tuned.Values[K] = FDual::Param(Plain.Values[K], K);
    }
    const TState<double> At = TrimState(T);
    TState<FD2> S = {At.U, At.V, At.W, At.P, At.Q, At.R, At.Phi, At.Theta};
    FD2* const Long[4] = {&S.U, &S.W, &S.Q, &S.Theta};
    FD2* const Lat[4] = {&S.V, &S.P, &S.R, &S.Phi};
    for (int32 I = 0; I < 4; ++I)
    {
        (bLateral ? Lat : Long)[I]->D[I] = FDual(1.0);
    }
    FControls C;
    C.Elevator = T.Elevator;
    C.Throttle = T.Throttle;
    const TState<FD2> D = Derivatives(A, Tuned, S, C);
    const FD2* const Rows[4] = {bLateral ? &D.V : &D.U, bLateral ? &D.P : &D.W, bLateral ? &D.R : &D.Q, bLateral ? &D.Phi : &D.Theta};
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            Out[I][J] = Rows[I]->D[J];
        }
    }
}

/** det(lambda I - M) = lambda^4 + C[3] lambda^3 + ... + C[0], by Faddeev-LeVerrier. */
void CharPoly(const FDual M[4][4], FDual C[4])
{
    FDual Mk[4][4] = {}, Next[4][4];
    FDual Coef(1.0);
    for (int32 K = 1; K <= 4; ++K)
    {
        // M_k = A M_(k-1) + c_(n-k+1) I, then c_(n-k) = -tr(A M_k) / k
        for (int32 I = 0; I < 4; ++I)
        {
            for (int32 J = 0; J < 4; ++J)
            {
                FDual Sum = I == J ? Coef : FDual(0.0);
                for (int32 L = 0; L < 4; ++L)
                {
                    Sum += M[I][L] * Mk[L][J];
                }
                Next[I][J] = Sum;
            }
        }
        FDual Trace(0.0);
        for (int32 I = 0; I < 4; ++I)
        {
            for (int32 L = 0; L < 4; ++L)
            {
                Trace += M[I][L] * Next[L][I];
            }
            for (int32 J = 0; J < 4; ++J)
            {
                Mk[I][J] = Next[I][J];
            }
        }
        Coef = -Trace / double(K);
        C[4 - K] = Coef;
    }
}

void AddModes(const FDual M[4][4], bool bLateral, double U0, TArray<FMode>& Out)
{
    FDual C[4];
    CharPoly(M, C);
    TArray<double> Re, Im;
    PolyRoots({C[0].V, C[1].V, C[2].V, C[3].V}, Re, Im);
    double Values[4][4];
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            Values[I][J] = M[I][J].V;
        }
    }
    NameModes(Values, C, Re, Im, bLateral, U0, Out);
}
} // namespace

FModes ModesAt(const FAircraft& Aircraft, const FTrim& Trim)
{
    FModes Out;
    if (!Trim.bTrimmed || Aircraft.Ix <= 0.0 || Aircraft.Iz <= 0.0)
    {
        return Out;
    }
    FDual M[4][4];
    Jacobian(Aircraft, Trim, false, M);
    AddModes(M, false, Trim.Speed, Out.Modes);
    Jacobian(Aircraft, Trim, true, M);
    AddModes(M, true, Trim.Speed, Out.Modes);
    Out.bFound = true;
    return Out;
}
} // namespace McpFlight

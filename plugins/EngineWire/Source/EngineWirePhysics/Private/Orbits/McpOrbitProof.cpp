// Copyright (c) 2025 EngineWire Contributors
//
// Validated orbit proofs (McpOrbitProof.h).
//
// Apses: with r and v Taylor models over the six insertion errors, h = r x v, p = |h|^2 / mu and the eccentricity
// vector e = ((v^2 - mu/r) r - (r.v) v) / mu; then periapsis >= p_lo / (1 + |e|_hi) and apoapsis <= p_hi / (1 - |e|_hi),
// provided the energy v^2/2 - mu/r is negative over the whole box.
//
// Clearance: over a time segment, the mean anomaly is a Taylor model in time; Kepler's equation is solved by Newton's
// method on the polynomials, started from the point solution at the segment's middle carried along M by its slope (a
// start that converges for every e < 1, where M + e sin M does not near periapsis above e = 0.99), and the solution's
// error is proved by the mean value theorem: g(E) = E - e sin E - M has g' >= 1 - e, so |E - E_p| <= |g(E_p)| / (1 - e),
// with g(E_p) bounded as a Taylor model. Positions follow as models of time from the director's arrays (a, e, b, n, M0,
// P and Q, what the game evaluates; a moon's added to its parent's), and so does the squared distance between two
// bodies; a segment whose bound does not settle the claim is halved (branch and bound), down to MaxDepth halvings, within
// MaxSegments segments and the request's deadline.

#include "Orbits/McpOrbitProof.h"

#include "Foundation/Solvers/Validated/McpTaylorModel.h"

namespace McpOrbit
{
namespace
{
using McpValidated::FInterval;
using McpValidated::FTaylorModel;

constexpr int32 TimeOrder = 8;

using FTV = TV3<FTaylorModel>;

/** A body's position relative to its parent over [T0, T1], as models of time. */
FTV RelativeOverSegment(const FBody& Body, double T0, double T1)
{
    // t = Mid + Half x for x in [-1, 1], Half rounded up so the whole of [T0, T1] is covered; the mean anomaly
    // M0 + n t as a model of x, the rounding of its two coefficients held in its remainder
    const double Mid = 0.5 * (T0 + T1);
    const double Half = FMath::Max(McpValidated::Up(Mid - T0), McpValidated::Up(T1 - Mid));
    const FInterval MeanAt = FInterval(Body.El.M0) + FInterval(Body.N) * FInterval(Mid);
    const FInterval Rate = FInterval(Body.N) * FInterval(Half);
    const double E = Body.El.E;
    const double MeanMid = MeanAt.Mid();
    const FTaylorModel M = McpValidated::AddInterval(FTaylorModel::Variable(1, TimeOrder, 0, MeanMid, Rate.Mid()),
                                                     (MeanAt - FInterval(MeanMid)) + (Rate - FInterval(Rate.Mid())) * FInterval::Unit());
    // the start: E = M + e sin E at the middle, and dE/dM - 1 = e cos E / (1 - e cos E) along the segment
    const double EccMid = EccentricAnomaly(MeanMid, E);
    const double ECosMid = E * FMath::Cos(EccMid);
    FTaylorModel Ecc = (M + E * FMath::Sin(EccMid) + (M - MeanMid) * (ECosMid / (1.0 - ECosMid))).Polynomial();
    for (int32 Step = 0; Step < 8; ++Step)
    {
        Ecc = (Ecc - (Ecc - McpValidated::Sin(Ecc) * E - M) * McpValidated::Inverse(1.0 - McpValidated::Cos(Ecc) * E)).Polynomial();
    }
    const double Residual = (Ecc - McpValidated::Sin(Ecc) * E - M).Bound().Mag();
    const double Slack = McpValidated::Up(Residual / McpValidated::Down(1.0 - E));
    Ecc = McpValidated::AddInterval(Ecc, FInterval(-Slack, Slack));
    const TV3<double>& P = Body.P;
    const TV3<double>& Q = Body.Q;
    const FTaylorModel X = (McpValidated::Cos(Ecc) - E) * Body.El.A;
    const FTaylorModel Y = McpValidated::Sin(Ecc) * Body.B;
    return {X * P.X + Y * Q.X, X * P.Y + Y * Q.Y, X * P.Z + Y * Q.Z};
}

/** Index's position relative to the centre over the segment (INDEX_NONE: the centre itself). */
FTV OverSegment(const FSystem& System, int32 Index, double T0, double T1)
{
    const FTaylorModel Zero = FTaylorModel::Constant(1, TimeOrder, 0.0);
    FTV Out = {Zero, Zero, Zero};
    while (System.Bodies.IsValidIndex(Index))
    {
        Out = Out + RelativeOverSegment(System.Bodies[Index], T0, T1);
        Index = System.Bodies[Index].Parent;
    }
    return Out;
}

TV3<double> At(const FSystem& System, int32 Index, double Time)
{
    if (!System.Bodies.IsValidIndex(Index))
    {
        return {0.0, 0.0, 0.0};
    }
    return Positions(System, Time)[Index];
}
} // namespace

FApses ApsesOverBox(const FBody& Body, double PositionErrorCm, double VelocityErrorFraction)
{
    FApses Out;
    TV3<double> R0, V0;
    StateAt(Body, 0.0, R0, V0);
    const double Speed = Norm(V0);
    constexpr int32 Vars = 6, Order = 4;
    auto Var = [&](int32 Index, double Centre, double Radius) { return FTaylorModel::Variable(Vars, Order, Index, Centre, Radius); };
    const FTV R = {Var(0, R0.X, PositionErrorCm), Var(1, R0.Y, PositionErrorCm), Var(2, R0.Z, PositionErrorCm)};
    const FTV V = {Var(3, V0.X, VelocityErrorFraction * Speed), Var(4, V0.Y, VelocityErrorFraction * Speed), Var(5, V0.Z, VelocityErrorFraction * Speed)};
    const double Mu = Body.ParentMu;
    const FTaylorModel R2 = Dot(R, R);
    const FTaylorModel InvR = McpValidated::Inverse(McpValidated::Sqrt(R2));
    const FTaylorModel V2 = Dot(V, V);
    const FInterval Energy = (V2 * 0.5 - InvR * Mu).Bound();
    if (!Energy.IsFinite() || Energy.Hi >= 0.0)
    {
        return Out;
    }
    const FTV H = Cross(R, V);
    const FInterval SemiLatus = (Dot(H, H) / Mu).Bound();
    const FTV EVec = Scale(Scale(R, V2 - InvR * Mu) - Scale(V, Dot(R, V)), 1.0 / Mu);
    const FInterval E2 = Dot(EVec, EVec).Bound();
    const double EHi = McpValidated::Up(FMath::Sqrt(FMath::Max(0.0, E2.Hi)), 4);
    if (!SemiLatus.IsFinite() || !E2.IsFinite() || EHi >= 1.0)
    {
        return Out;
    }
    Out.bBound = true;
    Out.PeriapsisLo = McpValidated::Down(McpValidated::Down(SemiLatus.Lo) / McpValidated::Up(1.0 + EHi));
    Out.ApoapsisHi = McpValidated::Up(McpValidated::Up(SemiLatus.Hi) / McpValidated::Down(1.0 - EHi));
    return Out;
}

FClearance ProveClearance(const FSystem& System, int32 A, int32 B, double T0, double T1, double Needed, int32 MaxDepth, int32 MaxSegments,
                          const McpPhysicsLatent::FDeadline& Deadline)
{
    FClearance Out;
    Out.LeastLo = HUGE_VAL;
    Out.AtDistance = HUGE_VAL;
    // the first cut: no segment longer than an eighth of the fastest period involved
    double Shortest = T1 - T0;
    for (const int32 Index : {A, B})
    {
        for (int32 Walk = Index; System.Bodies.IsValidIndex(Walk); Walk = System.Bodies[Walk].Parent)
        {
            Shortest = FMath::Min(Shortest, 2.0 * McpValidated::Pi / System.Bodies[Walk].N / 8.0);
        }
    }
    // clamped while still a double: past MaxSegments no cut is reached anyway
    const int64 Cuts = static_cast<int64>(FMath::Clamp(FMath::CeilToDouble((T1 - T0) / Shortest), 1.0, double(MaxSegments) + 1.0));
    struct FSegment
    {
        double From, To;
        int32 Depth;
    };
    TArray<FSegment> Stack; // one cut's halvings, depth first: at most MaxDepth + 1 at a time
    const double Needed2 = Needed * Needed;
    bool bDeep = false;
    for (int64 Cut = 0; Cut < Cuts; ++Cut)
    {
        Stack.Add({T0 + (T1 - T0) * (double(Cut) / double(Cuts)), T0 + (T1 - T0) * (double(Cut + 1) / double(Cuts)), 0});
        while (Stack.Num() > 0)
        {
            if (Out.Segments >= MaxSegments || Deadline.Passed())
            {
                Out.Limit = Out.Segments >= MaxSegments ? FClearance::ELimit::Segments : FClearance::ELimit::Time;
                return Out;
            }
            const FSegment Seg = Stack.Pop();
            ++Out.Segments;
            // a computed point first: a real approach closer than Needed ends the proof with a counterexample
            const double Mid = 0.5 * (Seg.From + Seg.To);
            const double Here = Norm(At(System, A, Mid) - At(System, B, Mid));
            if (Here < Out.AtDistance)
            {
                Out.AtDistance = Here;
                Out.AtTime = Mid;
            }
            if (Here < Needed)
            {
                Out.Verdict = FClearance::EVerdict::Violated;
                return Out;
            }
            const FTV D = OverSegment(System, A, Seg.From, Seg.To) - OverSegment(System, B, Seg.From, Seg.To);
            const FInterval Dist2 = Dot(D, D).Bound();
            if (Dist2.IsFinite() && Dist2.Lo >= Needed2)
            {
                Out.LeastLo = FMath::Min(Out.LeastLo, McpValidated::Down(FMath::Sqrt(Dist2.Lo), 4));
                continue;
            }
            if (Seg.Depth >= MaxDepth)
            {
                bDeep = true;
                continue;
            }
            Stack.Add({Mid, Seg.To, Seg.Depth + 1});
            Stack.Add({Seg.From, Mid, Seg.Depth + 1});
        }
    }
    Out.Verdict = bDeep ? FClearance::EVerdict::Unproved : FClearance::EVerdict::Proved;
    Out.Limit = bDeep ? FClearance::ELimit::Depth : FClearance::ELimit::None;
    return Out;
}
} // namespace McpOrbit

// Copyright (c) 2025 EngineWire Contributors
//
// audit_orbits' rules (McpOrbitAudit.h). Every rule that says "proved" holds for the real Kepler motion over the whole
// span: the bounds come from McpOrbitProof's validated arithmetic, never from samples.

#include "Orbits/McpOrbitAudit.h"

#include "McpPhysicsFindings.h"
#include "Orbits/McpOrbitProof.h"

namespace McpOrbit
{
namespace
{
using McpPhysicsFindings::Finding;
using McpPhysicsFindings::Round;

TArray<TSharedPtr<FJsonValue>> Vector(const TV3<double>& V)
{
    return {MakeShared<FJsonValueNumber>(Round(V.X)), MakeShared<FJsonValueNumber>(Round(V.Y)), MakeShared<FJsonValueNumber>(Round(V.Z))};
}

double Period(const FBody& Body) { return 2.0 * McpValidated::Pi / Body.N; }

/** The least distance from its parent's centre that Body's periapsis must keep. */
double FloorOf(const FSystem& System, const FBody& Body)
{
    return Body.Parent == INDEX_NONE ? System.CentreRadiusCm + System.KeepOutCm + Body.RadiusCm : System.Bodies[Body.Parent].RadiusCm + Body.RadiusCm;
}

/** The parameter a caller raises to go further, for a pair the proof left unproved. */
const TCHAR* LimitName(FClearance::ELimit Limit)
{
    return Limit == FClearance::ELimit::Segments ? TEXT("maxSegments") : Limit == FClearance::ELimit::Time ? TEXT("budgetMs") : TEXT("maxDepth");
}

/** A pair whose clearance is proved in time, with what it needs. */
struct FAuditPair
{
    int32 A = 0;
    int32 B = INDEX_NONE; // INDEX_NONE: the centre
    double Needed = 0.0;
};
} // namespace

double LongestPeriod(const FSystem& System)
{
    double Out = 0.0;
    for (const FBody& Body : System.Bodies)
    {
        Out = FMath::Max(Out, Period(Body));
    }
    return Out;
}

TSharedPtr<FJsonObject> AuditSystem(const FSystem& System, const FAuditOptions& Options, const McpPhysicsLatent::FDeadline& Deadline)
{
    const double Started = FPlatformTime::Seconds();
    TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows, PairRows;
    const int32 Num = System.Bodies.Num();
    const double Span = Options.SpanSeconds > 0.0 ? Options.SpanSeconds : LongestPeriod(System);
    TArray<FApses> Apses;
    TArray<FString> Impacts, Unbound, Escapes, Moved, Unproved, Close;
    for (int32 Index = 0; Index < Num; ++Index)
    {
        const FBody& Body = System.Bodies[Index];
        const FApses A = ApsesOverBox(Body, Options.PositionErrorCm, Options.VelocityErrorFraction);
        Apses.Add(A);
        const FString ParentName = Body.Parent == INDEX_NONE ? (System.Centre.IsEmpty() ? FString(TEXT("the centre")) : System.Centre) : System.Bodies[Body.Parent].Actor;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actor"), Body.Actor);
        Row->SetStringField(TEXT("orbits"), ParentName);
        Row->SetNumberField(TEXT("semiMajorAxisCm"), Round(Body.El.A));
        Row->SetNumberField(TEXT("eccentricity"), Round(Body.El.E, 1e-6));
        Row->SetNumberField(TEXT("inclinationDeg"), Round(FMath::RadiansToDegrees(Body.El.I), 1e-3));
        Row->SetNumberField(TEXT("periodSeconds"), Round(Period(Body), 1e-3));
        Row->SetNumberField(TEXT("periapsisCm"), Round(Body.El.A * (1.0 - Body.El.E)));
        Row->SetNumberField(TEXT("apoapsisCm"), Round(Body.El.A * (1.0 + Body.El.E)));
        const double Floor = FloorOf(System, Body);
        if (!A.bBound)
        {
            Unbound.Add(Body.Actor);
        }
        else
        {
            Row->SetNumberField(TEXT("provedPeriapsisCm"), Round(A.PeriapsisLo));
            Row->SetNumberField(TEXT("provedApoapsisCm"), Round(A.ApoapsisHi));
            if (A.PeriapsisLo < Floor)
            {
                Impacts.Add(FString::Printf(TEXT("%s: periapsis %.0f cm (proved low %.0f) against %.0f cm about %s"), *Body.Actor, Body.El.A * (1.0 - Body.El.E), A.PeriapsisLo, Floor, *ParentName));
            }
        }
        if (Body.Parent != INDEX_NONE && A.bBound)
        {
            const FBody& Parent = System.Bodies[Body.Parent];
            const double Soi = SphereOfInfluence(Parent.El.A * (1.0 - Parent.El.E), Parent.Mu, Parent.ParentMu);
            Row->SetNumberField(TEXT("parentSphereOfInfluenceCm"), Round(Soi));
            if (A.ApoapsisHi >= Soi)
            {
                Escapes.Add(FString::Printf(TEXT("%s: apoapsis up to %.0f cm, %s's sphere of influence %.0f cm"), *Body.Actor, A.ApoapsisHi, *Parent.Actor, Soi));
            }
        }
        if (Options.Placed.IsValidIndex(Index) && Options.Placed[Index].IsSet())
        {
            const TV3<double> Model = System.CentreAt + Positions(System, 0.0)[Index];
            const double Off = Norm(Options.Placed[Index].GetValue() - Model);
            Row->SetArrayField(TEXT("startCm"), Vector(Model));
            if (Off > Options.ToleranceCm)
            {
                Moved.Add(FString::Printf(TEXT("%s: %.1f cm from where its orbit starts"), *Body.Actor, Off));
            }
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    // third_law: one mu per parent from all of its bodies
    TArray<FString> Inconsistent;
    for (int32 Parent = -1; Parent < Num; ++Parent)
    {
        double Lo = HUGE_VAL, Hi = 0.0;
        for (const FBody& Body : System.Bodies)
        {
            if (Body.Parent == Parent)
            {
                Lo = FMath::Min(Lo, Body.ParentMu);
                Hi = FMath::Max(Hi, Body.ParentMu);
            }
        }
        if (Hi > 0.0 && Hi - Lo > 1e-6 * Hi)
        {
            Inconsistent.Add(FString::Printf(TEXT("%s: mu from %.6g to %.6g"), Parent < 0 ? TEXT("the centre") : *System.Bodies[Parent].Actor, Lo, Hi));
        }
    }
    // clearance: disjoint apsis annuli about one parent at once, every other pair in time
    double Least = HUGE_VAL;
    int32 Proved = 0, ByAnnulus = 0, Segments = 0;
    TArray<FAuditPair> InTime;
    auto Pair = [&](int32 A, int32 B) {
        const bool bCentre = B == INDEX_NONE;
        const double Needed = System.Bodies[A].RadiusCm + (bCentre ? System.CentreRadiusCm + System.KeepOutCm : System.Bodies[B].RadiusCm);
        if (!bCentre && System.Bodies[A].Parent == System.Bodies[B].Parent && Apses[A].bBound && Apses[B].bBound)
        {
            // one origin: |rA - rB| >= | |rA| - |rB| |, so disjoint apsis annuli prove the gap at every instant
            const double Gap = FMath::Max(Apses[B].PeriapsisLo - Apses[A].ApoapsisHi, Apses[A].PeriapsisLo - Apses[B].ApoapsisHi);
            if (Gap >= Needed)
            {
                Least = FMath::Min(Least, Gap);
                ++Proved, ++ByAnnulus;
                return;
            }
        }
        InTime.Add({A, B, Needed});
    };
    for (int32 A = 0; A < Num; ++A)
    {
        for (int32 B = A + 1; B < Num; ++B)
        {
            if (System.Bodies[B].Parent != A) // a moon against its own parent is the impact rule
            {
                Pair(A, B);
            }
        }
        if (System.Bodies[A].Parent != INDEX_NONE)
        {
            Pair(A, INDEX_NONE);
        }
    }
    FClearance::ELimit Spent = FClearance::ELimit::None; // a budget that stopped some pair
    for (int32 Job = 0; Job < InTime.Num(); ++Job)
    {
        const FAuditPair& P = InTime[Job];
        const FString NameB = P.B == INDEX_NONE ? (System.Centre.IsEmpty() ? FString(TEXT("the centre")) : System.Centre) : System.Bodies[P.B].Actor;
        const int32 Share = FMath::Max(0, Options.MaxSegments - Segments) / (InTime.Num() - Job);
        const FClearance C = ProveClearance(System, P.A, P.B, 0.0, Span, P.Needed, Options.MaxDepth, Share, Deadline);
        Segments += C.Segments;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("a"), System.Bodies[P.A].Actor);
        Row->SetStringField(TEXT("b"), NameB);
        Row->SetNumberField(TEXT("neededCm"), Round(P.Needed));
        if (C.AtDistance < HUGE_VAL)
        {
            Row->SetNumberField(TEXT("closestSeenCm"), Round(C.AtDistance));
            Row->SetNumberField(TEXT("closestSeenAtSeconds"), Round(C.AtTime / System.TimeScale, 1e-3));
        }
        Row->SetNumberField(TEXT("segments"), C.Segments);
        if (C.Verdict == FClearance::EVerdict::Proved)
        {
            Row->SetStringField(TEXT("verdict"), TEXT("proved"));
            Row->SetNumberField(TEXT("provedLeastCm"), Round(C.LeastLo));
            Least = FMath::Min(Least, C.LeastLo);
            ++Proved;
        }
        else if (C.Verdict == FClearance::EVerdict::Violated)
        {
            Row->SetStringField(TEXT("verdict"), TEXT("violated"));
            Close.Add(FString::Printf(TEXT("%s and %s: %.0f cm apart at %.2f s (game time), %.0f cm needed"), *System.Bodies[P.A].Actor, *NameB, C.AtDistance,
                                      C.AtTime / System.TimeScale, P.Needed));
        }
        else
        {
            Row->SetStringField(TEXT("verdict"), TEXT("unproved"));
            Row->SetStringField(TEXT("limit"), LimitName(C.Limit));
            Unproved.Add(FString::Printf(TEXT("%s and %s (%s)"), *System.Bodies[P.A].Actor, *NameB, LimitName(C.Limit)));
            Spent = C.Limit == FClearance::ELimit::Depth ? Spent : C.Limit;
        }
        PairRows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Finding(Problems, TEXT("unbound"), Unbound.Num(), TEXT("Orbits that are not proved elliptic over the insertion box: some state in it escapes or the bound does not settle."), Unbound);
    Finding(Problems, TEXT("impact"), Impacts.Num(), TEXT("Periapses below what the body must clear (the parent's radius and its own, and keepOutCm about the centre)."), Impacts);
    Finding(Problems, TEXT("third_law"), Inconsistent.Num(), TEXT("The bodies about one parent move as if it had different masses: their mean motions break Kepler's third law."), Inconsistent);
    Finding(Problems, TEXT("soi"), Escapes.Num(), TEXT("Moons whose apoapsis leaves the parent's sphere of influence, where the parent's grip no longer dominates."), Escapes);
    Finding(Problems, TEXT("clearance"), Close.Num(), TEXT("Bodies that come closer than their radii allow (a computed instant, a real approach)."), Close);
    Finding(Problems, TEXT("placement"), Moved.Num(), TEXT("Actors not where their orbit starts: the level was edited after the orbits were compiled."), Moved);
    Finding(Notes, TEXT("unproved"), Unproved.Num(),
            FString::Printf(TEXT("Pairs neither proved apart nor found too close, each with the bound that stopped it: maxDepth (a segment still undecided after %d halvings), "
                                 "maxSegments (the segment budget of %d was spent) or budgetMs (the time budget of %d ms ran out). Raise it or shorten spanSeconds."),
                            Options.MaxDepth, Options.MaxSegments, Options.BudgetMs),
            Unproved);
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("verdict"), Problems.Num() ? TEXT("problems") : Unproved.Num() ? TEXT("unproved") : TEXT("ok"));
    Out->SetArrayField(TEXT("problems"), Problems);
    Out->SetArrayField(TEXT("notes"), Notes);
    Out->SetNumberField(TEXT("spanSeconds"), Round(Span / System.TimeScale, 1e-3));
    Out->SetNumberField(TEXT("orbitSpanSeconds"), Round(Span, 1e-3));
    Out->SetNumberField(TEXT("pairsProved"), Proved);
    Out->SetNumberField(TEXT("pairsByAnnulus"), ByAnnulus);
    Out->SetNumberField(TEXT("clearanceSegments"), Segments);
    Out->SetNumberField(TEXT("maxSegments"), Options.MaxSegments);
    Out->SetNumberField(TEXT("budgetMs"), Options.BudgetMs);
    Out->SetStringField(TEXT("budgetSpent"), Spent == FClearance::ELimit::None ? TEXT("none") : LimitName(Spent));
    Out->SetNumberField(TEXT("proofMs"), FMath::RoundToDouble((FPlatformTime::Seconds() - Started) * 1000.0));
    if (Least < HUGE_VAL)
    {
        Out->SetNumberField(TEXT("provedLeastClearanceCm"), Round(Least));
    }
    Out->SetArrayField(TEXT("bodies"), Rows);
    Out->SetArrayField(TEXT("pairs"), PairRows);
    return Out;
}
} // namespace McpOrbit

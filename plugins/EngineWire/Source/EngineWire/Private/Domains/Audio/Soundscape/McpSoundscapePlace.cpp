// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"

#include "Foundation/Solvers/CpSat/McpCpSat.h"

namespace McpSoundscape
{
namespace
{
// The program over the candidates, built once and solved phase by phase.
struct FProgram
{
    McpCpSat::FModel M;
    TArray<TArray<int32>> X;       // per candidate, per volume
    TArray<TArray<int32>> Covered; // per layer, per listener: the band holds (INDEX_NONE outside its zone)
    McpCpSat::FExpr Target, Coverage, Leaks, Count;
};

void Build(const FOptions& Options, const FSite& Site, const TArray<FCandidate>& Candidates, FProgram& P)
{
    // x[c][k] plays candidate c at volume k (at most one per candidate); covered[l][s] holds layer l's level at s within
    // its band; leak[l][s] lets it rise over its quiet level outside its zone; at every listener at most VoiceBudget
    // emitters are within reach. Levels are intensities in units of a bound / Scale, rounded towards the safe side: a
    // listener's level counts from below in units of its band's floor rounded down (Scale reaches the floor), from above
    // in the same units rounded up (Top keeps under the ceiling), and a leak in units of the quiet level rounded up, so
    // what the program holds holds for the exact intensities PredictCovered and the judge sum.
    const int32 NL = Options.Layers.Num(), NS = Site.Listeners.Num();
    McpCpSat::FModel& M = P.M;
    P.X.SetNum(Candidates.Num());
    for (int32 C = 0; C < Candidates.Num(); ++C)
    {
        for (int32 K = 0; K < Options.Layers[Candidates[C].Layer].Volumes.Num(); ++K)
        {
            P.X[C].Add(M.NewBool());
            P.Count.Add(P.X[C].Last(), 1);
        }
        if (P.X[C].Num() > 1)
        {
            M.AtMostOne(P.X[C]);
        }
    }
    TArray<TArray<McpCpSat::FExpr>> Low, High, Leak;
    TArray<int64> Top;
    Low.SetNum(NL);
    High.SetNum(NL);
    Leak.SetNum(NL);
    for (int32 L = 0; L < NL; ++L)
    {
        Low[L].SetNum(NS);
        High[L].SetNum(NS);
        Leak[L].SetNum(NS);
        Top.Add(int64(FMath::FloorToDouble(Scale * ToIntensity(Options.Layers[L].MaxDb) / ToIntensity(Options.Layers[L].MinDb))));
    }
    TArray<McpCpSat::FExpr> Voices;
    Voices.SetNum(NS);
    for (int32 C = 0; C < Candidates.Num(); ++C)
    {
        const int32 L = Candidates[C].Layer;
        const FLayer& Layer = Options.Layers[L];
        const double Floor = ToIntensity(Layer.MinDb), Quiet = ToIntensity(Layer.QuietDb);
        for (const TPair<int32, double>& R : Candidates[C].Reach)
        {
            for (int32 K = 0; K < P.X[C].Num(); ++K)
            {
                const double I = FMath::Square(Layer.Volumes[K] * R.Value);
                if (Site.InZone[L][R.Key])
                {
                    const int64 Below = Units(I, Floor, false, int64(Scale)), Above = Units(I, Floor, true, Top[L] + 1);
                    if (Below > 0) { Low[L][R.Key].Add(P.X[C][K], Below); }
                    if (Above > 0) { High[L][R.Key].Add(P.X[C][K], Above); }
                }
                else
                {
                    const int64 Q = Units(I, Quiet, true, int64(Scale) + 1);
                    if (Q > 0) { Leak[L][R.Key].Add(P.X[C][K], Q); }
                }
                Voices[R.Key].Add(P.X[C][K], 1);
            }
        }
    }
    for (int32 S = 0; S < NS; ++S)
    {
        if (Voices[S].Vars.Num() > Options.VoiceBudget)
        {
            M.Linear(Voices[S], 0, Options.VoiceBudget);
        }
    }
    P.Covered.SetNum(NL);
    TArray<int32> ZoneSize, Elsewhere;
    ZoneSize.Init(0, NL);
    Elsewhere.Init(0, NL);
    TArray<TArray<int32>> LeakLiterals;
    LeakLiterals.SetNum(NL);
    int32 Largest = 1, LargestElsewhere = 1;
    for (int32 L = 0; L < NL; ++L)
    {
        P.Covered[L].Init(INDEX_NONE, NS);
        for (int32 S = 0; S < NS; ++S)
        {
            if (Site.InZone[L][S])
            {
                P.Covered[L][S] = M.NewBool();
                M.Linear(Low[L][S], int64(Scale), MAX_int64 / 4, {P.Covered[L][S]});
                M.Linear(High[L][S], 0, Top[L], {P.Covered[L][S]});
                ++ZoneSize[L];
            }
            else
            {
                ++Elsewhere[L];
                if (Leak[L][S].Vars.Num() > 0)
                {
                    const int32 Q = M.NewBool();
                    M.Linear(Leak[L][S], 0, int64(Scale), {McpCpSat::Not(Q)});
                    LeakLiterals[L].Add(Q);
                }
            }
        }
        Largest = FMath::Max(Largest, ZoneSize[L]);
        LargestElsewhere = FMath::Max(LargestElsewhere, Elsewhere[L]);
    }
    // A leak counts as its share of the listeners outside the layer's zone, as the leakage rule judges it.
    for (int32 L = 0; L < NL; ++L)
    {
        const int64 Weight = FMath::Max<int64>(1, FMath::RoundToInt64(double(LargestElsewhere) / FMath::Max(1, Elsewhere[L])));
        for (const int32 Q : LeakLiterals[L])
        {
            P.Leaks.Add(Q, Weight);
        }
    }
    // Coverage counts each layer as its share of its own zone (a listener of a small zone weighs as many times more as
    // its zone is smaller), so a layer heard in one room is not traded away for a few more listeners of a layer heard
    // everywhere. The first phase counts it only up to the share the layer asks for: past its rule, more coverage is
    // worth less than a quiet room, which the second phase weighs; the third takes what coverage is left.
    for (int32 L = 0; L < NL; ++L)
    {
        if (ZoneSize[L] == 0)
        {
            continue;
        }
        const int64 Weight = FMath::Max<int64>(1, FMath::RoundToInt64(double(Largest) / ZoneSize[L]));
        const int32 Wanted = RequiredCount(Options.Layers[L].Share, ZoneSize[L]);
        const int32 T = M.NewInt(0, Wanted);
        McpCpSat::FExpr Enough = McpCpSat::FExpr::Var(T, -1);
        for (int32 S = 0; S < NS; ++S)
        {
            if (P.Covered[L][S] != INDEX_NONE)
            {
                Enough.Add(P.Covered[L][S], 1);
                P.Coverage.Add(P.Covered[L][S], -Weight);
            }
        }
        M.Linear(Enough, 0, MAX_int64 / 4);
        P.Target.Add(T, -Weight);
    }
}
} // namespace

bool Place(UWorld* World, const FOptions& Options, const FSite& Site, FPlacement& Out, FString& OutError, FString& OutCode)
{
    FString Why;
    if (!McpCpSat::Available(Why))
    {
        OutError = FString::Printf(TEXT("CP-SAT is not available: %s"), *Why);
        OutCode = TEXT("SOLVER_UNAVAILABLE");
        return false;
    }
    TArray<FCandidate> Spots;
    if (!Candidates(World, Options, Site, Spots, OutError, OutCode))
    {
        return false;
    }
    Out.Candidates = Spots.Num();
    FProgram P;
    Build(Options, Site, Spots, P);

    // Lexicographic, phase by phase: each layer's coverage up to its share; then, holding it, the fewest leaks; then
    // the rest of the coverage; then the fewest emitters. Each phase holds what the last reached and starts from it.
    // Nothing placed meets every constraint: the first phase starts from it, so one cut short still has a placement.
    for (int32 V = 0; V < P.M.NumVars(); ++V) { P.M.Hint(V, 0); }
    const McpCpSat::FExpr* Phases[4] = {&P.Target, &P.Leaks, &P.Coverage, &P.Count};
    const TCHAR* PhaseNames[4] = {TEXT("coverage to share"), TEXT("leakage"), TEXT("coverage"), TEXT("emitters")};
    McpCpSat::FResult R;
    bool bAllOptimal = true;
    TArray<FString> Report;
    for (int32 Phase = 0; Phase < 4; ++Phase)
    {
        if (Phases[Phase]->Vars.Num() == 0)
        {
            continue;
        }
        // The time left, shared out: a phase takes what it needs of its part, and what it leaves goes to the next. Once
        // the time limit is spent no phase runs: the placement is the last phase's.
        const double Remaining = Options.Seconds - Out.WallSeconds;
        if (Remaining <= 0.0)
        {
            bAllOptimal = false;
            Report.Add(FString::Printf(TEXT("%s not run: time limit spent"), PhaseNames[Phase]));
            continue;
        }
        P.M.Minimize(*Phases[Phase]);
        // Linearization level 2 puts the band constraints' big-M relaxations in the LP, which is what bounds coverage.
        McpCpSat::FParams Params;
        Params.Seconds = Remaining * (Phase == 3 ? 1.0 : 0.5);
        Params.LinearizationLevel = 2;
        const McpCpSat::FResult Next = McpCpSat::Solve(P.M, Params);
        Out.WallSeconds += Next.WallSeconds;
        if (!Next.HasSolution())
        {
            if (!R.HasSolution()) // no earlier phase placed anything to fall back on
            {
                const bool bLate = Next.Status == McpCpSat::EStatus::Unknown;
                OutError = bLate ? FString::Printf(TEXT("CP-SAT found no placement in its %.1f s: give more seconds."), Params.Seconds)
                                 : FString::Printf(TEXT("CP-SAT found no placement (%s)%s%s."), McpCpSat::StatusName(Next.Status), Next.Why.IsEmpty() ? TEXT("") : TEXT(": "), *Next.Why);
                OutCode = bLate ? TEXT("TIMEOUT") : TEXT("NO_PLACEMENT");
                return false;
            }
            bAllOptimal = false;
            Report.Add(FString::Printf(TEXT("%s %s"), PhaseNames[Phase], McpCpSat::StatusName(Next.Status)));
            break;
        }
        R = Next;
        bAllOptimal = bAllOptimal && R.Status == McpCpSat::EStatus::Optimal;
        Report.Add(FString::Printf(TEXT("%s %s %.0f (bound %.0f)"), PhaseNames[Phase], McpCpSat::StatusName(R.Status), FMath::Abs(R.Objective), FMath::Abs(R.Bound)));
        P.M.Linear(*Phases[Phase], MIN_int64 / 4, FMath::RoundToInt64(R.Objective));
        P.M.ClearHints();
        for (int32 V = 0; V < R.Values.Num(); ++V)
        {
            P.M.Hint(V, R.Values[V]);
        }
    }
    if (!R.HasSolution())
    {
        OutError = FString::Printf(TEXT("CP-SAT found no placement in %.1f s: give more seconds."), Options.Seconds);
        OutCode = TEXT("TIMEOUT");
        return false;
    }
    Out.Variables = P.M.NumVars();
    Out.Constraints = P.M.NumConstraints();
    Out.Status = bAllOptimal ? TEXT("optimal") : TEXT("feasible");
    Out.Phases = FString::Join(Report, TEXT("; "));
    Out.Objective = R.Objective;
    Out.Bound = R.Bound;
    TArray<int32> Chosen;
    Chosen.Init(INDEX_NONE, Spots.Num());
    for (int32 C = 0; C < Spots.Num(); ++C)
    {
        for (int32 K = 0; K < P.X[C].Num(); ++K)
        {
            if (!R.True(P.X[C][K]))
            {
                continue;
            }
            Chosen[C] = K;
            const FLayer& Layer = Options.Layers[Spots[C].Layer];
            FVoice Voice;
            Voice.Layer = Spots[C].Layer;
            Voice.At = Spots[C].At;
            Voice.Settings = Attenuation(Layer);
            Voice.Volume = Layer.Volumes[K];
            Voice.bInterior = Layer.bAmbientZones;
            Voice.Spectrum = Layer.Spectrum;
            Voice.SpectrumRate = Layer.SpectrumRate;
            Out.Voices.Add(Voice);
        }
    }
    Out.PredictedCovered = PredictCovered(Options, Site, Spots, Chosen);
    return true;
}
} // namespace McpSoundscape

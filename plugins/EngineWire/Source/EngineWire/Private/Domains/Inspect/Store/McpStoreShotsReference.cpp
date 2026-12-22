// Copyright (c) 2025 EngineWire Contributors
//
// The storefront objective's reference maximisers, which the lazy greedy is held to (McpStoreShots.h): the plain greedy,
// which grades every candidate each round, and the exhaustive best over every set of Count.
#include "Domains/Inspect/Store/McpStoreShots.h"
#include "Domains/Inspect/Store/McpStoreShotsObjective.h"

namespace McpStoreShots
{
FSelection SelectPlain(const FProblem& Problem)
{
    using namespace McpStoreShots::Objective;
    FSelection Out;
    FState State(Problem);
    TMap<int32, double> Grades;
    TSet<int32> Chosen;
    for (int32 V = 0; V < Problem.Coverage.Num(); ++V)
    {
        if (Problem.Grade && Problem.Quality > 0.0 && May(Problem, V))
        {
            Grades.Add(V, FMath::Clamp(Problem.Grade(V), 0.0, 1.0));
            ++Out.Graded;
        }
    }
    for (int32 Round = 0; Round < Problem.Count; ++Round)
    {
        int32 BestView = INDEX_NONE;
        double BestGain = -1.0;
        for (int32 V = 0; V < Problem.Coverage.Num(); ++V)
        {
            if (Chosen.Contains(V) || !May(Problem, V))
            {
                continue;
            }
            const double G = Gain(Problem, State, V, KnownGrade(Grades, V));
            ++Out.Evaluations;
            if (G > BestGain)
            {
                BestGain = G;
                BestView = V;
            }
        }
        if (BestView == INDEX_NONE)
        {
            break;
        }
        FPick Pick;
        Pick.View = BestView;
        Pick.Gain = BestGain;
        Out.Picks.Add(Pick);
        Out.Value += BestGain;
        State.Add(Problem, BestView);
        Chosen.Add(BestView);
    }
    Certify(Problem, State, Chosen, Grades, Out);
    return Out;
}

double Optimum(const FProblem& Problem, TArray<int32>& OutSet)
{
    using namespace McpStoreShots::Objective;
    TMap<int32, double> Grades;
    TArray<int32> Views;
    for (int32 V = 0; V < Problem.Coverage.Num(); ++V)
    {
        if (May(Problem, V))
        {
            Views.Add(V);
            if (Problem.Grade && Problem.Quality > 0.0)
            {
                Grades.Add(V, FMath::Clamp(Problem.Grade(V), 0.0, 1.0));
            }
        }
    }
    const int32 K = FMath::Min(Problem.Count, Views.Num());
    double Best = -1.0;
    TArray<int32> Index;
    for (int32 I = 0; I < K; ++I)
    {
        Index.Add(I);
    }
    while (true)
    {
        TArray<int32> Set;
        for (const int32 I : Index)
        {
            Set.Add(Views[I]);
        }
        const double F = Value(Problem, Set, Grades);
        if (F > Best)
        {
            Best = F;
            OutSet = Set;
        }
        int32 J = K - 1;
        while (J >= 0 && Index[J] == Views.Num() - K + J)
        {
            --J;
        }
        if (J < 0)
        {
            break;
        }
        ++Index[J];
        for (int32 L = J + 1; L < K; ++L)
        {
            Index[L] = Index[L - 1] + 1;
        }
    }
    return Best;
}
} // namespace McpStoreShots

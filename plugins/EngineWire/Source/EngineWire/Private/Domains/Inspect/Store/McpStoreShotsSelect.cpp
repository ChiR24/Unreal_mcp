// Copyright (c) 2025 EngineWire Contributors
//
// The storefront objective and its lazy greedy maximisation (McpStoreShots.h).
#include "Domains/Inspect/Store/McpStoreShots.h"

namespace McpStoreShots
{
namespace
{
// What the chosen set already gives: each subject's uncovered share and each candidate's best likeness to a pick.
struct FState
{
    TArray<double> Uncovered;
    TArray<double> Best;
    double TotalWeight = 0.0;

    explicit FState(const FProblem& Problem)
    {
        Uncovered.Init(1.0, Problem.Weights.Num());
        Best.Init(0.0, Problem.Similarity.Num());
        for (const double W : Problem.Weights)
        {
            TotalWeight += FMath::Max(W, 0.0);
        }
    }

    void Add(const FProblem& Problem, int32 View)
    {
        for (int32 I = 0; I < Uncovered.Num(); ++I)
        {
            Uncovered[I] *= 1.0 - FMath::Clamp(Problem.Coverage[View][I], 0.0, 1.0);
        }
        for (int32 U = 0; U < Best.Num(); ++U)
        {
            Best[U] = FMath::Max(Best[U], Problem.Similarity[View][U]);
        }
    }
};

bool May(const FProblem& Problem, int32 View)
{
    return !Problem.Allowed.IsValidIndex(View) || Problem.Allowed[View];
}

// The marginal gain of View given State, with its frame graded Grade (1 when not drawn: an upper bound).
double Gain(const FProblem& Problem, const FState& State, int32 View, double Grade)
{
    double Covered = 0.0;
    for (int32 I = 0; I < State.Uncovered.Num(); ++I)
    {
        Covered += FMath::Max(Problem.Weights[I], 0.0) * State.Uncovered[I] * FMath::Clamp(Problem.Coverage[View][I], 0.0, 1.0);
    }
    double Out = State.TotalWeight > 0.0 ? Covered / State.TotalWeight : 0.0;
    if (State.Best.Num() > 0 && Problem.Diversity > 0.0)
    {
        double Closer = 0.0;
        for (int32 U = 0; U < State.Best.Num(); ++U)
        {
            Closer += FMath::Max(0.0, Problem.Similarity[View][U] - State.Best[U]);
        }
        Out += Problem.Diversity * Closer / State.Best.Num();
    }
    if (Problem.Grade && Problem.Quality > 0.0)
    {
        Out += Problem.Quality * FMath::Clamp(Grade, 0.0, 1.0) / FMath::Max(Problem.Count, 1);
    }
    return Out;
}

double KnownGrade(const TMap<int32, double>& Grades, int32 View)
{
    const double* Known = Grades.Find(View);
    return Known ? *Known : 1.0;
}

// f(S) + the sum of the Count largest marginal gains with respect to S (Leskovec et al. 2007): f(OPT) is no more.
void Certify(const FProblem& Problem, const FState& State, const TSet<int32>& Chosen, const TMap<int32, double>& Grades, FSelection& Out)
{
    TArray<double> Gains;
    for (int32 V = 0; V < Problem.Coverage.Num(); ++V)
    {
        if (!Chosen.Contains(V) && May(Problem, V))
        {
            Gains.Add(Gain(Problem, State, V, KnownGrade(Grades, V)));
        }
    }
    Gains.Sort([](double L, double R) { return L > R; });
    double Rest = 0.0;
    for (int32 K = 0; K < FMath::Min(Problem.Count, Gains.Num()); ++K)
    {
        Rest += Gains[K];
    }
    Out.Bound = Out.Value + Rest;
    Out.Certified = Out.Bound > 0.0 ? Out.Value / Out.Bound : 1.0;
    Out.Covered.Reset();
    for (const double U : State.Uncovered)
    {
        Out.Covered.Add(1.0 - U);
    }
}
} // namespace

double Value(const FProblem& Problem, const TArray<int32>& Set, const TMap<int32, double>& Grades)
{
    FState State(Problem);
    double Out = 0.0;
    for (const int32 View : Set)
    {
        Out += Gain(Problem, State, View, KnownGrade(Grades, View));
        State.Add(Problem, View);
    }
    return Out;
}

FSelection Select(const FProblem& Problem)
{
    FSelection Out;
    FState State(Problem);
    TMap<int32, double> Grades;
    TSet<int32> Chosen;
    struct FEntry
    {
        double Key;
        int32 View;
        int32 Round; // the round its key was computed in (-1: never)
    };
    TArray<FEntry> Heap;
    const auto Before = [](const FEntry& L, const FEntry& R) { return L.Key > R.Key || (L.Key == R.Key && L.View < R.View); };
    for (int32 V = 0; V < Problem.Coverage.Num(); ++V)
    {
        if (May(Problem, V))
        {
            Heap.HeapPush({TNumericLimits<double>::Max(), V, -1}, Before);
        }
    }
    for (int32 Round = 0; Round < Problem.Count && Heap.Num() > 0;)
    {
        FEntry Top;
        Heap.HeapPop(Top, Before);
        const bool bFresh = Top.Round == Round;
        const bool bGraded = !Problem.Grade || Problem.Quality <= 0.0 || Grades.Contains(Top.View);
        if (bFresh && bGraded)
        {
            // Its key is exact and no other view's upper bound is above it: the greedy pick.
            FPick Pick;
            Pick.View = Top.View;
            Pick.Gain = Top.Key;
            Pick.Grade = Grades.Contains(Top.View) ? Grades[Top.View] : -1.0;
            Out.Picks.Add(Pick);
            Out.Value += Top.Key;
            State.Add(Problem, Top.View);
            Chosen.Add(Top.View);
            ++Round;
            continue;
        }
        if (bFresh && !bGraded)
        {
            // At the top on its bound: draw it and take its real grade.
            Grades.Add(Top.View, FMath::Clamp(Problem.Grade(Top.View), 0.0, 1.0));
            ++Out.Graded;
        }
        Top.Key = Gain(Problem, State, Top.View, KnownGrade(Grades, Top.View));
        Top.Round = Round;
        ++Out.Evaluations;
        Heap.HeapPush(Top, Before);
    }
    Certify(Problem, State, Chosen, Grades, Out);
    return Out;
}

FSelection SelectPlain(const FProblem& Problem)
{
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

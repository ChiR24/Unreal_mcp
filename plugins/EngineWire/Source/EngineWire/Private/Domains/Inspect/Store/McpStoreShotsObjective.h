// Copyright (c) 2025 EngineWire Contributors
// The storefront objective's pieces the lazy greedy and the reference algorithms share (McpStoreShotsSelect.cpp, McpStoreShotsReference.cpp).
// In a named namespace, as the files of a unity build share one.
#pragma once

#include "Domains/Inspect/Store/McpStoreShots.h"

namespace McpStoreShots::Objective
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

bool May(const FProblem& Problem, int32 View);
// The marginal gain of View given State, with its frame graded Grade (1 when not drawn: an upper bound).
double Gain(const FProblem& Problem, const FState& State, int32 View, double Grade);
double KnownGrade(const TMap<int32, double>& Grades, int32 View);
// f(S) + the sum of the Count largest marginal gains with respect to S (Leskovec et al. 2007): f(OPT) is no more.
void Certify(const FProblem& Problem, const FState& State, const TSet<int32>& Chosen, const TMap<int32, double>& Grades, FSelection& Out);
} // namespace McpStoreShots::Objective

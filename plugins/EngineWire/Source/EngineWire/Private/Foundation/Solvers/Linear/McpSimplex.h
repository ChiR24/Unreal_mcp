// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// A linear program (Foundation/Solvers): maximize Objective . x subject to Rows[i] . x <= Bounds[i] and x >= 0, with
// every Bounds[i] >= 0, so the origin is feasible and one phase of the simplex method suffices. Dense tableau, Bland's
// rule for entering and leaving (no cycling on the degenerate rows that b = 0 gives). For tens to a few hundred
// variables and rows, such as the exchanges and items of a game economy.
namespace McpSimplex
{
enum class EStatus : uint8
{
    Optimal,
    Unbounded,
    Invalid, // a row of the wrong width or a negative bound
    IterationLimit,
};

struct FProgram
{
    TArray<double> Objective;      // one coefficient per variable
    TArray<TArray<double>> Rows;   // each as wide as Objective
    TArray<double> Bounds;         // one per row, each >= 0
    int32 MaxIterations = 100000;
};

struct FSolution
{
    EStatus Status = EStatus::Invalid;
    double Value = 0.0;
    TArray<double> X;
};

FSolution Maximize(const FProgram& Program);
} // namespace McpSimplex

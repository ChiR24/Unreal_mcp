// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// Storefront shots: K viewpoints of a level chosen to show what matters in it, by maximising a monotone submodular
// objective under a cardinality constraint with the lazy greedy algorithm (Nemhauser, Wolsey and Fisher 1978: within
// 1 - 1/e of the best K; Minoux 1978 for the lazy evaluation), with the data-dependent bound of Leskovec et al. 2007
// ("Cost-effective outbreak detection in networks") certifying how near the chosen set is on this instance.
//
//   f(S) = sum_i w_i (1 - prod_{v in S} (1 - q_iv)) / sum_i w_i     probabilistic coverage of the subjects
//        + Diversity * (1/|C|) sum_{u in C} max_{v in S} sim(u, v)    facility location over the candidate views
//        + Quality * sum_{v in S} g_v / K                             a modular score of each frame as drawn
//
// q_iv is how well view v shows subject i (in frame, unoccluded, at a readable size); sim is how alike two views are
// (direction and place); g_v is the frame's exposure and contrast, drawn only for a view the lazy queue brings to its
// top (g_v <= 1 is the bound held for the views never drawn, so the laziness stays exact).
namespace McpStoreShots
{
struct FProblem
{
    TArray<double> Weights;              // w_i, one per subject
    TArray<TArray<double>> Coverage;     // q[v][i] in [0, 1]
    TArray<TArray<double>> Similarity;   // sim[v][u] in [0, 1], sim[v][v] = 1; empty for no diversity term
    double Diversity = 0.25;
    double Quality = 0.15;
    int32 Count = 5;
    TFunction<double(int32 View)> Grade; // g_v in [0, 1], asked at most once a view; empty for no quality term
    TArray<bool> Allowed;                // a view that may not be picked (empty: all may)
};

struct FPick
{
    int32 View = INDEX_NONE;
    double Gain = 0.0;  // its marginal gain when picked
    double Grade = -1.0;
};

struct FSelection
{
    TArray<FPick> Picks;
    double Value = 0.0;      // f(S)
    double Bound = 0.0;      // f(S) + the sum of the K largest marginal gains with respect to S: at least f(OPT)
    double Certified = 0.0;  // Value / Bound, at least 1 - 1/e
    int32 Evaluations = 0;   // marginal gains computed
    int32 Graded = 0;        // frames drawn for g_v
    TArray<double> Covered;  // 1 - prod (1 - q_iv) per subject
};

/** f(S) for the views Set (each graded view's grade from Grades, 1 where not known). */
double Value(const FProblem& Problem, const TArray<int32>& Set, const TMap<int32, double>& Grades);

/** Lazy greedy maximisation of f under |S| <= Count. */
FSelection Select(const FProblem& Problem);

/** The plain greedy and the exhaustive best, for the unit test. */
FSelection SelectPlain(const FProblem& Problem);
double Optimum(const FProblem& Problem, TArray<int32>& OutSet);

bool HandleCompile(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                   TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAudit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                 TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpStoreShots

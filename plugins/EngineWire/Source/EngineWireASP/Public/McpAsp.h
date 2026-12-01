// Copyright (c) 2025 EngineWire Contributors
//
// Answer set programs solved by clingo (ThirdParty/clingo): a program text in, its answer sets (or the proof that
// there is none, and which assumed rules conflict) out. The playable generator and the rule audits are written as
// programs over facts; nothing of clingo itself leaves this module.

#pragma once

#include "CoreMinimal.h"

namespace McpAsp
{
/** One shown atom of an answer set: name(args), each argument as clingo writes it (a number, "a string", f(x)). */
struct FAtom
{
    FString Name;
    TArray<FString> Args;
    FString Text;
};

enum class EOutcome : uint8
{
    Sat,     // answer sets found (Models)
    Unsat,   // none exists, proved: Core names assumptions that cannot all hold
    Timeout, // the solve ran out of BudgetSeconds before an answer: nothing is proved
    Error    // the program did not parse or ground (Error)
};

struct FRequest
{
    FString Program;
    TArray<TPair<FString, FString>> Constants; // #const overrides: name, value
    TArray<FString> Options;                   // clingo command-line options, such as --seed=7 or --rand-freq=0.2
    int32 MaxModels = 1;                       // 0 for every answer set; under #minimize, the optimal ones counted
    double BudgetSeconds = 10.0;               // for the search; grounding is not interrupted
    TArray<FString> Assume;                    // ground atoms that must hold, such as rule(goal_far)
    TArray<FString> AssumeNot;                 // ground atoms that must not hold
};

struct FResult
{
    EOutcome Outcome = EOutcome::Error;
    TArray<TArray<FAtom>> Models;
    TArray<FString> Core; // on Unsat: the Assume atoms of the conflict clingo found (not always the smallest)
    FString Error;
    TArray<FString> Warnings;
    double GroundSeconds = 0.0;
    double SolveSeconds = 0.0;
    /** True when BudgetSeconds ran out before the search finished: under #minimize the last model is then the best
     *  found, not a proven optimum. */
    bool bTimedOut = false;
    /** Under #minimize or #maximize: the last model is proven optimal (the search was exhausted after it, or clasp proved
     *  it while enumerating optimal models). Models holds each better model clasp found on the way, the best last.
     *  False without an optimisation statement. */
    bool bOptimal = false;
};

ENGINEWIREASP_API FResult Solve(const FRequest& Request);

/** Text as an ASP string constant: quoted, with backslash, quote and newline escaped. */
ENGINEWIREASP_API FString Quote(const FString& Text);

/** An argument as FAtom::Args holds it, a string constant unquoted ("a\"b" is a"b); anything else as it is. */
ENGINEWIREASP_API FString Unquote(const FString& Argument);
} // namespace McpAsp

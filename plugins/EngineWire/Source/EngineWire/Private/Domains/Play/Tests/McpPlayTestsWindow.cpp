// Copyright (c) 2025 EngineWire Contributors
//
// Play tests (McpPlayTests.h): each row judged at each sample with the game time as the clock t, and the time windows
// of McpPratt.h. An assertion with no window holds at every sample; during A..B: at every sample from A to B; at T: at
// the first sample from T; eventually A..B: at some sample from A to B (failed, with what the last sample found, once B
// passes without one). A model's trajectory is stated this way: what its state is at each time it is known.

#include "Domains/Play/Tests/McpPlayTests.h"

#include "Domains/Debug/Contracts/McpContracts.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"

namespace McpPlayTests
{
namespace
{
// The window at the top of an assertion (under inPlay), else null.
const McpPratt::FNode* WindowOf(const TSharedPtr<McpPratt::FNode>& Root)
{
    const McpPratt::FNode* Top = Root.Get();
    while (Top && Top->Op == TEXT("inPlay") && Top->Args.Num() > 0)
    {
        Top = Top->Args[0].Get();
    }
    return Top && (Top->Op == TEXT("at") || Top->Op == TEXT("during") || Top->Op == TEXT("eventually")) ? Top : nullptr;
}

void Fail(FRow& Row, const FString& Actual, double At, const TSharedPtr<FJsonObject>& NextCall)
{
    Row.Verdict = TEXT("failed");
    Row.Actual = Actual;
    Row.FailedAtSeconds = McpRoundTo(At, 100.0);
    Row.NextCall = NextCall;
}
} // namespace

void OpenRows(const FSpec& Spec, FResult& Result, TArray<TSharedPtr<McpPratt::FNode>>& OutRoots)
{
    OutRoots.Reset();
    TArray<FString> Texts = Spec.Expect;
    Texts.Append(Spec.Invariants);
    for (const FString& Text : Texts)
    {
        TSharedPtr<McpPratt::FNode> Root;
        FString Why;
        FRow& Row = Result.Rows.AddDefaulted_GetRef();
        Row.Assertion = Text;
        if (!McpPratt::Parse(Text, Root, Why))
        {
            Row.Actual = Why;
        }
        OutRoots.Add(Root);
    }
}

void SampleRows(FResult& Result, const TArray<TSharedPtr<McpPratt::FNode>>& Roots, UWorld* World, double Now, double Warmup)
{
    const McpContracts::FPlayClock Clock(Now);
    for (int32 Index = 0; Index < Result.Rows.Num(); ++Index)
    {
        FRow& Row = Result.Rows[Index];
        if (Row.Verdict == TEXT("failed") || Row.bSettled)
        {
            continue; // the first failure is the one reported; a settled window is judged no more
        }
        const McpPratt::FNode* Window = WindowOf(Roots[Index]);
        const FString Kind = Window ? Window->Op : FString();
        if (!Window && Now + 1e-6 < Warmup)
        {
            continue; // a row with no window holds once the game has settled; a window states its own times
        }
        const McpContracts::FVerdict Verdict = McpContracts::Judge(Roots[Index], World, nullptr);
        if (Verdict.Verdict == McpContracts::NotInWindow)
        {
            const double To = Window ? Window->Args[1]->Number : 0.0;
            if (Kind == TEXT("eventually") && Now > To + 1e-6)
            {
                Fail(Row, FString::Printf(TEXT("it never held from %g s to %g s; the last sample found %s"), Window->Args[0]->Number, To,
                                          Row.Actual.IsEmpty() ? TEXT("nothing") : *Row.Actual), To, Row.NextCall);
            }
            continue;
        }
        ++Row.Samples;
        if (Kind == TEXT("eventually"))
        {
            // Held once is enough; until then each sample's finding is kept for the failure.
            Row.Verdict = Verdict.Verdict == TEXT("ok") ? TEXT("ok") : Row.Verdict;
            Row.bSettled = Verdict.Verdict == TEXT("ok");
            Row.Actual = Verdict.Actual;
            Row.NextCall = Verdict.NextCall;
            continue;
        }
        if (Verdict.Verdict == TEXT("failed"))
        {
            Fail(Row, Verdict.Actual, Now, Verdict.NextCall);
        }
        else if (Verdict.Verdict == TEXT("unknown"))
        {
            Row.Verdict = TEXT("unknown");
            Row.Actual = Verdict.Actual;
        }
        else if (Row.Samples == 1 || Row.Verdict == TEXT("ok"))
        {
            // ok only while every sample so far was ok: one unknown sample leaves it unknown.
            Row.Verdict = TEXT("ok");
            Row.Actual = Verdict.Actual;
        }
        Row.bSettled = Kind == TEXT("at");
    }
}

void CloseRows(FResult& Result, const TArray<TSharedPtr<McpPratt::FNode>>& Roots)
{
    for (int32 Index = 0; Index < Result.Rows.Num(); ++Index)
    {
        FRow& Row = Result.Rows[Index];
        const McpPratt::FNode* Window = WindowOf(Roots[Index]);
        if (Row.Verdict == TEXT("failed") || !Roots[Index].IsValid())
        {
            continue;
        }
        if (Row.Samples == 0)
        {
            Row.Verdict = TEXT("unknown");
            Row.Actual = Window ? FString::Printf(TEXT("no sample fell in its window from %g s (the run held to %.2f s)"), Window->Args[0]->Number, Result.GameSeconds)
                                : TEXT("it was never sampled");
        }
        else if (Window && Window->Op == TEXT("eventually") && !Row.bSettled)
        {
            Fail(Row, FString::Printf(TEXT("it never held from %g s to %g s; the last sample found %s"), Window->Args[0]->Number, Window->Args[1]->Number,
                                      *Row.Actual), Window->Args[1]->Number, Row.NextCall);
        }
    }
}

bool WindowSpan(const TArray<TSharedPtr<McpPratt::FNode>>& Roots, double& OutFirst, double& OutLast)
{
    bool bAny = false;
    OutFirst = TNumericLimits<double>::Max();
    OutLast = 0.0;
    // Every window in an assertion, at any depth (a window under and or not is judged where it is open).
    TArray<const McpPratt::FNode*> Stack;
    for (const TSharedPtr<McpPratt::FNode>& Root : Roots)
    {
        Stack.Add(Root.Get());
    }
    while (Stack.Num() > 0)
    {
        const McpPratt::FNode* Node = Stack.Pop();
        if (!Node)
        {
            continue;
        }
        if (Node->Op == TEXT("at") || Node->Op == TEXT("during") || Node->Op == TEXT("eventually"))
        {
            bAny = true;
            OutFirst = FMath::Min(OutFirst, Node->Args[0]->Number);
            OutLast = FMath::Max(OutLast, Node->Args[1]->Number);
        }
        for (const TSharedPtr<McpPratt::FNode>& Arg : Node->Args)
        {
            Stack.Add(Arg.Get());
        }
    }
    return bAny;
}
} // namespace McpPlayTests

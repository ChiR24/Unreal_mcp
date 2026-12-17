// Copyright (c) 2025 EngineWire Contributors
//
// logged "text" in assertions: how many times a log line holding the text was logged (FMcpLogHistory), over the call an
// expectation belongs to (from its dispatch) or, in the running game, over the Play session (from before its actors
// began play, so what BeginPlay prints is in it). Bare it holds when the text was logged at least once; a comparison
// reads the count (logged "TOTAL=179" == 1: printed exactly once, not once a frame).

#include "Domains/Debug/Contracts/McpContractsVerdict.h"

#include "Domains/Log/McpLogHistory.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Domains/Play/McpPlaySession.h"
#include "Engine/World.h"

namespace McpContracts
{
namespace
{
double GWindow = -1.0; // the call being judged: the log clock at its dispatch (FLogWindow)
}

FLogWindow::FLogWindow(double Since)
    : Previous(GWindow)
{
    GWindow = Since;
}

FLogWindow::~FLogWindow()
{
    GWindow = Previous;
}

FVerdict JudgeLogged(const McpPratt::FNode& Node, UWorld* World)
{
    const McpPratt::FNode& Logged = Node.Op == TEXT("logged") ? Node : *Node.Args[0];
    const bool bGame = World && World->IsGameWorld();
    const double Since = bGame ? McpPlaySession::PlayLogSince() : GWindow;
    // The running game's lines are logged by no request, and a caller held to paths reads only its own (McpLogReaders):
    // a count of none would be no answer.
    if (bGame && McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return Unknown(TEXT("the running game's log is the whole editor's, and a caller held to paths reads only the lines "
                            "its own requests logged"));
    }
    if (Since < 0.0)
    {
        return Unknown(bGame ? TEXT("the running game began before this editor watched for Play sessions")
                             : TEXT("logged reads the log of a call (its options.expect) or of the running game"));
    }
    const FString What = Text(*Logged.Args[0]);
    bool bEvicted = false;
    const int32 Count = FMcpLogHistory::Get().CountSince(Since, What, bEvicted);
    const FString Actual = FString::Printf(TEXT("'%s' was logged %d time(s) %s%s"), *What, Count,
                                           bGame ? TEXT("since Play began") : TEXT("during the call"),
                                           bEvicted ? TEXT(" (the oldest lines of that time are no longer kept)") : TEXT(""));
    if (Node.Op == TEXT("logged"))
    {
        return Count > 0 || !bEvicted ? Decide(Count > 0, Actual) : Unknown(Actual);
    }
    // The count against terms: logged "Hit" == Target.Hits, logged "Tick" in t * 10 - 1 .. t * 10 + 1.
    TArray<double> Bounds;
    TArray<FString> Shown;
    for (int32 Index = 1; Index < Node.Args.Num(); ++Index)
    {
        FValue Value;
        FVerdict Failed;
        if (!EvalTerm(*Node.Args[Index], false, Value, Shown, Failed))
        {
            return Failed;
        }
        if (!Value.bNumber)
        {
            return Unknown(Actual + TEXT(": a count compares with a number"));
        }
        Bounds.Add(Value.Number);
    }
    const FString Read = Shown.Num() > 0 ? FString::Printf(TEXT("%s (%s)"), *Actual, *FString::Join(Shown, TEXT("; "))) : Actual;
    return Decide(Node.Op == TEXT("in") ? Count >= Bounds[0] && Count <= Bounds[1] : CompareNumbers(Node.Op, Count, Bounds[0]), Read);
}
} // namespace McpContracts

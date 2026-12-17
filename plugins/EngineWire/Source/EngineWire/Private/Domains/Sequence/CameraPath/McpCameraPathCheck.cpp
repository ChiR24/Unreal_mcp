// Copyright (c) 2025 EngineWire Contributors
//
// The camera path's safety check (McpCameraPath.h) on the explicit-state model checker (McpModelCheck). A
// state's location is its frame and its first bits hold the drift plus Drift; the last frame is where a play may stop.
// The one goal is an unsafe state, so the goal's witness is the shortest play into one. Each (frame, drift) is judged
// once, however many plays reach it.
#include "Domains/Sequence/CameraPath/McpCameraPath.h"

#include "Foundation/Solvers/ModelCheck/McpModelCheck.h"

namespace McpCameraPath
{
namespace
{
constexpr int32 DriftBits = 8; // drift + Drift in [0, 255]
constexpr int32 UnsafeBit = 200;

int32 DriftOf(const McpModelCheck::FState& State, int32 Drift)
{
    int32 Value = 0;
    for (int32 Bit = 0; Bit < DriftBits; ++Bit)
    {
        Value |= State.Has(Bit) ? (1 << Bit) : 0;
    }
    return Value - Drift;
}

McpModelCheck::FState StateOf(int32 Frame, int32 DriftNow, int32 Drift, bool bUnsafe)
{
    McpModelCheck::FState State;
    State.Loc = Frame;
    const int32 Value = DriftNow + Drift;
    for (int32 Bit = 0; Bit < DriftBits; ++Bit)
    {
        State.Set(Bit, (Value >> Bit) & 1);
    }
    State.Set(UnsafeBit, bUnsafe);
    return State;
}
} // namespace

FCheck Check(const FCheckModel& Model)
{
    FCheck Out;
    if (Model.Frames <= 0 || !Model.Judge || Model.Drift < 0 || Model.Drift > 100)
    {
        Out.Error = TEXT("the path has no frames to check, or a drift outside 0-100 frames");
        return Out;
    }
    TMap<FIntPoint, FVerdict> Judged;
    const auto VerdictAt = [&](int32 Frame, int32 DriftNow) -> const FVerdict& {
        if (const FVerdict* Known = Judged.Find(FIntPoint(Frame, DriftNow)))
        {
            return *Known;
        }
        return Judged.Add(FIntPoint(Frame, DriftNow), Model.Judge(Frame, DriftNow));
    };
    McpModelCheck::FModel Checked;
    Checked.Initial = StateOf(0, 0, Model.Drift, !VerdictAt(0, 0).bSafe);
    Checked.Successors = [&](const McpModelCheck::FState& State, TArray<McpModelCheck::FMove>& Moves) {
        if (State.Has(UnsafeBit) || State.Loc + 1 >= Model.Frames)
        {
            return; // an unsafe state ends the play: it is the counterexample
        }
        const int32 Now = DriftOf(State, Model.Drift);
        const int32 Step = Model.Steps.IsValidIndex(State.Loc) ? FMath::Max(1, Model.Steps[State.Loc]) : 1; // frames played to the next
        for (int32 Next = FMath::Max(-Model.Drift, Now - Step); Next <= FMath::Min(Model.Drift, Now + Step); ++Next)
        {
            Moves.Add({Next - Now + Step, StateOf(State.Loc + 1, Next, Model.Drift, !VerdictAt(State.Loc + 1, Next).bSafe)});
        }
    };
    Checked.IsTerminal = [&](const McpModelCheck::FState& State) { return State.Has(UnsafeBit) || State.Loc + 1 >= Model.Frames; };
    Checked.Goals.Add([](const McpModelCheck::FState& State) { return State.Has(UnsafeBit); });
    Checked.MaxStates = Model.MaxStates;
    const McpModelCheck::FResult Result = McpModelCheck::Check(Checked);
    Out.Error = Result.Error;
    Out.bExhausted = Result.bExhausted;
    Out.States = Result.States;
    Out.Judged = Judged.Num();
    if (!Result.Error.IsEmpty() || Result.Goals.Num() == 0)
    {
        Out.bSafe = false;
        Out.Error = Out.Error.IsEmpty() ? FString(TEXT("the model checker gave no verdict")) : Out.Error;
        return Out;
    }
    // A search stopped at its limit with no witness has not reached the last frames: no proof of safety.
    const McpModelCheck::FGoalResult& Unsafe = Result.Goals[0];
    Out.bSafe = !Unsafe.bReachable && Result.bExhausted;
    if (Unsafe.bReachable)
    {
        for (const McpModelCheck::FState& State : Unsafe.Witness.States)
        {
            Out.Trace.Add({State.Loc, DriftOf(State, Model.Drift)});
        }
        const FTraceStep& Last = Out.Trace.Last();
        Out.Failure = VerdictAt(Last.Frame, Last.Drift);
    }
    return Out;
}
} // namespace McpCameraPath

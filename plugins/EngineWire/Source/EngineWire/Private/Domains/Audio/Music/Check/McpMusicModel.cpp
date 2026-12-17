// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"

namespace McpMusicCheck
{
FChecked ModelCheck(const FWritten& Written, const McpMusicScore::FScore& Score, int32 BlockFrames)
{
    FChecked Out;
    const int32 S = Score.States.Num(), K = Written.Stems.Num();
    CheckWiring(Written, Score, Out);

    // The transition system: every configuration of latched rows and pending request, explored breadth first from
    // the start by requests and ticks.
    {
        auto Value = [&](int32 I, int32 Row) { return Written.Stems[I].Gains.IsValidIndex(Row) ? Written.Stems[I].Gains[Row] : 0.0; };
        auto Wanted = [&](int32 State, int32 I) { return Score.States.IsValidIndex(State) && Score.States[State].Gains.IsValidIndex(I) ? Score.States[State].Gains[I] : 0.0; };
        struct FConfig
        {
            TArray<int32> Rows; // each stem's latched row (INDEX_NONE: the Array Get's default-constructed 0)
            int32 Request = 0;
            int32 Parent = INDEX_NONE;
            FString Event;
        };
        auto KeyOf = [&](const FConfig& C)
        {
            FString Key = FString::FromInt(C.Request);
            for (const int32 R : C.Rows)
            {
                Key += TEXT(",") + FString::FromInt(R);
            }
            return Key;
        };
        auto Matches = [&](const FConfig& C, int32 State, int32* OutStem)
        {
            for (int32 I = 0; I < K; ++I)
            {
                if (FMath::Abs(Value(I, C.Rows[I]) - Wanted(State, I)) > GainTolerance)
                {
                    if (OutStem)
                    {
                        *OutStem = I;
                    }
                    return false;
                }
            }
            return true;
        };
        auto Tick = [&](const FConfig& C)
        {
            FConfig N = C;
            for (int32 I = 0; I < K; ++I)
            {
                const FWrittenStem& Stem = Written.Stems[I];
                const int32 Index = Stem.bIndexFromState ? C.Request : Stem.IndexDefault;
                if (Stem.bLatchOnClock && Stem.Gains.IsValidIndex(Index))
                {
                    N.Rows[I] = Index;
                }
            }
            return N;
        };
        auto Trace = [&](const TArray<FConfig>& All, int32 At)
        {
            TArray<FString> Steps;
            for (int32 C = At; C != INDEX_NONE && !All[C].Event.IsEmpty(); C = All[C].Parent)
            {
                Steps.Insert(All[C].Event, 0);
            }
            return Steps.Num() ? FString::Join(Steps, TEXT(", ")) : FString(TEXT("at the start"));
        };
        TArray<FConfig> All;
        TMap<FString, int32> Seen;
        FConfig Start;
        Start.Request = Written.StateDefault;
        for (int32 I = 0; I < K; ++I)
        {
            const FWrittenStem& Stem = Written.Stems[I];
            const int32 Index = Stem.bIndexFromState ? Written.StateDefault : Stem.IndexDefault;
            Start.Rows.Add(Stem.Gains.IsValidIndex(Index) ? Index : INDEX_NONE);
        }
        All.Add(Start);
        Seen.Add(KeyOf(Start), 0);
        // mcp-cap: bound configurations (a score has at most 64 states, so the compiler's graph, every stem latching the
        // requested row, has at most 64 x 65; an edited graph past this is reported not proven by both rules)
        constexpr int32 Limit = 200000;
        for (int32 Head = 0; Head < All.Num() && All.Num() < Limit; ++Head)
        {
            for (int32 R = 0; R <= S; ++R)
            {
                FConfig N;
                if (R < S)
                {
                    if (R == All[Head].Request)
                    {
                        continue;
                    }
                    N = All[Head];
                    N.Request = R;
                    N.Event = FString::Printf(TEXT("request %s"), *StateName(Score, R));
                }
                else
                {
                    N = Tick(All[Head]);
                    N.Event = TEXT("tick");
                }
                N.Parent = Head;
                const FString Key = KeyOf(N);
                if (!Seen.Contains(Key))
                {
                    Seen.Add(Key, All.Num());
                    All.Add(MoveTemp(N));
                }
            }
        }
        Out.Configurations = All.Num();
        const bool bComplete = All.Num() < Limit;

        TArray<FString> Missing;
        int32 InitialStem = INDEX_NONE;
        const bool bInitial = Matches(All[0], Score.Initial, &InitialStem);
        for (int32 State = 0; State < S; ++State)
        {
            bool bFound = false;
            for (const FConfig& C : All)
            {
                if (Matches(C, State, nullptr))
                {
                    bFound = true;
                    break;
                }
            }
            if (!bFound)
            {
                Missing.Add(StateName(Score, State));
            }
        }
        FString ReachDetail;
        if (!bInitial)
        {
            ReachDetail = FString::Printf(TEXT("it starts as no state: %s at %.3f where %s has %.3f"), *StemName(Score, InitialStem), Value(InitialStem, All[0].Rows[InitialStem]),
                                          *StateName(Score, Score.Initial), Wanted(Score.Initial, InitialStem));
        }
        if (!bComplete)
        {
            // A state not yet met may lie past the search, so an unfinished search proves neither way.
            ReachDetail += (ReachDetail.IsEmpty() ? TEXT("") : TEXT("; ")) + FString::Printf(TEXT("the configurations outgrew the search (%d explored); not proven"), All.Num());
        }
        else if (Missing.Num())
        {
            ReachDetail += (ReachDetail.IsEmpty() ? TEXT("") : TEXT("; ")) + FString::Printf(TEXT("no sequence of requests and ticks reaches %s"), *FString::Join(Missing, TEXT(", ")));
        }
        Out.Add(TEXT("reach"), bComplete && bInitial && Missing.Num() == 0,
                ReachDetail.IsEmpty() ? FString::Printf(TEXT("starts as %s; all %d states reachable (%d configurations explored)"), *StateName(Score, Score.Initial), S, All.Num()) : ReachDetail);

        int32 BadConfig = INDEX_NONE, BadRequest = 0, BadStem = 0;
        for (int32 C = 0; C < All.Num() && BadConfig == INDEX_NONE; ++C)
        {
            for (int32 R = 0; R < S; ++R)
            {
                FConfig Asked = All[C];
                Asked.Request = R;
                int32 Stem = 0;
                if (!Matches(Tick(Asked), R, &Stem))
                {
                    BadConfig = C;
                    BadRequest = R;
                    BadStem = Stem;
                    break;
                }
            }
        }
        if (BadConfig == INDEX_NONE)
        {
            Out.Add(TEXT("response"), bComplete, bComplete ? FString::Printf(TEXT("from every one of the %d reachable configurations, every request is the whole mix of its state at the next tick"), All.Num())
                                                           : FString::Printf(TEXT("the configurations outgrew the search (%d explored); not proven"), All.Num()));
        }
        else
        {
            FConfig Asked = All[BadConfig];
            Asked.Request = BadRequest;
            const FConfig After = Tick(Asked);
            Out.Add(TEXT("response"), false, FString::Printf(TEXT("counterexample: %s, request %s, tick: %s is at %.3f, %s wants %.3f"), *Trace(All, BadConfig), *StateName(Score, BadRequest),
                                                             *StemName(Score, BadStem), Value(BadStem, After.Rows[BadStem]), *StateName(Score, BadRequest), Wanted(BadRequest, BadStem)));
        }
    }

    CheckTiming(Written, Score, BlockFrames, Out);
    return Out;
}

bool SameGraph(const FWritten& A, const FWritten& B)
{
    const auto SameStem = [](const FWrittenStem& X, const FWrittenStem& Y)
    {
        return X.WavePath == Y.WavePath && X.bPlayOnPlay == Y.bPlayOnPlay && X.bLoop == Y.bLoop && X.bMaintainSync == Y.bMaintainSync && X.StartTimeS == Y.StartTimeS &&
               X.LoopStartS == Y.LoopStartS && X.LoopDurationS == Y.LoopDurationS && X.PitchShift == Y.PitchShift && X.Gains == Y.Gains && X.bIndexFromState == Y.bIndexFromState &&
               X.IndexDefault == Y.IndexDefault && X.bLatchOnClock == Y.bLatchOnClock && X.FadeS == Y.FadeS && X.bLeft == Y.bLeft && X.bRight == Y.bRight;
    };
    if (A.bStereo != B.bStereo || A.bOneShot != B.bOneShot || A.bHasState != B.bHasState || A.StateDefault != B.StateDefault || A.bClockOnPlay != B.bClockOnPlay ||
        A.Clocks != B.Clocks || A.PeriodS != B.PeriodS || A.Notes != B.Notes || A.Stems.Num() != B.Stems.Num())
    {
        return false;
    }
    for (int32 I = 0; I < A.Stems.Num(); ++I)
    {
        if (!SameStem(A.Stems[I], B.Stems[I]))
        {
            return false;
        }
    }
    return true;
}
} // namespace McpMusicCheck

// Copyright (c) 2025 EngineWire Contributors
//
// The plain-data half of the triage (McpTriage.h): frame statistics, exclusive timer time, and crash blocks read from log lines.
// What is judged of them is rule set triage's (McpTriageJudge.cpp).

#include "Domains/Insights/Triage/McpTriage.h"

#include "Misc/Paths.h"

namespace McpTriage
{
void JudgeHitches(const TArray<double>& FrameMs, double HitchMs, FFrameStats& Out, FString* OutError);

namespace
{
double Rank(const TArray<double>& Sorted, double Percent)
{
    const int32 At = FMath::Clamp(int32(FMath::CeilToDouble(Percent / 100.0 * Sorted.Num())), 1, Sorted.Num());
    return Sorted[At - 1];
}

// A log line without its "[time][frame]Category: Verbosity: " head; OutTime gets the time.
FString Body(const FString& Line, FString* OutTime = nullptr)
{
    FString Rest = Line;
    if (Rest.StartsWith(TEXT("[")))
    {
        const int32 Close = Rest.Find(TEXT("]"));
        if (OutTime && Close > 1)
        {
            *OutTime = Rest.Mid(1, Close - 1);
        }
        Rest = Rest.Mid(Close + 1);
        Rest = Rest.StartsWith(TEXT("[")) ? Rest.Mid(Rest.Find(TEXT("]")) + 1) : Rest;
    }
    const int32 Colon = Rest.StartsWith(TEXT("Log")) ? Rest.Find(TEXT(": ")) : INDEX_NONE;
    Rest = Colon != INDEX_NONE ? Rest.Mid(Colon + 2) : Rest;
    for (const TCHAR* Verbosity : {TEXT("Fatal: "), TEXT("Error: "), TEXT("Warning: "), TEXT("Display: "), TEXT("Log: ")})
    {
        Rest.RemoveFromStart(Verbosity);
    }
    return Rest.TrimStartAndEnd();
}

} // namespace

FFrameStats FrameStats(const TArray<double>& FrameMs, double HitchMs, FString* OutError)
{
    FFrameStats Out;
    Out.Count = FrameMs.Num();
    if (FrameMs.Num() == 0)
    {
        return Out;
    }
    TArray<double> Sorted = FrameMs;
    Sorted.Sort();
    double Sum = 0.0;
    for (const double Ms : FrameMs)
    {
        Sum += Ms;
    }
    Out.MeanMs = Sum / FrameMs.Num();
    Out.P50Ms = Rank(Sorted, 50.0);
    Out.P95Ms = Rank(Sorted, 95.0);
    Out.P99Ms = Rank(Sorted, 99.0);
    Out.MaxMs = Sorted.Last();
    JudgeHitches(FrameMs, HitchMs, Out, OutError); // McpTriageJudge.cpp
    return Out;
}

TMap<uint32, FTimerTime> TimerTimes(const TArray<FSpan>& Spans)
{
    TMap<uint32, FTimerTime> Out;
    struct FOpen
    {
        const FSpan* Span;
        double Children;
    };
    TArray<FOpen> Stack;
    const auto Close = [&]()
    {
        const FOpen Open = Stack.Pop();
        const double Length = Open.Span->End - Open.Span->Start;
        FTimerTime& Time = Out.FindOrAdd(Open.Span->Timer);
        Time.Exclusive += FMath::Max(Length - Open.Children, 0.0);
        const bool bNested = Stack.ContainsByPredicate([&Open](const FOpen& Outer) { return Outer.Span->Timer == Open.Span->Timer; });
        Time.Inclusive += bNested ? 0.0 : Length;
        if (Stack.Num() > 0)
        {
            Stack.Last().Children += Length;
        }
    };
    for (const FSpan& Span : Spans)
    {
        while (Stack.Num() > 0 && Stack.Last().Span->Depth >= Span.Depth)
        {
            Close();
        }
        ++Out.FindOrAdd(Span.Timer).Count;
        Stack.Add({&Span, 0.0});
    }
    while (Stack.Num() > 0)
    {
        Close();
    }
    return Out;
}

bool ParseFrame(const FString& Line, FFrame& Out)
{
    // "[Callstack] 0x... module!function" in a logged ensure; a fatal error's callstack is written bare, one
    // "0x... module!function" line each, with no log head.
    const int32 Tag = Line.Find(TEXT("[Callstack]"));
    FString Rest = Tag != INDEX_NONE ? Line.Mid(Tag + 11).TrimStartAndEnd() : Line.TrimStartAndEnd();
    int32 Space = INDEX_NONE;
    if (Tag == INDEX_NONE && !(Rest.StartsWith(TEXT("0x")) && Rest.FindChar(TEXT(' '), Space) && Rest.Mid(Space).Contains(TEXT("!"))))
    {
        return false;
    }
    if (Rest.StartsWith(TEXT("0x")))
    {
        Rest = Rest.FindChar(TEXT(' '), Space) ? Rest.Mid(Space + 1).TrimStart() : FString();
    }
    // An address with a source location ends "[File:Line]"; the file may hold a drive letter's colon.
    if (Rest.EndsWith(TEXT("]")))
    {
        const int32 Open = Rest.Find(TEXT(" ["), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
        const FString Where = Open != INDEX_NONE ? Rest.Mid(Open + 2, Rest.Len() - Open - 3) : FString();
        const int32 Colon = Where.Find(TEXT(":"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
        if (Colon > 0 && Where.Mid(Colon + 1).IsNumeric())
        {
            Out.File = Where.Left(Colon);
            Out.Line = FCString::Atoi(*Where.Mid(Colon + 1));
            Rest = Rest.Left(Open);
        }
    }
    FString Function;
    if (Rest.Split(TEXT("!"), &Out.Module, &Function))
    {
        Out.Function = Function.TrimStartAndEnd();
    }
    else
    {
        Out.Module = Rest;
    }
    return true;
}

TArray<FCrash> ParseLog(const TArray<FString>& Lines, const FString& Source)
{
    TArray<FCrash> Out;
    FString LastTime; // a message logged over several lines carries its time on the first only
    for (int32 Index = 0; Index < Lines.Num(); ++Index)
    {
        FString Time;
        const FString Text = Body(Lines[Index], &Time);
        LastTime = Time.IsEmpty() ? LastTime : Time;
        const bool bCritical = Text.Contains(TEXT("=== Critical error: ==="));
        const bool bEnsure = Text.StartsWith(TEXT("Ensure condition failed:"));
        if (!bCritical && !bEnsure)
        {
            continue;
        }
        FCrash& Crash = Out.AddDefaulted_GetRef();
        Crash.Kind = bEnsure ? TEXT("ensure") : TEXT("crash");
        Crash.Source = Source;
        Crash.Time = LastTime;
        Crash.Message = bEnsure ? Text : FString();
        int32 Gap = 0; // lines read since the last useful one
        for (++Index; Index < Lines.Num() && Gap < 6; ++Index)
        {
            FFrame Frame;
            FString NextTime;
            const FString Next = Body(Lines[Index], &NextTime);
            LastTime = NextTime.IsEmpty() ? LastTime : NextTime;
            if (ParseFrame(Lines[Index], Frame))
            {
                Crash.Frames.Add(Frame);
                Gap = 0;
            }
            else if (Crash.Frames.Num() > 0 || Next.Contains(TEXT("=== Critical error: ===")) || Next.StartsWith(TEXT("Ensure condition failed:")))
            {
                break;
            }
            else if (!bEnsure && Crash.Message.IsEmpty() && !Next.IsEmpty())
            {
                Crash.Message = Next;
                Crash.Kind = Next.StartsWith(TEXT("Assertion failed")) ? TEXT("assert") : Crash.Kind;
            }
            else
            {
                ++Gap;
            }
        }
        --Index;
    }
    return Out;
}

} // namespace McpTriage

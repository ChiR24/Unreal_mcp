// Copyright (c) 2025 EngineWire Contributors
//
// The triage judgments (McpTriage.h) by rule set triage (Resources/Rules/triage.dl): which frames are hitches, which
// callstack frames are the assert and crash machinery, each crash's signature, the occurrences a crash folder repeats,
// and the groups.

#include "Domains/Insights/Triage/McpTriage.h"

#include "Foundation/Datalog/McpRuleSets.h"
#include "Misc/Paths.h"

namespace McpTriage
{
namespace
{
// A frame's function as a signature names it: without the offset a build moves ("(+0x1c8)"), and "?" for a frame with
// no symbols, whose module still says where it was.
FString SignatureName(const FString& Function)
{
    if (Function.IsEmpty() || Function.StartsWith(TEXT("UnknownFunction")))
    {
        return TEXT("?");
    }
    const int32 Offset = Function.Find(TEXT("(+0x"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
    return Offset != INDEX_NONE && Function.EndsWith(TEXT(")")) ? Function.Left(Offset) : Function;
}

McpDatalog::FFactSet CrashFacts(const TArray<FCrash>& Crashes, int32 Depth)
{
    using McpDatalog::FValue;
    McpDatalog::FFactSet Facts;
    Facts.Add(TEXT("depth"), {FValue::Number(Depth)});
    for (int32 I = 0; I < Crashes.Num(); ++I)
    {
        const FCrash& Crash = Crashes[I];
        Facts.Add(TEXT("crash"), {FValue::Number(I), FValue::Symbol(Crash.Kind), FValue::Symbol(Crash.Time), FValue::Symbol(Crash.Message),
                                  FValue::Symbol(Crash.Message.Left(120))});
        for (int32 K = 0; K < Crash.Frames.Num(); ++K)
        {
            const FFrame& Frame = Crash.Frames[K];
            FString Module = FPaths::GetBaseFilename(Frame.Module);
            Module.RemoveFromStart(TEXT("lib"));
            Facts.Add(TEXT("frame"), {FValue::Number(I), FValue::Number(K), FValue::Symbol(Frame.Module), FValue::Symbol(Frame.Function),
                                      FValue::Symbol(Module + TEXT("!") + SignatureName(Frame.Function))});
        }
    }
    return Facts;
}
} // namespace

void JudgeHitches(const TArray<double>& FrameMs, double HitchMs, FFrameStats& Out, FString* OutError)
{
    using McpDatalog::FValue;
    McpDatalog::FFactSet Facts;
    for (int32 Index = 0; Index < FrameMs.Num(); ++Index)
    {
        Facts.Add(TEXT("frame_ms"), {FValue::Number(Index), FValue::Float(FrameMs[Index])});
    }
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("hitch_ms")), FValue::Float(HitchMs)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("p50")), FValue::Float(Out.P50Ms)});
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("triage"), Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return;
    }
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("threshold")))
    {
        Out.HitchMs = Row[0].AsReal();
    }
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("hitch")))
    {
        Out.Hitches.Add(Row[0].Int);
    }
}

FString Signature(const FCrash& Crash, int32 Depth)
{
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("triage"), CrashFacts({Crash}, Depth), Rules, Error))
    {
        return FString();
    }
    const TArray<TArray<McpDatalog::FValue>> Rows = McpRuleSets::Sorted(Rules, TEXT("signature"));
    return Rows.Num() > 0 ? Rows[0][1].Text : FString();
}

bool GroupCrashes(TArray<FCrash>& Crashes, int32 Depth, TArray<FCrashGroup>& OutGroups, FString& OutError)
{
    using McpDatalog::FValue;
    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("triage"), CrashFacts(Crashes, Depth), Rules, OutError))
    {
        return false;
    }
    // The crashes kept, renumbered as the array left holds them.
    TArray<int32> Left;
    Left.Init(INDEX_NONE, Crashes.Num());
    TArray<FCrash> Kept;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("kept")))
    {
        Left[int32(Row[0].Int)] = Kept.Num();
        Kept.Add(MoveTemp(Crashes[int32(Row[0].Int)]));
    }
    Crashes = MoveTemp(Kept);
    // Groups in the order their first crash comes, then the largest first, sorted as the audit always sorted them so
    // that ties fall the same way.
    TMap<int64, int32> ByFirst;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("group")))
    {
        ByFirst.Add(Row[0].Int, OutGroups.Num());
        OutGroups.Add({Row[1].Text, {}});
    }
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("member")))
    {
        OutGroups[ByFirst[Row[0].Int]].Crashes.Add(Left[int32(Row[1].Int)]);
    }
    OutGroups.Sort([](const FCrashGroup& L, const FCrashGroup& R) { return L.Crashes.Num() > R.Crashes.Num(); });
    return true;
}
} // namespace McpTriage

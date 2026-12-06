// Copyright (c) 2025 EngineWire Contributors
//
// analyze_trace's reading of a .utrace (McpTriage.h): TraceServices analyses the whole file, then the game frames and
// the game thread's CPU timeline are read under the session's read scope. Parameters: hitchMs (default twice the
// median frame), topTimers (default 15).

#include "Domains/Insights/Triage/McpTriage.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Modules/ModuleManager.h"
#include "TraceServices/AnalysisService.h"
#include "TraceServices/ITraceServicesModule.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Frames.h"
#include "TraceServices/Model/Threads.h"
#include "TraceServices/Model/TimingProfiler.h"

namespace McpTriage
{
namespace
{
constexpr int32 MaxHitchesListed = 20;

double Round(double Value, double Scale = 100.0)
{
    return FMath::RoundToDouble(Value * Scale) / Scale;
}

TArray<TSharedPtr<FJsonValue>> TimerRows(const TMap<uint32, FTimerTime>& Times, const TMap<uint32, FString>& Names, int32 Top, double Frames)
{
    TArray<TPair<uint32, FTimerTime>> Sorted;  // TMap::Array() is missing from UE 5.0
    Sorted.Reserve(Times.Num());
    for (const TPair<uint32, FTimerTime>& Pair : Times) Sorted.Add(Pair);
    Sorted.Sort([](const TPair<uint32, FTimerTime>& L, const TPair<uint32, FTimerTime>& R) { return L.Value.Exclusive > R.Value.Exclusive; });
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Index = 0; Index < Sorted.Num() && Index < Top; ++Index)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        const FString* Name = Names.Find(Sorted[Index].Key);
        Row->SetStringField(TEXT("timer"), Name ? *Name : FString::Printf(TEXT("timer %u"), Sorted[Index].Key));
        Row->SetNumberField(TEXT("exclusiveMs"), Round(Sorted[Index].Value.Exclusive * 1000.0));
        Row->SetNumberField(TEXT("inclusiveMs"), Round(Sorted[Index].Value.Inclusive * 1000.0));
        Row->SetNumberField(TEXT("count"), Sorted[Index].Value.Count);
        Row->SetNumberField(TEXT("exclusiveMsPerFrame"), Frames > 0.0 ? Round(Sorted[Index].Value.Exclusive * 1000.0 / Frames, 1000.0) : 0.0);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}
} // namespace

TSharedPtr<const TraceServices::IAnalysisSession> StartTraceAnalysis(const FString& Path, FString& OutError)
{
    ITraceServicesModule* Module = FModuleManager::LoadModulePtr<ITraceServicesModule>(TEXT("TraceServices"));
    TSharedPtr<TraceServices::IAnalysisService> Service = Module ? Module->GetAnalysisService() : nullptr;
    TSharedPtr<const TraceServices::IAnalysisSession> Session = Service ? Service->StartAnalysis(*Path) : nullptr;
    if (!Session)
    {
        OutError = TEXT("TraceServices could not analyse the file.");
    }
    return Session;
}

bool ReadTraceAnalysis(const TraceServices::IAnalysisSession& Session, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result,
                       FString& OutError)
{
    double HitchMs = 0.0, Top = 15.0;
    Payload->TryGetNumberField(TEXT("hitchMs"), HitchMs);
    Payload->TryGetNumberField(TEXT("topTimers"), Top);
    TraceServices::FAnalysisSessionReadScope Scope(Session);
    ReadCounters(Session, Payload, Result);
    const TraceServices::IFrameProvider& Frames = TraceServices::ReadFrameProvider(Session);
    TArray<double> FrameMs;
    TArray<TPair<double, double>> FrameTimes;
    const uint64 Count = Frames.GetFrameCount(TraceFrameType_Game);
    Frames.EnumerateFrames(TraceFrameType_Game, 0, Count, [&](const TraceServices::FFrame& Frame)
    {
        // The frame still open when the trace stopped has no end: TraceServices keeps its EndTime at infinity.
        if (FMath::IsFinite(Frame.EndTime) && Frame.EndTime > Frame.StartTime)
        {
            FrameMs.Add((Frame.EndTime - Frame.StartTime) * 1000.0);
            FrameTimes.Add({Frame.StartTime, Frame.EndTime});
        }
    });
    FString JudgeError;
    const FFrameStats Stats = FrameStats(FrameMs, FMath::Max(HitchMs, 0.0), &JudgeError);
    if (!JudgeError.IsEmpty())
    {
        OutError = JudgeError;
        return false;
    }
    const double TraceEnd = Session.GetDurationSeconds();
    TSharedPtr<FJsonObject> FramesJson = MakeShared<FJsonObject>();
    FramesJson->SetNumberField(TEXT("count"), double(Stats.Count));
    FramesJson->SetNumberField(TEXT("meanMs"), Round(Stats.MeanMs));
    FramesJson->SetNumberField(TEXT("p50Ms"), Round(Stats.P50Ms));
    FramesJson->SetNumberField(TEXT("p95Ms"), Round(Stats.P95Ms));
    FramesJson->SetNumberField(TEXT("p99Ms"), Round(Stats.P99Ms));
    FramesJson->SetNumberField(TEXT("maxMs"), Round(Stats.MaxMs));
    FramesJson->SetNumberField(TEXT("hitchMs"), Round(Stats.HitchMs));
    FramesJson->SetNumberField(TEXT("hitches"), Stats.Hitches.Num());
    Result->SetObjectField(TEXT("gameFrames"), FramesJson);

    // The game thread's timeline: every span, and those inside hitch frames apart.
    uint32 GameThread = 0;
    bool bFound = false;
    TraceServices::ReadThreadProvider(Session).EnumerateThreads([&](const TraceServices::FThreadInfo& Thread)
    {
        if (!bFound && Thread.Name && FCString::Stricmp(Thread.Name, TEXT("GameThread")) == 0)
        {
            GameThread = Thread.Id;
            bFound = true;
        }
    });
    const TraceServices::ITimingProfilerProvider* Timing = TraceServices::ReadTimingProfilerProvider(Session);
    uint32 Timeline = 0;
    TArray<FSpan> All, InHitches;
    TSet<int64> Hitch(Stats.Hitches);
    if (Timing && bFound && Timing->GetCpuThreadTimelineIndex(GameThread, Timeline))
    {
        Timing->ReadTimeline(Timeline, [&](const TraceServices::ITimingProfilerProvider::Timeline& Events)
        {
            int32 Frame = 0;
            Events.EnumerateEvents(-DBL_MAX, DBL_MAX, [&](double Start, double End, uint32 Depth, const TraceServices::FTimingProfilerEvent& Event)
            {
                // A scope still open when the trace stopped ends at infinity: it ran until the trace's end.
                const FSpan Span{Start, FMath::Min(End, TraceEnd), Depth, Event.TimerIndex};
                All.Add(Span);
                while (Frame + 1 < FrameTimes.Num() && FrameTimes[Frame + 1].Key <= Start)
                {
                    ++Frame;
                }
                if (Hitch.Contains(Frame) && FrameTimes.IsValidIndex(Frame) && Start >= FrameTimes[Frame].Key && Start < FrameTimes[Frame].Value)
                {
                    InHitches.Add(Span);
                }
                return TraceServices::EEventEnumerate::Continue;
            });
        });
    }
    // Spans of a hitch frame cut out of the timeline keep their depths, so TimerTimes reads them as a timeline too.
    TMap<uint32, FString> Names;
    const TMap<uint32, FTimerTime> Overall = TimerTimes(All);
    const TMap<uint32, FTimerTime> Hitched = TimerTimes(InHitches);
    if (Timing)
    {
        const auto Name = [&Names, &Overall](const TraceServices::ITimingProfilerTimerReader& Reader)
        {
            for (const TPair<uint32, FTimerTime>& Entry : Overall)
            {
#if MCP_HAS_TRACE_TIMER_READER
                // A scope with metadata has an id of its own (the top bit set) that maps back to its timer.
                const uint32 Id = (Entry.Key & 0x80000000u) ? Reader.GetOriginalTimerIdFromMetadata(Entry.Key) : Entry.Key;
#else
                const uint32 Id = Entry.Key;
#endif
                const TraceServices::FTimingProfilerTimer* Timer = Reader.GetTimer(Id);
                Names.Add(Entry.Key, Timer && Timer->Name ? FString(Timer->Name) : FString());
            }
        };
#if MCP_HAS_TRACE_TIMER_READER
        Name(Timing->GetTimerReader());
#else
        Timing->ReadTimers(Name);
#endif
    }
    Result->SetBoolField(TEXT("gameThreadTimeline"), All.Num() > 0);
    Result->SetArrayField(TEXT("topTimers"), TimerRows(Overall, Names, int32(Top), double(FrameMs.Num())));
    Result->SetArrayField(TEXT("hitchTimers"), TimerRows(Hitched, Names, int32(Top), double(Stats.Hitches.Num())));
    TArray<TSharedPtr<FJsonValue>> Worst;
    TArray<int64> ByLength = Stats.Hitches;
    ByLength.Sort([&FrameMs](int64 L, int64 R) { return FrameMs[L] > FrameMs[R]; });
    for (int32 Index = 0; Index < ByLength.Num() && Index < MaxHitchesListed; ++Index)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("frame"), double(ByLength[Index]));
        Row->SetNumberField(TEXT("ms"), Round(FrameMs[ByLength[Index]]));
        Row->SetNumberField(TEXT("atSeconds"), Round(FrameTimes[ByLength[Index]].Key, 1000.0));
        Worst.Add(MakeShared<FJsonValueObject>(Row));
    }
    Result->SetArrayField(TEXT("worstHitches"), Worst);
    return true;
}
} // namespace McpTriage

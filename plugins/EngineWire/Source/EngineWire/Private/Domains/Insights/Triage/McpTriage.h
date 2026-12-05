// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// T074: what a trace and a crash say, as plain data. analyze_trace reads a .utrace with TraceServices: game frame times
// (mean, percentiles, worst), hitches (frames over hitchMs, else over twice the median), and the CPU timers on the game
// thread that spent the time, overall and inside the hitches, by exclusive time (a scope's time less its children's).
// analyze_crashes reads Saved/Crashes and the project's logs: each critical error and ensure with its message and
// callstack, grouped by the first frames that are not the engine's own assert and crash machinery.
namespace TraceServices { class IAnalysisSession; }

namespace McpTriage
{
struct FFrameStats
{
    int64 Count = 0;
    double MeanMs = 0.0;
    double P50Ms = 0.0;
    double P95Ms = 0.0;
    double P99Ms = 0.0;
    double MaxMs = 0.0;
    double HitchMs = 0.0; // the threshold used
    TArray<int64> Hitches; // frame indices over it
};

// Percentiles by nearest rank; the hitches as rule set triage (Resources/Rules/triage.dl) judges them, HitchMs 0 meaning
// twice the median. With OutError (the rule set did not load) no frame is a hitch.
FFrameStats FrameStats(const TArray<double>& FrameMs, double HitchMs, FString* OutError = nullptr);

// A timer event as the timeline gives it: in start order, depth 0 the outermost.
struct FSpan
{
    double Start = 0.0;
    double End = 0.0;
    uint32 Depth = 0;
    uint32 Timer = 0;
};

// Exclusive and inclusive seconds per timer, and how many times each ran. A timer nested in itself counts its
// inclusive time once, at the outermost.
struct FTimerTime
{
    double Exclusive = 0.0;
    double Inclusive = 0.0;
    int32 Count = 0;
};
TMap<uint32, FTimerTime> TimerTimes(const TArray<FSpan>& Spans);

struct FFrame
{
    FString Module;
    FString Function;
    FString File;
    int32 Line = 0;
};

struct FCrash
{
    FString Kind;    // crash, assert, ensure
    FString Message;
    FString Source;  // the file it was read from
    FString Time;
    TArray<FFrame> Frames;
};

// The crashes and ensures in a log's lines: each "=== Critical error: ===" or "Ensure condition failed" block, with
// its [Callstack] lines.
TArray<FCrash> ParseLog(const TArray<FString>& Lines, const FString& Source);
// One [Callstack] line; false when it is not one.
bool ParseFrame(const FString& Line, FFrame& Out);
// The first Depth frames outside the assert and crash machinery, as "Module!Function" joined by " < " (rule set triage);
// its message's start when every frame is machinery.
FString Signature(const FCrash& Crash, int32 Depth = 3);

struct FCrashGroup
{
    FString Signature; // kind: signature
    TArray<int32> Crashes; // into the crashes left, in order
};
// Crashes with a crash folder's copy of a block the project's log also holds dropped (one occurrence: the same time and
// message), the rest grouped by kind and Signature, the largest group first (rule set triage). False with OutError
// when the rule set did not load.
bool GroupCrashes(TArray<FCrash>& Crashes, int32 Depth, TArray<FCrashGroup>& OutGroups, FString& OutError);

bool HandleAnalyzeCrashes(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// analyze_trace's analysis of the file at Path, started on the game thread (the analyzers plugins register are made
// there) and run on TraceServices' own thread; null (with OutError) when TraceServices cannot read the file.
TSharedPtr<const TraceServices::IAnalysisSession> StartTraceAnalysis(const FString& Path, FString& OutError);
// Once the session's analysis is complete: its frames, hitches, timers and counters into Result; false (with OutError)
// when the frames cannot be judged.
bool ReadTraceAnalysis(const TraceServices::IAnalysisSession& Session, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result,
                       FString& OutError);

// The counters named in Payload's counters (McpTraceCounters.cpp), into Result's counters and countersMissing.
void ReadCounters(const TraceServices::IAnalysisSession& Session, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result);
} // namespace McpTriage

// Copyright (c) 2025 EngineWire Contributors
//
// Play tests (McpPlayTests.h): the runner, one Play session per test on the open level, stepped at a fixed rate and
// judged at every sample.

#include "Domains/Play/Tests/McpPlayTests.h"

#include "Containers/Ticker.h"
#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Log/McpLogHistory.h"
#include "Domains/Log/McpScriptErrors.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Misc/App.h"

namespace McpPlayTests
{
namespace
{
bool GRunning = false;

constexpr double StartTimeoutSeconds = 60.0; // real seconds for Play to begin (shaders, a first nav build)
constexpr double EndTimeoutSeconds = 30.0;

// One run: the specs, one Play session each.
struct FRun
{
    enum class EPhase : uint8
    {
        Next,
        Starting,
        Sampling,
        Ending
    };
    TArray<FSpec> Specs;
    TArray<FResult> Results;
    TFunction<void(const TArray<FResult>&)> OnDone;
    FString RequestId; // the call running them, noted with each Play (McpPlaySession::NoteStarted)
    int32 Index = -1;
    EPhase Phase = EPhase::Next;
    double PhaseStartReal = 0.0;
    double StartGame = 0.0;
    double NextSample = 0.0;
    double LogSince = 0.0;
    TWeakObjectPtr<UWorld> World;
    TArray<TSharedPtr<McpPratt::FNode>> Roots;
    double End = 0.0;        // game seconds the spec runs to: its hold, its last window, its last release
    double FirstSample = 0.0; // game seconds of its first sample: its warmup, or its first window when earlier
    double Period = 0.25;    // game seconds between samples: every frame for a window or a press
    TArray<uint8> Pressed;   // each press's progress (DriveInputs)
    FStallWatch Stall;
    FMcpEditorRunHold Hold;
    bool bHeld = false;
};

void Release(FRun& Run)
{
    if (Run.bHeld)
    {
        EndEditorRunForMcp(Run.Hold);
        Run.bHeld = false;
    }
}

// Ends the spec being run with Verdict (and Play, when it runs).
void Finish(FRun& Run, const FString& Verdict, const FString& Message)
{
    FResult& Result = Run.Results[Run.Index];
    Result.Verdict = Verdict;
    Result.Message = Message;
    ReleaseInputs(Run.Specs[Run.Index].Inputs, Run.Pressed);
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        GEditor->RequestEndPlayMap();
        Run.Phase = FRun::EPhase::Ending;
        Run.PhaseStartReal = FPlatformTime::Seconds();
    }
    else
    {
        Run.Phase = FRun::EPhase::Next;
    }
}

// The verdict of a spec whose hold ran out: pass only with evidence for every assertion and no script error.
void Judge(FRun& Run)
{
    FResult& Result = Run.Results[Run.Index];
    CloseRows(Result, Run.Roots);
    TArray<FString> Messages;
    Result.ScriptErrors = FMcpScriptErrors::Get().LinesSince(Run.LogSince, Messages);
    int32 Failed = 0, Unknown = 0;
    for (const FRow& Row : Result.Rows)
    {
        Failed += Row.Verdict == TEXT("failed") ? 1 : 0;
        Unknown += Row.Verdict == TEXT("unknown") ? 1 : 0;
    }
    if (Failed > 0 || Result.ScriptErrors.Num() > 0)
    {
        // The failure the game reached first in time, so the message names the break, not what followed from it.
        const FRow* First = nullptr;
        for (const FRow& Row : Result.Rows)
        {
            First = Row.Verdict == TEXT("failed") && (!First || Row.FailedAtSeconds < First->FailedAtSeconds) ? &Row : First;
        }
        Finish(Run, TEXT("fail"), First ? FString::Printf(TEXT("Fail: '%s' did not hold in the running game at %.2f s: %s"), *First->Assertion,
                                                         First->FailedAtSeconds, *First->Actual)
                                        : FString::Printf(TEXT("Fail: %d Blueprint runtime error(s) during Play, first: %s"),
                                                          Result.ScriptErrors.Num(), *Result.ScriptErrors[0]));
        return;
    }
    if (Unknown > 0 || Result.Rows.Num() == 0)
    {
        Finish(Run, TEXT("inconclusive"), FString::Printf(TEXT("Inconclusive: %d of %d assertion(s) could not be judged in the running game."),
                                                          Unknown, Result.Rows.Num()));
        return;
    }
    Finish(Run, TEXT("pass"), FString::Printf(TEXT("Pass: all %d assertion(s) held at every sample from %.2f s to %.2f s of Play."),
                                              Result.Rows.Num(), Run.Specs[Run.Index].WarmupSeconds, Run.End));
}

// One editor tick of the run; false once it is over.
bool Tick(const TSharedPtr<FRun>& RunPtr)
{
    FRun& Run = *RunPtr;
    const double Real = FPlatformTime::Seconds();
    if (Run.Phase == FRun::EPhase::Next)
    {
        if (++Run.Index >= Run.Specs.Num())
        {
            Release(Run);
            GRunning = false;
            const TArray<FResult> Results = Run.Results;
            if (Run.OnDone)
            {
                Run.OnDone(Results);
            }
            return false;
        }
        const FSpec& Spec = Run.Specs[Run.Index];
        const double Fps = SteppedFps(Spec);
        FResult& Result = Run.Results[Run.Index];
        Result.Id = Spec.Id;
        Result.Fps = Fps;
        Result.Dropped = Spec.Dropped;
        OpenRows(Spec, Result, Run.Roots);
        Run.Pressed.Reset();
        // A window states what holds over time and a press what the game is given at a time: both are judged at every
        // frame, so a trajectory is seen at the step it is stated at.
        double FirstWindow = 0.0, LastWindow = 0.0;
        const bool bTimed = WindowSpan(Run.Roots, FirstWindow, LastWindow);
        Run.Period = bTimed || Spec.Inputs.Num() > 0 ? 1.0 / Fps : Spec.SampleSeconds;
        Run.FirstSample = bTimed ? FMath::Min(Spec.WarmupSeconds, FirstWindow) : Spec.WarmupSeconds;
        Run.End = FMath::Max(Spec.HoldSeconds, LastWindow);
        for (const FPress& Press : Spec.Inputs)
        {
            Run.End = FMath::Max(Run.End, Press.At + Press.HoldSeconds);
        }
        if (Spec.Level != OpenLevel())
        {
            Result.Verdict = TEXT("not_run");
            Result.Message = FString::Printf(TEXT("Not run: it tests level %s and %s is open (open its level to run it)."), *Spec.Level, *OpenLevel());
            return true;
        }
        if (!Run.bHeld)
        {
            // Held at speed wherever the window is, and stepped at a fixed rate so the samples land on the same game times on
            // any machine (the step the editor had is put back when the run ends).
            Run.Hold = BeginEditorRunForMcp();
            Run.bHeld = true;
        }
        // SteppedFps may exceed the user-facing limit to follow physics substeps.
        Run.Hold.bFixedStep = true;
        SetMcpClockStep(Run.Hold.Run, 1.0 / Fps);
        Run.LogSince = FMcpLogHistory::Now(); // before Play: an error in the level's own BeginPlay is the run's
        McpPlaySession::RequestPlay();
        Run.Phase = FRun::EPhase::Starting;
        Run.PhaseStartReal = Real;
        return true;
    }
    if (Run.Phase == FRun::EPhase::Starting)
    {
        UWorld* Play = McpHandlerUtils::GetPlayWorld();
        if (Play && Play->HasBegunPlay())
        {
            McpPlaySession::NoteStarted(Play, Run.RequestId, TEXT("control_editor run_play_tests"));
            Run.World = Play;
            Run.StartGame = Play->GetTimeSeconds();
            Run.NextSample = Run.FirstSample;
            Run.Phase = FRun::EPhase::Sampling;
            Run.Stall.Start(Real, Play->GetRealTimeSeconds());
            const FString Failed = SpawnInPlay(Play, Run.Specs[Run.Index].Spawns);
            if (!Failed.IsEmpty()) Finish(Run, TEXT("error"), Failed);
        }
        else if (Real - Run.PhaseStartReal > StartTimeoutSeconds)
        {
            Finish(Run, TEXT("error"), FString::Printf(TEXT("Error: Play did not begin within %.0f s."), StartTimeoutSeconds));
        }
        return true;
    }
    if (Run.Phase == FRun::EPhase::Sampling)
    {
        UWorld* Play = Run.World.Get();
        FResult& Result = Run.Results[Run.Index];
        if (!Play || McpHandlerUtils::GetPlayWorld() != Play)
        {
            Finish(Run, TEXT("error"), TEXT("Error: the game left the level during the test (Play stopped or the level changed)."));
            return true;
        }
        if (Run.Stall.Stepped(Play->GetRealTimeSeconds()))
        {
            ++Result.Frames;
        }
        const double Now = Play->GetTimeSeconds() - Run.StartGame;
        Result.GameSeconds = McpRoundTo(Now, 100.0);
        const FSpec& Spec = Run.Specs[Run.Index];
        const double Fps = SteppedFps(Spec);
        const FString Stuck = Run.Stall.Check(Now, Real, Result.Frames, Run.End, Fps);
        if (!Stuck.IsEmpty())
        {
            Finish(Run, TEXT("error"), Stuck + DescribeStillTime(Play));
            return true;
        }
        // A sample that judges a look is taken in a frame that captured the sky it is lit by, once the game has stepped:
        // asked of the frame before, so the sample keeps its game time (a frame later when that frame missed it).
        const bool bLooks = McpContracts::JudgesLook(Run.Roots);
        if (Now + 1e-6 >= Run.NextSample && (!bLooks || McpLook::LookFrameReady()))
        {
            SampleRows(Result, Run.Roots, Play, Now, Spec.WarmupSeconds);
            Run.NextSample += Run.Period;
        }
        McpLook::RequestFrameSky(bLooks && Now + 1.0 / Fps + 1e-6 >= Run.NextSample);
        // The presses due by now, after this frame's sample: a press at a sample's time is seen from the next frame.
        const FString Unpressed = DriveInputs(Spec.Inputs, Run.Pressed, Now);
        if (!Unpressed.IsEmpty())
        {
            Finish(Run, TEXT("error"), Unpressed);
            return true;
        }
        if (Now + 1e-6 >= Run.End && Run.NextSample > Run.End)
        {
            Judge(Run);
        }
        return true;
    }
    // Ending
    if (!McpHandlerUtils::IsPlaySessionRunning() || Real - Run.PhaseStartReal > EndTimeoutSeconds)
    {
        Run.Phase = FRun::EPhase::Next;
    }
    return true;
}
} // namespace

FString OpenLevel()
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    return World && World->GetOutermost() ? World->GetOutermost()->GetName() : FString();
}

bool IsRunning()
{
    return GRunning;
}

bool Run(const TArray<FSpec>& Specs, TFunction<void(const TArray<FResult>&)> OnDone, FString& OutError, const FString& RequestId)
{
    if (GRunning)
    {
        OutError = TEXT("play tests are already running: wait for their reply");
        return false;
    }
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        const FString Theirs = McpPlaySession::RefuseSecondPlay();
        OutError = !Theirs.IsEmpty() ? Theirs : FString(TEXT("Play is running: a play test starts a Play session of its own, so stop this one first"));
        return false;
    }
    TSharedPtr<FRun> RunPtr = MakeShared<FRun>();
    RunPtr->Specs = Specs;
    RunPtr->Results.SetNum(Specs.Num());
    RunPtr->OnDone = MoveTemp(OnDone);
    RunPtr->RequestId = RequestId;
    GRunning = true;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([RunPtr](float) { return Tick(RunPtr); }), 0.0f);
    return true;
}
} // namespace McpPlayTests

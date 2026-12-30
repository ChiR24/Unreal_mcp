#include "Domains/Scripts/McpScript.h"

#include "Containers/Ticker.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Subsystem/EngineWireSubsystemResponseEnrichment.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"

// run_script awaiting a step that answers later (an import lands on a later tick), as durable execution replays. The pass
// that dispatched it returns with no reply sent, and the request's brackets (error capture, change watch, undo ledger,
// journal) close behind it. A core ticker looks for the step's reply in its capture each tick; once it came, or once the
// deadline passed, the run goes on inside the request's brackets again (UEngineWireSubsystem::RunLatentReply): the reply
// is taken as a step answering at once is (FRunner::Resume), and the script runs again from its first form, each call and
// expectation an earlier pass reached returning what it did then, until it ends, fails or waits on the next such step.
// A step that draws a look, or an expectation that judges one, waits the same way for the next engine frame, which
// captures the sky the look is lit by (McpLook::LookFrameReady); a (wait seconds) for as many frames as those take. And so does a run that held the editor for a stretch: it
// was stopped at its 25th second, and what it had done to 37 models undone. It rests for a second before its next call, in
// which the screen, a cancel and other callers have their turn, and goes on in shorter stretches until its deadline. In a game
// somebody else plays it rests for a frame, each time it held that game for FrameShare.
// The interpreter stays synchronous and on the game thread; the restore point opened before the first pass is rolled
// back or ended once, at the end.
// A run that stops early, or is to be taken back, waits here once more, for the Play it had started to end (EndsItsPlay): left running, it held up
// every call that waits for the end of Play, and undo reaches what was changed before it only after it.
namespace McpScript
{
namespace ScriptAwaitParts
{
// What this bracket's reply would have said of the steps it ran, which a reply sent in a later bracket cannot see: the
// warnings the engine logged, and which assets they changed. Those and the actors are judged once, with that reply.
void KeepWhatWasSaid(UEngineWireSubsystem& Subsystem, FRunner& Runner, const FString& RequestId)
{
    McpChangeJournal::AssetsChangedBy(RequestId, Runner.Changed);
    const TSharedPtr<FJsonObject> Said =
        EngineWireSubsystemResponse::McpBuildEnrichedResponseResult(nullptr, FString(), false, Subsystem.CopyErrorCapture());
    McpChangeWatch::Keep(RequestId);
    const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
    if (!Said->TryGetArrayField(TEXT("warnings"), Lines) || !Lines)
    {
        return;
    }
    for (const TSharedPtr<FJsonValue>& Line : *Lines)
    {
        if (Line.IsValid() && Line->Type == EJson::String)
        {
            Runner.Warn(Line->AsString());
        }
    }
}
} // namespace ScriptAwaitParts

bool FRunner::AwaitFrame(int32 Line)
{
    Waiting = RequestId + TEXT("#frame");
    bWaitingFrame = true;
    FrameLine = Line;
    return false;
}

bool FRunner::AwaitRest(int32 Line, double Seconds)
{
    Stretch = Seconds > 0.0 ? Limits.HoldSeconds / 5.0 : Stretch;
    RestUntil = FPlatformTime::Seconds() + Seconds;
    return AwaitFrame(Line);
}

// (wait seconds): of the first 692 motion samples real scripts took, 517 were taken for the time they took and nothing else.
bool FRunner::Idle(const McpGraphCode::FSExpr& Form, const FNames& Names)
{
    TSharedPtr<FJsonValue> Value, Held;
    double Seconds = 0.0;
    if (!Eval(Form.Items[1], Names, Value))
    {
        return false;
    }
    if (!Value.IsValid() || !Value->TryGetNumber(Seconds) || !(Seconds >= 0.0))
    {
        return Fail(Form.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(wait seconds) takes a number, 0 or more; this is %s."), *WhatItIs(Value)));
    }
    if (Recall(Held))
    {
        return true;
    }
    Remember(nullptr); // the next pass goes past it
    WaitLeft = Seconds;
    return AwaitFrame(Form.Line);
}

bool FRunner::FrameCame()
{
    if (WaitLeft.IsSet())
    {
        // Seconds of the running game, summed: a level that opens meanwhile begins its own clock. Of the editor's where none runs.
        const UWorld* const Game = McpHandlerUtils::GetPlayWorld();
        WaitLeft = *WaitLeft - (Game && !Game->IsPaused() ? Game->GetDeltaSeconds() : FApp::GetDeltaTime());
        return *WaitLeft <= 0.0;
    }
    return RestUntil > 0.0 ? FPlatformTime::Seconds() >= FMath::Min(RestUntil, Limits.DeadlineSeconds) : McpLook::FrameSkyCaptured();
}

bool FRunner::ResumeFrame(bool bCame)
{
    const FString For = WaitLeft.IsSet() ? TEXT("in this (wait ...)") : TEXT("waiting for an engine frame to draw a look in");
    Waiting.Reset();
    bWaitingFrame = false;
    RestUntil = 0.0;
    WaitLeft.Reset();
    return bCame || Fail(FrameLine, TEXT("SCRIPT_DEADLINE"), TEXT("the script ran past its deadline (deadlineMs) ") + For + TEXT("; nothing further ran."));
}

void Wait(UEngineWireSubsystem& Subsystem, const TSharedRef<FScriptRun>& Run)
{
    ScriptAwaitParts::KeepWhatWasSaid(Subsystem, Run->Runner, Run->RequestId);
    McpUndoLedger::Park(Run->RequestId); // the reply's undo block counts the steps of every pass
    // cancel_task, or a client that takes its call back, stops the run here (called on the game thread, its claim then dropped).
    if (!Subsystem.RegisterAutomationRequestCancellation(Run->RequestId, [Waits = TWeakPtr<FScriptRun>(Run)] {
        if (const TSharedPtr<FScriptRun> Live = Waits.Pin()) { Live->bCancelled = true; }
    })) Run->bCancelled = true;
    const TWeakObjectPtr<UEngineWireSubsystem> Weak(&Subsystem);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Run](float) {
        UEngineWireSubsystem* Self = Weak.Get();
        if (!Self)
        {
            return false; // the editor is going: no one is left to answer
        }
        FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
        const bool bEnding = Run->PlayEndsBy > 0.0;
        const bool bFrame = Run->Runner.bWaitingFrame;
        const bool bCame = bEnding ? !McpHandlerUtils::IsPlaySessionRunning() : bFrame ? Run->Runner.FrameCame() : Capture.HasReply(Run->Runner.Waiting);
        if (!bEnding && Self->IsAutomationRequestCancellationClaimed(Run->RequestId)) Run->bCancelled = true;
        const bool bWaits = !bCame && (bEnding || !Run->bCancelled) && FPlatformTime::Seconds() <= (bEnding ? Run->PlayEndsBy : Run->Runner.Deadline());
        // Not inside other work that holds the queue (a drain, a latent edit), whose brackets are not this request's.
        if (Self->QueueFairness.bDraining || bWaits)
        {
            return true;
        }
        // Unlike an import, a play_through can stop. Its reply comes after key-up and clock restoration.
        // Cancel from this tick, never re-enter the queue from the parent's cancellation callback.
        if (!bCame && !bFrame && !bEnding && Run->Runner.Steps.Last().Capability == TEXT("control_editor.play_through") &&
            McpPrequeueGate::IsStepRequest(Run->Runner.Waiting, Run->RequestId))
        {
            if (!Run->bStoppingPlayback)
            {
                Run->bStoppingPlayback = true;
                Self->CancelAutomationRequest(Run->Runner.Waiting);
            }
            return true;
        }
        // As RunOutsideTicker does: a step that pumps the ticks dispatches no queued request in the middle of the script.
        TGuardValue<bool> Drain(Self->QueueFairness.bDraining, true);
        Self->RunLatentReply(Run->RequestId, Run->Label, [Self, Run, bCame, bFrame, bEnding]() {
            if (bEnding)
            {
                const FRunner& Runner = Run->Runner; // as it ended, a cancel meanwhile or not: with what stopped it, or well, to be taken back
                Finish(*Self, *Run, Runner.Error.IsEmpty() && Runner.ErrorCode.IsEmpty());
                return;
            }
            // The next pass writes: from here a cancel is answered as one that cannot stop it, until the run waits again.
            const bool bCancelled = Run->bCancelled || !Self->CommitAutomationRequest(Run->RequestId);
            if (Run->bStoppingPlayback)
            {
                FRunner& Runner = Run->Runner;
                FMcpResponseCaptureRegistry::Get().End(Runner.Waiting);
                McpPrequeueGate::ForgetRequestPrincipal(Runner.Waiting);
                Runner.Waiting.Reset();
                Runner.ErrorCode = bCancelled ? TEXT("CANCELLED") : TEXT("SCRIPT_DEADLINE");
                Runner.Error = bCancelled ? TEXT("The script was cancelled. Playback stopped.") : TEXT("Playback stopped at the script deadline (deadlineMs).");
                Runner.Steps.Last().ErrorCode = Runner.ErrorCode;
                Runner.Steps.Last().Message = Runner.Error;
                Finish(*Self, *Run, false);
                return;
            }
            if (bCancelled)
            {
                bFrame ? Run->Runner.ResumeFrame(false) : Run->Runner.Resume(FMcpCapturedResponse()); // the step is given up
                if (!bFrame) // in words for a deadline, which had not passed
                {
                    Run->Runner.Steps.Last().ErrorCode = TEXT("CANCELLED");
                    Run->Runner.Steps.Last().Message = TEXT("the script was cancelled while this call was under way: what it began may still finish");
                }
                Run->Runner.ErrorCode = TEXT("CANCELLED");
                Run->Runner.Error = TEXT("The script was cancelled while it waited.");
                Finish(*Self, *Run, false);
                return;
            }
            if (bFrame)
            {
                if (Run->Runner.ResumeFrame(bCame))
                {
                    Pass(*Self, Run);
                }
                else
                {
                    Finish(*Self, *Run, false);
                }
                return;
            }
            // Read again: this may run a tick after the check (RunLatentReply inside another request's dispatch), and a reply
            // that came meanwhile is the step's answer. None: Resume gives the step up (its reply is dropped when it comes).
            FMcpResponseCaptureRegistry& Captured = FMcpResponseCaptureRegistry::Get();
            const FMcpCapturedResponse Reply = Captured.HasReply(Run->Runner.Waiting) ? Captured.End(Run->Runner.Waiting) : FMcpCapturedResponse();
            Run->Runner.Changed.Append(McpHandlerUtils::GetStringArrayField(Reply.Result, TEXT("changedPackages")));
            if (Run->Runner.Resume(Reply))
            {
                Pass(*Self, Run);
            }
            else
            {
                Finish(*Self, *Run, false);
            }
        });
        return false;
    }), 0.0f);
}

bool EndsItsPlay(UEngineWireSubsystem& Subsystem, FScriptRun& Run)
{
    // The user's own Play, or another caller's, is none of the script's.
    if (Run.PlayEndsBy > 0.0 || !McpHandlerUtils::IsPlaySessionRunning() || !McpPlaySession::StartedByRequest(Run.RequestId))
    {
        return false;
    }
    Run.PlayEndsBy = FPlatformTime::Seconds() + 20.0;
    GEditor->RequestEndPlayMap();
    Wait(Subsystem, Run.AsShared());
    return true;
}
} // namespace McpScript

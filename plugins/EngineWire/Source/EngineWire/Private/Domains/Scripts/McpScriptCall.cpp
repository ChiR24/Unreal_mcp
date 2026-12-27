#include "Domains/Scripts/McpScript.h"

#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Play/McpPlaySession.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "HAL/PlatformTime.h"
#include "MCP/Execute/Guidance/McpAssetNotFoundGuidance.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "MCP/Protocol/McpJsonRpcReplyFields.h"
#include "MCP/Registry/McpToolRegistry.h"
#include "MCP/Transport/McpNativeTransport.h"

namespace McpScript
{
bool FRunner::Recall(TSharedPtr<FJsonValue>& Out)
{
    if (Next >= Memo.Num())
    {
        return false;
    }
    Out = Memo[Next++];
    return true;
}

bool FRunner::Remember(const TSharedPtr<FJsonValue>& Out)
{
    Memo.Add(Out);
    Next = Memo.Num();
    return true;
}

bool FRunner::Pairs(const McpGraphCode::FSExpr& Form, const FNames& Names, TSharedPtr<FJsonObject>& Out)
{
    Out = MakeShared<FJsonObject>();
    for (int32 At = 1; At + 1 < Form.Items.Num(); At += 2)
    {
        TSharedPtr<FJsonValue> Value;
        if (!Eval(Form.Items[At + 1], Names, Value))
        {
            return false;
        }
        Out->SetField(Form.Items[At].Text.Mid(1), Value);
    }
    return true;
}

// A step as a direct execute would be: (capability.id :param value ...) becomes {capability, params}, held to the
// gateway's own validation (capability, exact schema, folding, disabled tool groups) and to the gate for the caller's
// principal (scope, project, paths, console policy, quota); consent is this run's grant, for what it listed.
bool FRunner::Call(const McpGraphCode::FSExpr& Form, const FNames& Names, TSharedPtr<FJsonValue>& Out)
{
    // Its values first: a pass after a wait meets the calls inside them again, in the order the first pass met them. One that
    // cannot be read stops the script here in a (return ...) too: a call is never sent a null in its place.
    const TGuardValue<bool> Strict(bReturning, false);
    TSharedPtr<FJsonObject> Params;
    if (!Pairs(Form, Names, Params) || bReturned) // a (return ...) inside one of its values: it is not made
    {
        return bReturned;
    }
    if (McpHoldsMasked(MakeShared<FJsonValueObject>(Params)))
    {
        return Fail(Form.Line, TEXT("SCRIPT_VALUE"), TEXT("a parameter holds [REDACTED]: what it was read from is a credential, which no reply shows, and the mask would be written in its place."));
    }
    // Reached by an earlier pass (the run waited on a step and goes again from its first form): what it returned then.
    // Nothing runs, is validated or is authorized twice.
    if (Recall(Out))
    {
        bStepFailed = Out == Failed; // it failed inside a (try ...), which takes its other value again
        return !bStepFailed;
    }
    // mcp-cap: input (refused with an error that names the limit)
    if (Steps.Num() >= Limits.MaxSteps)
    {
        return Fail(Form.Line, TEXT("SCRIPT_BUDGET"), FString::Printf(TEXT("the script reached its %d-step budget (maxSteps)."), Limits.MaxSteps));
    }
    if (FPlatformTime::Seconds() > Limits.DeadlineSeconds)
    {
        return Fail(Form.Line, TEXT("SCRIPT_DEADLINE"), Late() + TEXT("; no further step started."));
    }
    const bool bTheirs = LastStepAt > PassStarted + FrameShare && !McpPlaySession::TheirPlay().IsEmpty();
    if (bTheirs || LastStepAt > PassStarted + Stretch)
    {
        return AwaitRest(Form.Line, bTheirs ? 0.0 : 1.0); // each pass makes a call at least, so the run gets on
    }
    if (!Subsystem.NativeTransport.IsValid()) // a pass after a wait: the gateway may have stopped since the run began
    {
        return Fail(Form.Line, TEXT("SCRIPT_UNAVAILABLE"), TEXT("a step is validated by the native MCP gateway, which is off (bEnableNativeMCP)."));
    }
    TSharedPtr<FJsonObject> Request = MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("capability"), Form.Items[0].Text);
    Request->SetObjectField(TEXT("params"), Params);
    FMcpReceiptContext Context;
    Context.QueueRequestId = FString::Printf(TEXT("%s#step%d"), *RequestId, Steps.Num() + 1);
    FMcpGatewayExecutePlan Plan;
    FStep& Step = Steps.AddDefaulted_GetRef();
    Step.Line = Form.Line;
    Step.Capability = Form.Items[0].Text;
    const TSharedPtr<FJsonObject> Refusal =
        ValidateAndResolveGatewayExecute(Request, FMcpToolRegistry::Get(), Subsystem.NativeTransport->GetToolManager(), Context, Plan);
    if (Refusal.IsValid())
    {
        Refusal->TryGetStringField(TEXT("errorCode"), Step.ErrorCode);
        Step.ErrorCode = Step.ErrorCode.IsEmpty() ? FString(TEXT("STEP_REFUSED")) : Step.ErrorCode;
        Step.Message = McpRefusalMessageForReply(Refusal);
        return Fail(Form.Line, Step.ErrorCode, FString::Printf(TEXT("%s: %s"), *Step.Capability, *Step.Message));
    }
    Step.Capability = Plan.CapabilityId;
    // A step that draws a look runs in an engine frame that captured the sky it is lit by: else the run waits for the
    // next frame, whose pass meets this step again (nothing of it has run).
    if ((McpLook::DrawsLook(Plan.LegacyAction, nullptr) || McpLook::DrawsLook(Plan.DispatchAction, Plan.Arguments)) && !McpLook::LookFrameReady())
    {
        Steps.Pop();
        return AwaitFrame(Form.Line);
    }
    // The check read the name it was given; held again to what the gateway resolved it to.
    FString Code;
    FString Why = StepRefusal(Plan.CapabilityId, Plan.Arguments, Allowed, Code);
    if (Why.IsEmpty()) Why = IntoTheirs(Plan.CapabilityId, Plan.Arguments, Code);
    bAsked |= AsksConsent(Plan.CapabilityId, Plan.Arguments);
    FMcpPrequeueRequest Auth;
    Auth.Principal = &Principal;
    Auth.CapabilityId = Plan.CapabilityId;
    Auth.DispatchAction = Plan.DispatchAction;
    Auth.ResolvedAction = Plan.LegacyAction;
    Auth.Payload = Plan.Arguments;
    const FMcpAuthorizationDecision Decision = Why.IsEmpty() ? McpPrequeueGate::AuthorizeStep(Auth) : FMcpAuthorizationDecision::Deny(*Code, Why);
    if (!Decision.bAllowed)
    {
        Step.ErrorCode = Decision.ErrorCode;
        Step.Message = Decision.Message;
        return Fail(Form.Line, Step.ErrorCode, FString::Printf(TEXT("%s: %s"), *Plan.CapabilityId, *Step.Message));
    }
    // Stamped from the resolved action, never the caller's (as the gateway's execute does).
    Plan.Arguments->SetStringField(TEXT("subAction"), Plan.LegacyAction);
    return Dispatch(Form.Line, Plan, Context.QueueRequestId, Out);
}

bool FRunner::Dispatch(int32 Line, const FMcpGatewayExecutePlan& Plan, const FString& StepId, TSharedPtr<FJsonValue>& Out)
{
    const FString Where = FString::Printf(TEXT("script step %d (line %s): %s"), Steps.Num(), *LineOf(Line), *Plan.CapabilityId);
    EngineWire::ReportInFlightProgress(RequestId, -1.0f, Where);
    const int32 ErrorsBefore = Subsystem.GetCapturedErrorCount();
    FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
    // The caller's principal under the step's id too, as this request's step: work a step does later in a bracket of its
    // own (RunLatentReply, as an import does) is held to the caller's paths there, as the direct call's is, and work it
    // does while this request's brackets are open runs in them.
    if (!McpPrequeueGate::RememberStepPrincipal(StepId, RequestId, Principal))
    {
        Steps.Last().ErrorCode = TEXT("AUTOMATION_QUEUE_FULL");
        Steps.Last().Message = TEXT("too many calls are open in the editor to start it; nothing ran");
        return Fail(Line, Steps.Last().ErrorCode, FString::Printf(TEXT("%s: %s."), *Plan.CapabilityId, *Steps.Last().Message));
    }
    // Captured but no batch step: the handler opens its own undo step and recompiles, as for a direct call; placement
    // is checked once for the whole script by this request's change watch.
    const uint64 SeqBefore = McpChangeJournal::JournalState().Seq;
    const FGuid TopBefore = UndoTop();
    Capture.Begin(StepId, false);
    const bool bTaken = Subsystem.RunHandlerInProcess(StepId, Plan.DispatchAction, Plan.Arguments, Socket);
    if (bTaken && !Capture.HasReply(StepId))
    {
        // It answers later (an import lands on a later tick): the run waits for it within the deadline, the capture open
        // to take its reply (McpScriptAwait.cpp); Resume takes that reply, and the run goes on from its first form.
        Waiting = StepId;
        WaitTop = TopBefore;
        bTried = bTrying;
        WaitSchema = Plan.OutputSchema;
        // Kept for whoever asks while the run waits, outside this request's brackets: 69 of a day's 160 questions about a
        // script were answered "still working" and nothing more.
        Subsystem.SendProgressUpdate(RequestId, -1.0f, Where);
        return false;
    }
    McpPrequeueGate::ForgetRequestPrincipal(StepId);
    McpHandlerUtils::TrimMeshSources(); // as between two calls: a loop over a folder's meshes is one request
    NoteOutsideUndo(SeqBefore, TopBefore); // what it changed with no undo step is past a rollback (McpScriptRollback.cpp)
    const FMcpCapturedResponse Reply = Capture.End(StepId);
    if (!Reply.bCaptured)
    {
        Steps.Last().ErrorCode = TEXT("UNKNOWN_ACTION");
        Steps.Last().Message = TEXT("no handler takes it");
        return Fail(Line, Steps.Last().ErrorCode, FString::Printf(TEXT("%s: %s."), *Plan.CapabilityId, *Steps.Last().Message));
    }
    const bool bDone = Settle(Reply, Subsystem.GetCapturedErrorCount() - ErrorsBefore, Subsystem.GetCapturedErrorMessages(), Plan.OutputSchema, Out);
    // The nearest names for an asset or actor that is not there, as a direct call is told them. Not inside a (try ...): it
    // may ask for many names on purpose, and each hint reads every asset's.
    const FString Hint = bDone || Reply.bSuccess || bTrying ? FString() : McpAssetNotFoundGuidance::Hint(Reply.ErrorCode, Plan.Arguments);
    Error += Hint.IsEmpty() || Error.EndsWith(TEXT(".")) ? Hint : TEXT(".") + Hint;
    return bDone && Contained();
}

bool FRunner::Resume(const FMcpCapturedResponse& Reply)
{
    const FString StepId = Waiting;
    Waiting.Reset();
    FStep& Step = Steps.Last();
    if (!Reply.bCaptured)
    {
        // Still running at the deadline: its work goes on past this reply and past the rollback (an import's asset lands
        // afterwards), so running the call again unread repeats it: say what to read back first.
        bDeferred = true;
        // No longer awaited: the reply it still sends ends the call then, and its caller with it (kept till then for
        // the work it does on the way); one already over ends now.
        if (FMcpResponseCaptureRegistry::Get().Abandon(StepId))
        {
            McpPrequeueGate::ForgetRequestPrincipal(StepId);
        }
        Step.ErrorCode = TEXT("STEP_DEFERRED");
        // During Play it is a stretch of the game (a frame step, a motion sample), which makes no asset to look for.
        Step.Message = McpHandlerUtils::IsPlaySessionRunning()
            ? FString::Printf(TEXT("it was still under way at the deadline (deadlineMs, %.0f at most), so the script stopped here: values says how far it got, for a next call to go on from there, or give it a longer deadline"), MaxDeadlineMs)
            : FString(TEXT("it answers later and was still running at the deadline (deadlineMs), so the script stopped here, but its work goes on and may finish after the script returns (an import still lands its assets): read back what it makes, such as asset.list on its folder, before running it again as its own call"));
        return Fail(Step.Line, TEXT("SCRIPT_DEADLINE"), FString::Printf(TEXT("%s: %s."), *Step.Capability, *Step.Message));
    }
    McpPrequeueGate::ForgetRequestPrincipal(StepId);
    // A reply sent outside every request's brackets: what made it was no request's, so undo may not reach it.
    bOutside |= !Reply.bInRequest;
    if (UndoTop() == WaitTop) // as NoteOutsideUndo, by what its own brackets saw: an import over an asset leaves no undo step
    {
        for (const FString& Package : McpHandlerUtils::GetStringArrayField(Reply.Result, TEXT("changedPackages")))
        {
            NotUndone.AddUnique(Package);
        }
    }
    // What the engine warned of in those brackets (an ensure on the way, an asset it could not find), which this request's
    // reply cannot see: kept by line, as the step's own warnings are.
    for (const FString& Warning : Reply.LoggedWarnings)
    {
        Warn(FString::Printf(TEXT("line %s (%s): %s"), *LineOf(Step.Line), *Step.Capability, *Warning));
    }
    // Judged by the errors the engine logged in the brackets the reply came in, as an in-process step is by this one's.
    TSharedPtr<FJsonValue> Out;
    if (!Settle(Reply, Reply.LoggedErrors.Num(), Reply.LoggedErrors, WaitSchema, Out) || !Contained())
    {
        return bTried && Caught(); // the next pass meets the failure again, inside its (try ...)
    }
    return true; // past the deadline as well: the next call refuses to start, and with none left the script is done
}

// A step that changed content outside the caller's paths (McpWriteBarrier) stops the run there: no later step is stacked
// on what it changed, and the script's reply, which goes next, is the refusal that undoes it.
bool FRunner::Contained()
{
    if (!McpWriteBarrier::Breached(RequestId))
    {
        return true;
    }
    FStep& Step = Steps.Last();
    Step.bSuccess = false;
    Step.ErrorCode = McpAuthorizationCodes::PathNotPermitted;
    Step.Message = TEXT("it changed content outside the paths this caller may use");
    return Fail(Step.Line, Step.ErrorCode, FString::Printf(TEXT("%s: %s, so the script stopped here."), *Step.Capability, *Step.Message));
}

// A step's reply, at once or later: an error the engine logged turns a success into ENGINE_ERROR, as it would for a direct
// execute; the step's own warnings are kept by line; what it returns is what a direct execute returns.
bool FRunner::Settle(const FMcpCapturedResponse& Reply, int32 NewErrors, const TArray<FString>& Logged,
                     const TSharedPtr<FJsonObject>& OutputSchema, TSharedPtr<FJsonValue>& Out)
{
    LastStepAt = FPlatformTime::Seconds();
    FStep& Step = Steps.Last();
    Step.bSuccess = Reply.bSuccess && NewErrors <= 0;
    Step.ErrorCode = Reply.bSuccess && NewErrors > 0 ? FString(TEXT("ENGINE_ERROR")) : Reply.ErrorCode;
    Step.Message = Reply.bSuccess && NewErrors > 0
        ? FString::Printf(TEXT("the engine logged %d error(s)%s"), NewErrors, Logged.Num() > 0 ? *(TEXT(", last: ") + Logged.Last()) : TEXT(""))
        : Reply.Message;
    const TArray<TSharedPtr<FJsonValue>>* StepWarnings = nullptr;
    if (Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("warnings"), StepWarnings))
    {
        for (const TSharedPtr<FJsonValue>& Warning : *StepWarnings)
        {
            if (Warning.IsValid() && Warning->Type == EJson::String)
            {
                Warn(FString::Printf(TEXT("line %s (%s): %s"), *LineOf(Step.Line), *Step.Capability, *Warning->AsString()));
            }
        }
    }
    if (!Step.bSuccess)
    {
        Step.ErrorCode = Step.ErrorCode.IsEmpty() ? FString(TEXT("STEP_FAILED")) : Step.ErrorCode;
        if (!Reply.bSuccess && Reply.Result.IsValid())
        {
            // As a direct call of it answers: the outputs a node does have, the packages not saved. Its warnings are kept by line.
            const TSharedPtr<FJsonObject> Said = MakeShared<FJsonObject>();
            Said->SetBoolField(TEXT("success"), false);
            Said->SetStringField(TEXT("message"), Reply.Message);
            Said->SetStringField(TEXT("errorCode"), Reply.ErrorCode);
            StepDetail = McpJsonRpcReplyFields::CompactDetail(McpJsonRpcReplyFields::Without(McpJsonRpcReplyFields::Without(Reply.Result, TEXT("warnings")), TEXT("changedPackages")), Said);
        }
        bStepFailed = !Reply.bSuccess && Remember(Failed); // whatever was logged beside it: its answer is the error
        return Fail(Step.Line, Step.ErrorCode, FString::Printf(TEXT("%s failed: %s"), *Step.Capability, *Step.Message));
    }
    // What a direct execute returns: masked first, while each value stands beside its name, then the declared output fields,
    // the rest under details.
    const TSharedPtr<FJsonObject> Whole = Reply.Result.IsValid() ? Reply.Result : MakeShared<FJsonObject>();
    McpMaskSecretsDeep(Whole);
    const TSharedPtr<FJsonObject> Projected = McpProjectCanonicalOutput(Whole, OutputSchema);
    const TSharedPtr<FJsonObject> Fields = Projected.IsValid() ? Projected : MakeShared<FJsonObject>();
    // Every step's message is read as r.message, whether or not the capability declares one among its fields.
    if (!Reply.Message.IsEmpty() && !Fields->HasField(TEXT("message")))
    {
        Fields->SetStringField(TEXT("message"), McpMaskSecrets(Reply.Message));
    }
    Declare(Fields, OutputSchema, OutputSchema);
    Out = MakeShared<FJsonValueObject>(Fields);
    return Remember(Out);
}
} // namespace McpScript

#include "Domains/Scripts/McpScript.h"

#include "Core/Journal/McpChangeJournal.h"
#include "Core/Journal/McpValidateDelta.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"
#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Log/McpLogHistory.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"

namespace McpScript
{
namespace ScriptHandlerParts
{
constexpr int32 DefaultSteps = 1000;
constexpr int32 MaxSteps = 5000;
constexpr double DefaultMs = 20000.0;

// The restore point, driven in-process: begin, rollback or end. It is this request's own (Run): its rollback undoes only
// the script's steps, and no other call takes it while the script waits on a step.
FMcpCapturedResponse RestorePoint(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TCHAR* Op, McpEditorCheckpoint::FRunFiles* Files = nullptr)
{
    const FString Id = RequestId + TEXT("#restore-") + Op;
    TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("op"), Op);
    Payload->SetStringField(TEXT("label"), TEXT("run_script"));
    return McpCaptureResponse(Id, [&] { McpEditorCheckpoint::Handle(&Subsystem, Id, Payload, nullptr, RequestId, Files); });
}

// Message ended as a sentence, so another can follow it.
FString Sentence(const FString& Message)
{
    return Message.EndsWith(TEXT(".")) || Message.EndsWith(TEXT("?")) || Message.EndsWith(TEXT("!")) ? Message : Message + TEXT(".");
}

// The end of a trial run: Expect judged on the editor the script left, then everything taken back (the restore point
// rolled back, the assets the script's own steps created deleted), then OnEnd. Nothing is sent.
void FinishTrial(UEngineWireSubsystem& Subsystem, FScriptRun& Run, const bool bRan)
{
    const FRunner& Runner = Run.Runner;
    const FString& RequestId = Run.RequestId;
    FTrialOutcome Outcome;
    Outcome.bRan = bRan;
    Outcome.Error = Runner.Error;
    Outcome.ErrorCode = Runner.ErrorCode;
    Outcome.Steps = StepRows(Runner.Steps);
    Outcome.bPassed = bRan && (Runner.AssertionsRun > 0 || !Run.Trial->Expect.IsEmpty());
    if (bRan)
    {
        for (const FString& Assertion : Run.Trial->Expect)
        {
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("assertion"), Assertion);
            TSharedPtr<McpPratt::FNode> Root;
            FString Why;
            if (!McpPratt::Parse(Assertion, Root, Why))
            {
                Row->SetStringField(TEXT("verdict"), TEXT("invalid"));
                Row->SetStringField(TEXT("actual"), Why);
            }
            else
            {
                const McpContracts::FVerdict Verdict = McpContracts::Judge(Root, McpHandlerUtils::GetPlayOrEditorWorld(), &Runner.Warnings);
                Row->SetStringField(TEXT("verdict"), Verdict.Verdict);
                Row->SetStringField(TEXT("actual"), Verdict.Actual);
                if (Verdict.NextCall.IsValid())
                {
                    Row->SetObjectField(TEXT("nextCall"), Verdict.NextCall);
                }
            }
            // unknown (not observable yet) is no pass: a recipe is kept only on what was seen to hold.
            Outcome.bPassed &= GetJsonStringField(Row, TEXT("verdict")) == TEXT("ok");
            Outcome.Verdicts.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    McpEditorCheckpoint::FRunFiles Saved;
    const FMcpCapturedResponse Undone = RestorePoint(Subsystem, RequestId, TEXT("rollback"), &Saved);
    RestorePoint(Subsystem, RequestId, TEXT("end"));
    Outcome.Rollback = Undone.Message;
    // Undo deletes no asset: the ones the script's own steps created go now, unreferenced by anything outside them.
    const TArray<FString> Created = Undone.Result.IsValid() ? McpHandlerUtils::GetStringArrayField(Undone.Result, TEXT("assetsCreatedByRun")) : TArray<FString>();
    if (Created.Num() > 0)
    {
        const FString Id = RequestId + TEXT("#trial-cleanup");
        TSharedPtr<FJsonObject> Delete = MakeShared<FJsonObject>();
        Delete->SetStringField(TEXT("subAction"), TEXT("bulk_delete"));
        Delete->SetArrayField(TEXT("assetPaths"), McpHandlerUtils::ToJsonStringArray(Created));
        Delete->SetBoolField(TEXT("fixupRedirectors"), false);
        const FMcpCapturedResponse Deleted = McpCaptureResponse(Id, [&] { Subsystem.RunHandlerInProcess(Id, TEXT("manage_asset"), Delete, nullptr); }, false);
        const TArray<FString> Gone = Deleted.Result.IsValid() ? McpHandlerUtils::GetStringArrayField(Deleted.Result, TEXT("deleted")) : TArray<FString>();
        for (const FString& Path : Created)
        {
            // deleted names object paths (/Game/A.A) or packages: an asset is gone when either names it.
            if (!Gone.ContainsByPredicate([&Path](const FString& G) { return G == Path || FPackageName::ObjectPathToPackageName(G) == Path; }))
            {
                Outcome.AssetsLeft.Add(Path);
            }
        }
    }
    if (Undone.bSuccess)
    {
        Outcome.AssetsLeft.Append(LeftByRollback(Runner, Undone.Result, nullptr));
        for (const FString& Name : FilesLeftByRollback(Runner, Saved, nullptr))
        {
            Outcome.AssetsLeft.AddUnique(Name);
        }
    }
    Outcome.bRestored = Undone.bSuccess && !Runner.bDeferred && !Runner.bOutside && Outcome.AssetsLeft.Num() == 0;
    const TSharedPtr<FTrial> Trial = Run.Trial; // OnEnd may start the next trial, which outlives this run
    Trial->OnEnd(Outcome);
}
} // namespace ScriptHandlerParts

// destructive names capabilities by id or alias; the check and the gate compare canonical ids.
bool ReadAllowed(const TSharedPtr<FJsonObject>& Payload, TSet<FString>& OutAllowed, FString& OutError)
{
    for (const FString& Name : McpHandlerUtils::GetStringArrayField(Payload, TEXT("destructive")))
    {
        const FString Id = ResolveCapability(Name);
        if (Id.IsEmpty())
        {
            OutError = FString::Printf(TEXT("destructive names %s, which is no capability."), *Name);
            return false;
        }
        OutAllowed.Add(Id);
    }
    return true;
}

bool HandleRunScript(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                     const TSharedPtr<FMcpBridgeWebSocket>& Socket, TFunction<void(bool)> OnDone, TSharedPtr<FTrial> Trial)
{
    using namespace ScriptHandlerParts;
    auto Refuse = [&](const FString& Code, const FString& Message)
    {
        const FString Holds = Trial.IsValid() ? FString() : McpPrequeueGate::RefundUnchangedConsent(RequestId); // a trial may follow one that ran
        Subsystem.SendAutomationError(Socket, RequestId, Sentence(Message) + TEXT(" Nothing ran.") + Holds, Code);
        return true;
    };
    FMcpCapabilityPrincipal Principal;
    if (!McpPrequeueGate::FindRequestPrincipal(RequestId, Principal))
    {
        return Refuse(TEXT("SCRIPT_NO_PRINCIPAL"), TEXT("This request reached the editor with no authorized caller, so its steps cannot be authorized."));
    }
    if (!Subsystem.NativeTransport.IsValid())
    {
        return Refuse(TEXT("SCRIPT_UNAVAILABLE"), TEXT("A script's steps are validated by the native MCP gateway, which is off (bEnableNativeMCP)."));
    }
    FString Text, Error, Code;
    TArray<McpGraphCode::FSExpr> Forms;
    Payload->TryGetStringField(TEXT("script"), Text);
    if (!McpGraphCode::ParseScript(Text, Forms, Error) || Forms.Num() == 0)
    {
        return Refuse(TEXT("SCRIPT_PARSE_ERROR"), Error.IsEmpty() ? FString(TEXT("The script holds no statement.")) : Error);
    }
    TSet<FString> Allowed;
    if (!ReadAllowed(Payload, Allowed, Error))
    {
        return Refuse(TEXT("SCRIPT_INVALID"), Error);
    }
    const McpCapabilityPrincipal::FActiveRequestScope ScriptCaller(&Principal);
    if (!SpliceFiles(Forms, Error, Code) || !Check(Forms, Allowed, Error, Code))
    {
        return Refuse(Code, Error);
    }
    double Steps = DefaultSteps;
    double DeadlineMs = DefaultMs;
    Payload->TryGetNumberField(TEXT("maxSteps"), Steps);
    Payload->TryGetNumberField(TEXT("deadlineMs"), DeadlineMs);
    FRunLimits Limits;
    Limits.MaxSteps = static_cast<int32>(FMath::Clamp(Steps, 1.0, static_cast<double>(MaxSteps)));
    // From the start: waiting on a step that answers later is inside it too.
    Limits.DeadlineSeconds = FPlatformTime::Seconds() + FMath::Clamp(DeadlineMs, 100.0, MaxDeadlineMs) / 1000.0;
    const FMcpCapturedResponse Opened = RestorePoint(Subsystem, RequestId, TEXT("begin"));
    if (!Opened.bSuccess)
    {
        return Refuse(Opened.ErrorCode.IsEmpty() ? FString(TEXT("RESTORE_POINT_OPEN")) : Opened.ErrorCode,
                      Opened.Message + TEXT(" A script runs under a restore point of its own, so it can roll back."));
    }
    const TSharedRef<FScriptRun> Run = MakeShared<FScriptRun>(Subsystem, RequestId, Socket, Principal, Allowed, Limits);
    Run->Forms = MoveTemp(Forms);
    Run->Label = TEXT("system_control ") + GetJsonStringField(Payload, TEXT("subAction"), TEXT("run_script"));
    Run->OnDone = MoveTemp(OnDone);
    Run->Trial = MoveTemp(Trial);
    Run->bKeep = GetJsonBoolField(Payload, TEXT("keep"), false);
    Run->LogSince = FMcpLogHistory::Now();
    Pass(Subsystem, Run);
    return true;
}

void Pass(UEngineWireSubsystem& Subsystem, const TSharedRef<FScriptRun>& Run)
{
    const McpContracts::FLogWindow Window(Run->LogSince);
    const bool bRan = Run->Runner.Run(Run->Forms);
    if (Run->Runner.Waiting.IsEmpty())
    {
        Finish(Subsystem, *Run, bRan);
        return;
    }
    Wait(Subsystem, Run); // a step answers later: no reply yet, and the run goes on once it answers
}

void Finish(UEngineWireSubsystem& Subsystem, FScriptRun& Run, const bool bRan)
{
    using namespace ScriptHandlerParts;
    if (!bRan && EndsItsPlay(Subsystem, Run))
    {
        return;
    }
    if (Run.Trial.IsValid())
    {
        FinishTrial(Subsystem, Run, bRan);
        return;
    }
    const FRunner& Runner = Run.Runner;
    const FString& RequestId = Run.RequestId;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    // One that returned what it was asked for lists only the steps that failed: a tenth of its replies was "ok", line after line.
    const TArray<FString> Rows = StepRows(bRan && Runner.Returned.IsValid() ? Runner.Steps.FilterByPredicate([](const FStep& Step) { return !Step.bSuccess; }) : Runner.Steps);
    if (Rows.Num() > 0) { Result->SetArrayField(TEXT("steps"), McpHandlerUtils::ToJsonStringArray(Rows)); }
    if (Runner.Warnings.Num() > 0) { Result->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray(Runner.Warnings)); }
    // Kept as asked, never what lies outside the caller's paths: that goes back whatever was asked.
    const bool bKept = !bRan && Run.bKeep && !McpWriteBarrier::Breached(RequestId);
    if ((bRan || bKept) && Runner.Changed.Num() > 0) { Result->SetArrayField(TEXT("changedPackages"), McpHandlerUtils::ToJsonStringArray(TSet<FString>(Runner.Changed).Array())); }
    if (bKept) // the reply of a call that failed is not told what it changed: as a rule nothing of it is left
    {
        McpValidateDelta::AddWarnings(RequestId, Result);
        McpChangeJournal::AddChangedPackages(RequestId, Result);
    }
    if (bRan)
    {
        RestorePoint(Subsystem, RequestId, TEXT("end"));
        PutReturned(Runner.Returned, *Result);
        // A capability that stopped asking stays in the lists written before: the user is asked for nothing.
        if (!Run.OnDone && Runner.ListedForNothing(Run.Forms))
        {
            Result->SetStringField(TEXT("hint"), TEXT("No step of this script asks for consent: leave destructive out, and the run needs no grant."));
        }
        Subsystem.SendAutomationResponse(Run.Socket, RequestId, true, FString::Printf(TEXT("The script ran %d step(s)."), Runner.Steps.Num()), Result);
        if (Run.OnDone)
        {
            Run.OnDone(true);
        }
        return;
    }
    if (Runner.StepDetail.IsValid())
    {
        Result->SetObjectField(TEXT("stepDetail"), Runner.StepDetail);
    }
    if (const TSharedPtr<FJsonObject> Values = PlainValues(Runner.Bound))
    {
        Result->SetObjectField(TEXT("values"), Values);
    }
    if (Runner.Gathered.Num() > 0)
    {
        Result->SetArrayField(TEXT("gathered"), Runner.Gathered);
    }
    McpEditorCheckpoint::FRunFiles Saved;
    const FMcpCapturedResponse Undone = RestorePoint(Subsystem, RequestId, bKept ? TEXT("status") : TEXT("rollback"), &Saved);
    RestorePoint(Subsystem, RequestId, TEXT("end"));
    const TSharedPtr<FJsonObject>* Cleanup = nullptr;
    const bool bCreated = !bKept && Undone.Result.IsValid() && Undone.Result->TryGetObjectField(TEXT("cleanupCall"), Cleanup) && Cleanup;
    if (bCreated)
    {
        Result->SetObjectField(TEXT("cleanupCall"), *Cleanup);
    }
    // Rolled back only when nothing the script did is left: undo deletes no asset, stops no step still running and may not
    // reach what a step that answered outside any request's brackets made.
    const int32 Left = bKept ? 0 : LeftByRollback(Runner, Undone.Result, Result).Num(); // changed with no undo step: named in notUndone
    const int32 Files = Undone.bSuccess && !bKept ? FilesLeftByRollback(Runner, Saved, Result).Num() : 0; // saved, then undone: named in filesNotUndone
    Result->SetBoolField(TEXT("rolledBack"), !bKept && Undone.bSuccess && !Runner.bDeferred && !Runner.bOutside && !bCreated && Left == 0 && Files == 0);
    Result->SetStringField(TEXT("rollback"), Undone.Message);
    Subsystem.SendAutomationResponse(Run.Socket, RequestId, false, Sentence(Runner.Error) + (Run.PlayEndsBy > 0.0 ? TEXT(" The Play it had started was ended.") : TEXT("")) +
        (bKept ? FString(TEXT(" What its finished steps did was kept, as keep asks.")) : SayRollback(Runner, Undone, bCreated, Left > 0, Files > 0)), Result, Runner.ErrorCode);
    if (Run.OnDone)
    {
        Run.OnDone(false);
    }
}
} // namespace McpScript

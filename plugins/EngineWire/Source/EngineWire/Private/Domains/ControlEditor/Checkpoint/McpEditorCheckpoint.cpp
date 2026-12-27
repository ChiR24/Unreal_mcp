#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"

#include "Core/Requests/McpUndoLedger.h"
#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpointPoints.h"
#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Editor/TransBuffer.h"
#include "Editor/Transactor.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpEditorCheckpoint
{
namespace // inside the module namespace: a unity blob merges files, and these helper names are common
{
// The live steps above the marker, newest first. False when the history was cleared since: the marker is gone, or (a
// point begun on an empty stack) the buffer was reset with live steps in it.
bool StepsSince(const FCheckpoint& Point, const UTransBuffer& Trans, TArray<const FTransaction*>& Out)
{
    for (int32 Index = Trans.GetQueueLength() - Trans.GetUndoCount() - 1; Index >= 0; --Index)
    {
        const FTransaction* Step = Trans.GetTransaction(Index);
        if (!Step || (Point.Marker.IsValid() && Step->GetContext().TransactionId == Point.Marker))
        {
            return !Point.bCleared;
        }
        Out.Add(Step);
    }
    return !Point.Marker.IsValid() && !Point.bCleared;
}

void Refuse(UEngineWireSubsystem* Self, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& RequestId,
            const TCHAR* Code, const FString& Message, const TSharedPtr<FJsonObject>& Details = nullptr)
{
    SendStandardErrorResponse(Self, Socket, RequestId, Code, Message, Details);
}

void OpenCheckpoint(UEngineWireSubsystem* Self, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& RequestId,
           const TSharedPtr<FJsonObject>& Payload, UTransBuffer& Trans, const FString& Run)
{
    const FString Caller = CallerNow();
    if (const FCheckpoint* Open = FindPoint(Caller))
    {
        Refuse(Self, Socket, RequestId, TEXT("RESTORE_POINT_OPEN"),
               FString::Printf(TEXT("The restore point '%s' is open: roll back to it or end it first."), *Open->Label));
        return;
    }
    FCheckpoint& Point = OpenPoint(Caller);
    Point.Run = Run;
    Point.Label = GetJsonStringField(Payload, TEXT("label"), TEXT("restore point"));
    const int32 Live = Trans.GetQueueLength() - Trans.GetUndoCount();
    const FTransaction* Top = Live > 0 ? Trans.GetTransaction(Live - 1) : nullptr;
    Point.Marker = Top ? Top->GetContext().TransactionId : FGuid();
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("label"), Point.Label);
    Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Restore point '%s' opened."), *Point.Label),
                                 Result, FString());
}

void Rollback(UEngineWireSubsystem* Self, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& RequestId,
              const FCheckpoint& Point, const TArray<const FTransaction*>& Steps, const FTransaction* Foreign,
              const bool bIntact, const bool bHeld, const TSharedPtr<FJsonObject>& Result, FRunFiles* Files)
{
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        Refuse(Self, Socket, RequestId, TEXT("PIE_ACTIVE"), TEXT("Stop Play before rolling back: undo does not reach the running game."));
        return;
    }
    if (!bIntact)
    {
        Refuse(Self, Socket, RequestId, TEXT("UNDO_HISTORY_CLEARED"),
               TEXT("The undo history was cleared after the restore point (a Blueprint compile or a level load clears it), so "
                    "undo cannot reach it. Nothing was undone."), Result);
        return;
    }
    if (Foreign && bHeld && StepAccess(Foreign) == EStepAccess::NotCallers)
    {
        // Another caller's step, or the user's: a caller held to paths is told it is there, and nothing of it.
        Refuse(Self, Socket, RequestId, TEXT("USER_STEP_SINCE_RESTORE_POINT"),
               TEXT("A step this caller did not make (another caller's, or the user's) lies since the restore point: rolling "
                    "back would undo it too. Nothing was undone; end the restore point, or roll back once that step is undone."),
               Result);
        return;
    }
    if (Foreign)
    {
        Refuse(Self, Socket, RequestId, TEXT("USER_STEP_SINCE_RESTORE_POINT"),
               FString::Printf(TEXT("'%s' was not made %s: rolling back would undo it too. Nothing was undone; undo it in "
                                    "the editor first, or end the checkpoint."), *Foreign->GetContext().Title.ToString(),
                               Point.Run.IsEmpty() ? TEXT("through this server") : TEXT("by this script (the user or another call made it while the script ran)")), Result);
        return;
    }
    for (const FTransaction* Step : Steps)
    {
        // Judged for the caller as it is now: none of its steps is another's, and none changes what lies outside its paths.
        const EStepAccess Access = StepAccess(Step);
        if (Access != EStepAccess::Allowed)
        {
            Refuse(Self, Socket, RequestId, Access == EStepAccess::NotCallers ? TEXT("USER_STEP_SINCE_RESTORE_POINT") : TEXT("PATH_NOT_PERMITTED"),
                   Access == EStepAccess::NotCallers ? FString(TEXT("A step this caller did not make lies since the restore point. Nothing was undone."))
                   : FString::Printf(TEXT("'%s' also changes objects outside your allowed paths, which are neither named nor counted. Nothing was undone."),
                                     *Step->GetContext().Title.ToString()),
                   Result);
            return;
        }
    }
    if (const FTransaction* const* Enum = Steps.FindByPredicate(&McpStepRestoresEnum))
    {
        Refuse(Self, Socket, RequestId, TEXT("UNDO_WOULD_CRASH"),
               FString::Printf(TEXT("'%s' holds an enum's saved state (the enum editor records one), and undoing it crashes "
                                    "this engine version. Nothing was undone; change the enum back with an edit, or end the "
                                    "checkpoint."),
                               *(*Enum)->GetContext().Title.ToString()), Result);
        return;
    }
    if (const FTransaction* const* Stale = Steps.FindByPredicate([](const FTransaction* Step) { return McpStepWritesDroppedOverride(Step); }))
    {
        Refuse(Self, Socket, RequestId, TEXT("OVERRIDE_DROPPED"),
               FString::Printf(TEXT("'%s' writes a Blueprint's own copy of an inherited component that a compile since has "
                                    "dropped (it no longer differed from the parent's), and undoing it would put back a copy "
                                    "the Blueprint does not use. Nothing was undone; set that component's value again with "
                                    "manage_blueprint set_scs_property, or end the checkpoint."),
                               *(*Stale)->GetContext().Title.ToString()), Result);
        return;
    }
    if (Files) { *Files = Point.Files; }
    const TArray<TWeakObjectPtr<UBlueprint>> Blueprints = StepBlueprints(Steps, Files);
    TArray<TSharedPtr<FJsonValue>> Undone;
    for (const FTransaction* Step : Steps)
    {
        const FString Title = Step->GetContext().Title.ToString();
        if (!GEditor->UndoTransaction())
        {
            break;
        }
        Undone.Add(MakeShared<FJsonValueString>(Title));
    }
    // Undo puts back that a Blueprint was up to date and leaves its class: it still had the components and variables the steps
    // had added, whose names were taken for the next that wanted them (its "A" became "A_1"), and so had the copies placed.
    bool bCompiled = true;
    for (const TWeakObjectPtr<UBlueprint>& Each : Blueprints)
    {
        bCompiled &= McpSafeCompileBlueprint(Each.Get());
    }
    Result->SetArrayField(TEXT("undone"), Undone);
    if (!bCompiled)
    {
        Refuse(Self, Socket, RequestId, TEXT("UNDO_FAILED"), TEXT("A Blueprint could not be recompiled after undo. Check its graph before saving."), Result);
        return;
    }
    const bool bAll = Undone.Num() == Steps.Num();
    Self->SendAutomationResponse(Socket, RequestId, bAll,
        FString::Printf(TEXT("Undid %d of %d step(s) back to restore point '%s'. Assets created since stay until deleted%s."), Undone.Num(), Steps.Num(), *Point.Label,
                        Point.Run.IsEmpty() ? TEXT("; saved files keep what was saved") : TEXT("")), // a script saves again what it took back whole
        Result, bAll ? FString() : FString(TEXT("UNDO_FAILED")));
}
} // namespace

bool Handle(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Run, FRunFiles* Files)
{
    const FString Op = GetJsonStringField(Payload, TEXT("op"), TEXT("status")).ToLower();
    UTransBuffer* Trans = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
    if (!Trans)
    {
        Refuse(Self, Socket, RequestId, TEXT("UNDO_UNAVAILABLE"), TEXT("The editor has no undo buffer."));
        return true;
    }
    const FString Caller = CallerNow();
    const bool bHeld = HeldNow();
    FCheckpoint* Point = FindPoint(Caller);
    // A script waiting on a step that answers later keeps its own point open until it answers: no other call takes it,
    // and no other script (any caller's) begins, since its steps in the one history would stand in the way of that rollback.
    if ((Point && !Point->Run.IsEmpty() && Point->Run != Run && Op != TEXT("status")) ||
        (Op == TEXT("begin") && !Run.IsEmpty() && OtherScriptRunning(Run)))
    {
        Refuse(Self, Socket, RequestId, TEXT("RESTORE_POINT_OPEN"), TEXT("A script is running under a restore point of its own "
               "(it waits on a step that answers later): send this again once that script has answered."));
        return true;
    }
    if (Op == TEXT("begin"))
    {
        OpenCheckpoint(Self, Socket, RequestId, Payload, *Trans, Run);
        return true;
    }
    if (Op != TEXT("status") && Op != TEXT("rollback") && Op != TEXT("end"))
    {
        Refuse(Self, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
               FString::Printf(TEXT("Unknown op '%s': begin, status, rollback or end."), *Op));
        return true;
    }
    if (!Point)
    {
        Refuse(Self, Socket, RequestId, TEXT("NO_RESTORE_POINT"), TEXT("No restore point is open: op begin opens one."));
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("label"), Point->Label);
    if (Op == TEXT("end"))
    {
        ClosePoint(Caller);
        Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Restore point closed; nothing was undone."), Result, FString());
        return true;
    }
    TArray<const FTransaction*> Steps;
    const bool bIntact = StepsSince(*Point, *Trans, Steps);
    TArray<TSharedPtr<FJsonValue>> Rows;
    const FTransaction* Foreign = nullptr;
    bool bOthers = false;
    for (const FTransaction* Step : Steps)
    {
        const FGuid Id = Step->GetContext().TransactionId;
        // A held caller's list holds its own steps only: of another's it learns that one is there (stepsByOthers).
        const bool bNotMine = bHeld && StepAccess(Step) == EStepAccess::NotCallers;
        bOthers |= bNotMine;
        if (!bNotMine)
        {
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("title"), Step->GetContext().Title.ToString());
            Row->SetBoolField(TEXT("byMcp"), McpUndoLedger::IsMcpStep(Id));
            Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        // A script's own point undoes only its steps: one another call made while it waited is in the way, as a user's.
        Foreign = (Foreign || (!bNotMine && McpUndoLedger::IsStepOf(Id, Point->Run))) ? Foreign : Step;
    }
    Result->SetArrayField(TEXT("steps"), Rows);
    if (bHeld)
    {
        Result->SetBoolField(TEXT("stepsByOthers"), bOthers);
    }
    Result->SetBoolField(TEXT("historyIntact"), bIntact);
    Result->SetArrayField(TEXT("assetsCreated"), McpHandlerUtils::ToJsonStringArray(Shown(Point->Added)));
    Result->SetArrayField(TEXT("assetsRemoved"), McpHandlerUtils::ToJsonStringArray(Shown(Point->Removed)));
    Result->SetArrayField(TEXT("packagesSaved"), McpHandlerUtils::ToJsonStringArray(Shown(Point->Saved)));
    // Undo deletes no asset: the call that removes what calls through this server created since, ready to send (it asks
    // for consent). Only theirs: an asset the user made is listed in assetsCreated and never offered for deletion. A held
    // caller is offered only what its own calls made; a script, only what its own run made (never another script's).
    TArray<FString> Made;
    for (const TPair<FString, FString>& Each : Point->AddedByMcp)
    {
        if (!bHeld || Each.Value == Caller)
        {
            Made.Add(Each.Key);
        }
    }
    const TArray<FString>& Removed = Point->Removed;
    const TArray<FString> Created = Shown(Point->Run.IsEmpty() ? Made : Point->AddedByRun).FilterByPredicate([&Removed](const FString& Path) { return !Removed.Contains(Path); });
    if (Created.Num() > 0)
    {
        TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
        Params->SetArrayField(TEXT("assetPaths"), McpHandlerUtils::ToJsonStringArray(Created));
        Params->SetBoolField(TEXT("fixupRedirectors"), false);
        TSharedPtr<FJsonObject> Cleanup = McpHandlerUtils::MakeExecuteCall(TEXT("manage_asset"), TEXT("bulk_delete"), Params);
        Result->SetObjectField(TEXT("cleanupCall"), Cleanup);
    }
    // A script's own point: which of those its own steps made (a recipe's trial run deletes exactly these).
    if (!Point->Run.IsEmpty())
    {
        Result->SetArrayField(TEXT("assetsCreatedByRun"), McpHandlerUtils::ToJsonStringArray(
            Point->AddedByRun.FilterByPredicate([&Removed](const FString& Path) { return !Removed.Contains(Path); })));
    }
    if (Op == TEXT("rollback"))
    {
        Rollback(Self, Socket, RequestId, *Point, Steps, Foreign, bIntact, bHeld, Result, Files);
        return true;
    }
    Self->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%d undo step(s) since restore point '%s'."), Rows.Num(), *Point->Label), Result, FString());
    return true;
}

void Shutdown()
{
    CloseAllPoints();
}
} // namespace McpEditorCheckpoint

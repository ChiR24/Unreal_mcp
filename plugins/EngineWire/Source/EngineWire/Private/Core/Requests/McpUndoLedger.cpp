#include "Core/Requests/McpUndoLedger.h"

#include "Core/Requests/McpInflightLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Editor/Transactor.h"
#include "Misc/ITransaction.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpUndoLedger
{
namespace // inside the module namespace: a unity blob merges files, and these helper names are common
{
struct FStep
{
    FGuid Id;
    FString Title;
    bool bDropped = false; // recorded no change (or only play-world objects): the buffer pops it as it closes
};

FString GRequestId;
FString GCaller; // the request's caller (McpCapabilityPrincipal::CallOwner), "" for none on record
bool GRecording = false;
TArray<FStep> GSteps;
FGuid GTopAtBegin; // the live step on top when the request began; gone afterwards = the history was cleared
TWeakObjectPtr<UTransBuffer> GBound;
FDelegateHandle GStateHandle;
// Every step a request through this server left that the buffer still holds (to undo or to redo), which request left it
// and whose call that was: what a restore point may undo (a script's own point, only that script's; a caller held to
// paths, only its own). A step leaves with its entry once the buffer drops it (a reset, its memory cap, a discarded redo).
constexpr int32 PruneOwnersAt = 4096;
int32 GPruneAt = PruneOwnersAt;
TMap<FGuid, TPair<FString, FString>> GOwners; // the request (Key), and its caller (Value)
TFunction<void()> GHeld; // the request's reply, sent inside its handler's open transaction, waiting for it to close
bool GFlushing = false;
bool GHoldAll = false; // HoldUntilReturn: every reply of the request waits for Flush
// Each request that answers in a later bracket (a script waiting on a step, a build waiting on its proof), and the top it
// began at: that bracket goes on from there, so its reply counts every step the request left. Several wait at once.
struct FParked
{
    FString RequestId;
    FGuid Top;
};
TArray<FParked> GParked;
constexpr int32 PruneParkedAt = 64; // past this many, those whose call answered without coming back (cancelled) go

// The caller the gate keeps for the request (a script's step is kept under its own id, as its script's caller), else the
// one being served: a request an editor test runs in-process is kept by no gate.
FString CallerOf(const FString& RequestId)
{
    FMcpCapabilityPrincipal Found;
    const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
    return McpPrequeueGate::FindRequestPrincipal(RequestId, Found) ? McpCapabilityPrincipal::CallOwner(Found)
           : Active                                                ? McpCapabilityPrincipal::CallOwner(*Active)
                                                                   : FString();
}

UTransBuffer* Buffer()
{
    return GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
}

FGuid IdAt(const UTransBuffer& Trans, const int32 Index)
{
    const FTransaction* Transaction = Trans.GetTransaction(Index);
    return Transaction ? Transaction->GetContext().TransactionId : FGuid();
}

void OnTransactionState(const FTransactionContext& Context, const ETransactionStateEventType Event)
{
    UTransBuffer* Trans = GBound.Get();
    if (!GRecording || !Trans || Event != ETransactionStateEventType::TransactionFinalized)
    {
        return;
    }
    // Broadcast with the closing transaction on top, before End pops a transient one, so the verdict is known here.
    FStep Step;
    Step.Id = Context.TransactionId;
    Step.Title = Context.Title.ToString();
    const FTransaction* Top = Trans->GetQueueLength() > 0 ? Trans->GetTransaction(Trans->GetQueueLength() - 1) : nullptr;
    Step.bDropped = Top && Top->GetContext().TransactionId == Context.TransactionId && Top->IsTransient();
    GSteps.Add(MoveTemp(Step));
}

bool InBuffer(const UTransBuffer& Trans, const FGuid& Id)
{
    for (int32 Index = Trans.GetQueueLength() - 1; Index >= 0; --Index) if (IdAt(Trans, Index) == Id) return true;
    return false;
}

// Kept: the titles of the steps the request left on the stack, newest first.
void WriteBlock(const TSharedPtr<FJsonObject>& Result, const TArray<FString>& Kept, const bool bCleared)
{
    TSharedPtr<FJsonObject> Undo = MakeShared<FJsonObject>();
    Undo->SetBoolField(TEXT("undoable"), Kept.Num() > 0);
    if (Kept.Num() > 0)
    {
        Undo->SetStringField(TEXT("transactionScope"), Kept[0]); // one undo takes all of them back: a count of them was read as how often to call it
    }
    else if (bCleared)
    {
        Undo->SetStringField(TEXT("reasonCode"), TEXT("UNDO_HISTORY_CLEARED"));
        Undo->SetStringField(TEXT("reason"), TEXT("Something this call ran (a Blueprint compile, a level load) cleared the "
            "editor's undo history, so undo cannot go back to before it."));
    }
    else if (McpHandlerUtils::IsPlaySessionRunning())
    {
        // The running game's objects are transient, so a transaction keeps none of them: an agent took the change as
        // made in the level and lost it when Play stopped.
        Undo->SetStringField(TEXT("reasonCode"), TEXT("PLAY_WORLD_ONLY"));
        Undo->SetStringField(TEXT("reason"), TEXT("Play is running and the editor kept no undo step for this call: it "
            "changed only the running game (or nothing), which nothing saves or undoes and which ends when Play stops."));
    }
    else
    {
        Undo->SetStringField(TEXT("reasonCode"), TEXT("NOTHING_CHANGED"));
        Undo->SetStringField(TEXT("reason"), TEXT("The editor kept no undo step for this call: what it set matched what "
            "was there, or it changed only the running game."));
    }
    Result->SetObjectField(TEXT("undo"), Undo);
}
} // namespace

void Begin(const FString& RequestId)
{
    End();
    UTransBuffer* Trans = Buffer();
    GRequestId = RequestId;
    GCaller = CallerOf(RequestId);
    GSteps.Reset();
    GBound = Trans;
    // The top live step: an undone one above it is discarded by the next transaction, which is no clearing.
    const int32 Live = Trans ? Trans->GetQueueLength() - Trans->GetUndoCount() : 0;
    GTopAtBegin = Live > 0 ? IdAt(*Trans, Live - 1) : FGuid();
    const auto Mine = [&RequestId](const FParked& Each) { return Each.RequestId.Equals(RequestId, ESearchCase::CaseSensitive); };
    if (const int32 At = GParked.IndexOfByPredicate(Mine); At != INDEX_NONE)
    {
        GTopAtBegin = GParked[At].Top; // a later bracket of a request that waited: it began where its first did
        GParked.RemoveAt(At);
    }
    if (Trans)
    {
        GStateHandle = Trans->OnTransactionStateChanged().AddStatic(&OnTransactionState);
        GRecording = true;
    }
}

void End()
{
    if (UTransBuffer* Trans = GBound.Get(); Trans && GStateHandle.IsValid())
    {
        Trans->OnTransactionStateChanged().Remove(GStateHandle);
        for (const FStep& Step : GSteps)
        {
            if (!Step.bDropped) GOwners.FindOrAdd(Step.Id, {GRequestId, GCaller}); // the first request to leave it keeps it
        }
        if (GOwners.Num() > GPruneAt)
        {
            TSet<FGuid> Held;
            for (int32 Index = 0; Index < Trans->GetQueueLength(); ++Index) Held.Add(IdAt(*Trans, Index));
            for (auto It = GOwners.CreateIterator(); It; ++It) if (!Held.Contains(It->Key)) It.RemoveCurrent();
            GPruneAt = FMath::Max(PruneOwnersAt, GOwners.Num() * 2); // a buffer holding more of them is read only as it doubles
        }
    }
    GStateHandle.Reset();
    GRecording = false;
    GHoldAll = false;
}

void HoldUntilReturn()
{
    GHoldAll = GRecording;
}

bool IsMcpStep(const FGuid& TransactionId)
{
    // Or a step the request still running left: a script rolls its own steps back before its request ends.
    return GOwners.Contains(TransactionId) ||
           (GRecording && GSteps.ContainsByPredicate([&TransactionId](const FStep& Step)
                                                     { return !Step.bDropped && Step.Id == TransactionId; }));
}

bool IsStepOf(const FGuid& TransactionId, const FString& RequestId)
{
    if (RequestId.IsEmpty()) return IsMcpStep(TransactionId);
    const TPair<FString, FString>* Owner = GOwners.Find(TransactionId);
    const FString By = Owner ? Owner->Key : IsMcpStep(TransactionId) ? GRequestId : FString(); // recording now: this request's
    return By.Equals(RequestId, ESearchCase::CaseSensitive) || By.StartsWith(RequestId + TEXT("#"), ESearchCase::CaseSensitive);
}

bool IsCallersStep(const FGuid& TransactionId, const FString& Caller)
{
    const TPair<FString, FString>* Owner = GOwners.Find(TransactionId);
    const FString By = Owner ? Owner->Value : IsMcpStep(TransactionId) ? GCaller : FString(); // recording now: this request's
    return !Caller.IsEmpty() && By.Equals(Caller, ESearchCase::CaseSensitive);
}

FString CallOf(const FGuid& TransactionId)
{
    const FString Call = GOwners.FindRef(TransactionId).Key;
    int32 Mark = INDEX_NONE;
    return Call.FindChar(TEXT('#'), Mark) ? Call.Left(Mark) : Call;
}

bool IsBracketStep(const FGuid& TransactionId, const FString& RequestId)
{
    return GRecording && GRequestId.Equals(RequestId, ESearchCase::CaseSensitive) &&
           GSteps.ContainsByPredicate([&TransactionId](const FStep& Step) { return !Step.bDropped && Step.Id == TransactionId; });
}

void Park(const FString& RequestId)
{
    // Once per bracket: the dispatch parks a request still waiting, and a handler may have parked it already.
    const auto Mine = [&RequestId](const FParked& Each) { return Each.RequestId.Equals(RequestId, ESearchCase::CaseSensitive); };
    if (GRecording && GRequestId.Equals(RequestId, ESearchCase::CaseSensitive) && !GParked.ContainsByPredicate(Mine))
    {
        if (GParked.Num() >= PruneParkedAt)
        {
            GParked.RemoveAll([](const FParked& Each) { return !FMcpInflightLedger::Get().IsOpen(Each.RequestId); });
        }
        GParked.Add({RequestId, GTopAtBegin});
    }
}

bool Hold(const FString& RequestId, TFunction<void()> Send)
{
    UTransBuffer* Trans = IsInGameThread() ? GBound.Get() : nullptr;
    if (!Trans || !GRecording || GFlushing || RequestId != GRequestId || (!Trans->IsActive() && !GHoldAll))
    {
        return false;
    }
    if (!GHeld) // a second reply to the same request is dropped, as the first one sent would have won
    {
        GHeld = MoveTemp(Send);
    }
    return true;
}

void Flush()
{
    if (!GHeld) return;
    TFunction<void()> Send = MoveTemp(GHeld);
    GHeld = nullptr;
    TGuardValue<bool> Flushing(GFlushing, true);
    Send();
}

bool Describe(const FString& RequestId, const TSharedPtr<FJsonObject>& Result)
{
    UTransBuffer* Trans = GBound.Get();
    // A transaction still open records until it closes, and a reply sent after its handler returned (deferred) is
    // past End, unless it runs inside RunLatentReply: what such a call leaves on the stack is not known here.
    if (!GRecording || !Trans || !Result.IsValid() || RequestId != GRequestId || Trans->IsActive())
    {
        return false;
    }
    // The live steps above where the request began that it left, newest first: in this bracket, in one before it (a
    // script that waited on a step answers in a later bracket, Park) or in a step of it that answered later.
    TArray<FString> Kept;
    for (int32 Index = Trans->GetQueueLength() - Trans->GetUndoCount() - 1; Index >= 0; --Index)
    {
        const FTransaction* Step = Trans->GetTransaction(Index);
        if (!Step || (GTopAtBegin.IsValid() && Step->GetContext().TransactionId == GTopAtBegin))
        {
            break;
        }
        if (IsStepOf(Step->GetContext().TransactionId, RequestId))
        {
            Kept.Add(Step->GetContext().Title.ToString());
        }
    }
    bool bCleared = GTopAtBegin.IsValid() && !InBuffer(*Trans, GTopAtBegin);
    for (const FStep& Step : GSteps)
    {
        bCleared |= !Step.bDropped && !InBuffer(*Trans, Step.Id); // kept when it closed, gone now (an undone one is still in it)
    }
    const TSharedPtr<FJsonObject>* Own = nullptr;
    if (Result->TryGetObjectField(TEXT("undo"), Own) && Own)
    {
        bool bClaimed = false;
        // The handler's word stands unless it names a step the stack does not hold.
        if (!(*Own)->TryGetBoolField(TEXT("undoable"), bClaimed) || !bClaimed || Kept.Num() > 0)
        {
            return true;
        }
    }
    else if (Kept.Num() == 0 && !bCleared)
    {
        // Nothing recorded and nothing claimed: the caller says so when the request changed assets. Not of an undo, a
        // redo or a rollback, which leaves the history at another step: what it changed is the history's own to take
        // back, and its reply said "changed assets outside any undo step: undo would revert the call before it".
        const int32 Live = Trans->GetQueueLength() - Trans->GetUndoCount();
        return (Live > 0 ? IdAt(*Trans, Live - 1) : FGuid()) == GTopAtBegin;
    }
    WriteBlock(Result, Kept, bCleared);
    return true;
}
} // namespace McpUndoLedger

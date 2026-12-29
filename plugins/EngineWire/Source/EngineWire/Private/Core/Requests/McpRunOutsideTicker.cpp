#include "EngineWireSubsystem.h"

#include "Core/Journal/McpChangeJournal.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Requests/McpInflightLedger.h"
#include "Core/Requests/McpLateReply.h"
#include "Core/Requests/McpSaveValidationScope.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"
#include "Domains/Log/McpLogWords.h"

#include "Editor.h"
#include "TimerManager.h"
#include "UObject/WeakObjectPtrTemplates.h"

// Every handler runs inside this subsystem's core ticker callback. An engine wait that ticks the core ticker itself (the
// material baker forcing mips in before a glTF bake) then runs a second FTSTicker::Tick inside the first, which walks
// ticker elements the outer tick has already moved from and asserts (IsValid in SharedPointer.h). The editor's timer
// manager ticks in UEditorEngine::Tick, outside the core ticker, so the work runs there on the next editor tick; the
// drain guard keeps the ticks such a wait pumps from dispatching another request in the middle of it.
void UEngineWireSubsystem::RunOutsideTicker(const FString &RequestId, const FString &Action, TFunction<void()> Work) {
  if (!GEditor) {
    RunLatentReply(RequestId, Action, Work);
    return;
  }
  const TWeakObjectPtr<UEngineWireSubsystem> Weak(this);
  GEditor->GetTimerManager()->SetTimerForNextTick([Weak, RequestId, Action, Work = MoveTemp(Work)]() {
    if (UEngineWireSubsystem *Self = Weak.Get()) {
      TGuardValue<bool> Drain(Self->QueueFairness.bDraining, true);
      Self->RunLatentReply(RequestId, Action, Work);
    }
  });
}

void UEngineWireSubsystem::RunLatentReply(const FString &RequestId, const FString &Action, TFunction<void()> Work) {
  if (bProcessingAutomationRequest) {
    const FString &Open = McpChangeJournal::JournalState().RequestId;
    // Its script's: a step the open request runs, as the server recorded it (McpPrequeueGate::RememberStepPrincipal),
    // never as its id reads.
    if (!GEditor || RequestId.Equals(Open, ESearchCase::CaseSensitive) || McpPrequeueGate::IsStepRequest(RequestId, Open)) {
      Work(); // inside its own dispatch (or its script's): those brackets are open, and opening them again would end them
      return;
    }
    // Inside another request's dispatch (an engine wait in it ran this continuation): its principal, undo ledger,
    // journal and agent are that request's, so this work runs on the editor's next tick, in brackets of its own.
    RunOutsideTicker(RequestId, Action, MoveTemp(Work));
    return;
  }
  // The caller's principal, as for a dispatch: the save and property sinks hold a latent edit to its paths too.
  FMcpCapabilityPrincipal Caller;
  const bool bKnownCaller = McpPrequeueGate::FindRequestPrincipal(RequestId, Caller);
  const McpCapabilityPrincipal::FActiveRequestScope CallerScope(bKnownCaller ? &Caller : nullptr);
  const McpLogWords::FScope SuppliedWords(RequestId); // the words its request supplied, by which no line is judged
  const FMcpSaveValidationScope SaveValidation;
  // As for a dispatch: a dialog the edit raises answers its default instead of blocking the game thread, and no progress
  // window is put up.
  TGuardValue<bool> UnattendedScriptGuard(GIsRunningUnattendedScript, true), NoProgressWindows(GIsSilent, true);
  bProcessingAutomationRequest = true;
  BeginErrorCapture();
  ReturnHeldWarnings(RequestId);
  McpChangeWatch::Begin(RequestId);
  McpUndoLedger::Begin(RequestId);
  McpChangeJournal::BeginRequest(RequestId, Action);
  EngineWire::SetInFlightAction(RequestId, Action); // an import held the editor for minutes, and a call that waited was told of a Play
  {
    // As for a dispatch: judged whole before its reply goes, and the watch ends before the reply is sent (Flush), so the
    // reply knows whether this work was given the level open in the editor (McpWriteBarrier::ExplainWithheld).
    const McpWriteBarrier::FScope WriteBarrier(RequestId);
    Work();
  }
  McpUndoLedger::Flush();
  // Not replied by now: what it changed outside its caller's paths is undone at once, its steps still on top (McpWriteBarrier).
  McpWriteBarrier::SettleBracket(RequestId);
  if (FMcpInflightLedger::Get().IsOpen(RequestId)) {
    HoldCapturedWarnings(RequestId); // still waiting: for a later step
    McpUndoLedger::Park(RequestId);   // and its reply, in a later bracket, counts the steps this one left
  }
  EndErrorCapture();
  McpChangeWatch::End();
  McpUndoLedger::End();
  McpChangeJournal::EndRequest();
  EngineWire::SetInFlightAction(FString(), FString());
  bProcessingAutomationRequest = false;
}

void McpKeepForLaterReply(const FString &RequestId, const TSharedPtr<FJsonObject> &Result) {
  McpChangeWatch::AddWarnings(RequestId, Result);
  McpChangeJournal::AddChangedPackages(RequestId, Result);
}

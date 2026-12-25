// Restarts the editor process.
//
// enable_plugin, disable_plugin and several project settings all answer
// "restart the editor for it to take effect", and until now nothing could.
// An automated pipeline hit a wall there that only a human could clear: the
// tool could change the project and then had to stop and ask someone to
// close and reopen the editor. FUnrealEdMisc::RestartEditor relaunches with
// the same project and command line, so the bridge comes back on its own
// port and the caller simply reconnects.
//
// Two things make this safe to drive remotely.
//
// Unsaved packages are REFUSED by default. A restart discards them silently
// and "the editor restarted" reads identically whether or not an hour of
// work went with it, so the caller has to say which it wants: save first
// with control_editor.save_all, or pass discardUnsaved to accept the loss.
// The refusal names the packages, because a count alone does not tell you
// whether it is a scratch asset or the level.
//
// And the response is sent BEFORE the restart is requested. The restart
// tears down the WebSocket, so a caller that restarted first would never
// learn whether its own call was even accepted -- it would look identical to
// a crash. The delay gives the socket time to flush the receipt.
//
// relaunch false closes the editor instead, under the same unsaved-package
// gate: an idle editor can be shut down without a window click.

#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Core/Security/McpPrequeueGate.h"

#include "Containers/Ticker.h"
#include "Safety/McpSafeOperationsRenderGuard.h"
#include "UnrealEdMisc.h"
#include "Core/Journal/McpChangeJournal.h"

namespace McpDelayedExit
{
struct FApproval
{
  TSet<TWeakObjectPtr<UPackage>> Packages;
  uint64 Revision = McpChangeJournal::LatestSeq();
  TSharedRef<bool> Edited = MakeShared<bool>(false);
  FDelegateHandle Watch() const {
    return UPackage::PackageMarkedDirtyEvent.AddLambda([Flag = Edited, Approved = Packages](UPackage* Package, bool) {
      if (Approved.Contains(Package)) *Flag = true;
    });
  }
  bool Current(const TArray<UPackage*>& Dirty) const {
    if (*Edited || McpMovieRenderRunning() || Revision != McpChangeJournal::LatestSeq()) return false;
    for (UPackage* Package : Dirty) if (!Package || !Packages.Contains(Package)) return false;
    return true;
  }
};
}

bool UEngineWireSubsystem::HandleControlEditorRestart(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  TArray<UPackage *> DirtyWorldPackages;
  TArray<UPackage *> DirtyContentPackages;
  FEditorFileUtils::GetDirtyWorldPackages(DirtyWorldPackages);
  FEditorFileUtils::GetDirtyContentPackages(DirtyContentPackages);

  TArray<FString> DirtyNames;
  for (const UPackage *Package : DirtyWorldPackages) {
    if (Package) {
      DirtyNames.Add(Package->GetPathName());
    }
  }
  for (const UPackage *Package : DirtyContentPackages) {
    if (Package) {
      DirtyNames.Add(Package->GetPathName());
    }
  }

  const bool bRelaunch = GetJsonBoolField(Payload, TEXT("relaunch"), true);
  const bool bDiscardUnsaved =
      GetJsonBoolField(Payload, TEXT("discardUnsaved"), false);
  const bool bBlockedByUnsaved = DirtyNames.Num() > 0 && !bDiscardUnsaved;
  // A restart answered "requested" while a render went on writing frames, and cut it off.
  if (McpMovieRenderRunning() && !GetJsonBoolField(Payload, TEXT("validateOnly"), false)) {
    McpPrequeueGate::RefundUnchangedConsent(RequestId); // refused before anything: the grant is issued again
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("RENDER_IN_PROGRESS"), McpMovieRenderRunningMessage(), nullptr);
    return true;
  }

  TArray<TSharedPtr<FJsonValue>> NameValues = McpHandlerUtils::ToJsonStringArray(DirtyNames);

  double DelaySeconds = GetJsonNumberField(Payload, TEXT("delaySeconds"), 1.0);
  DelaySeconds = FMath::Clamp(DelaySeconds, 0.1, 30.0);

  // validateOnly answers "would a restart go through right now, and what
  // would it cost?" without performing one. A pipeline needs that: the only
  // other way to discover that a restart is blocked is to attempt one, and a
  // capability whose every successful call ends the session cannot be
  // exercised by a test suite at all.
  if (GetJsonBoolField(Payload, TEXT("validateOnly"), false)) {
    TSharedPtr<FJsonObject> Preview = McpHandlerUtils::CreateResultObject();
    Preview->SetBoolField(TEXT("restarting"), false);
    Preview->SetBoolField(TEXT("validateOnly"), true);
    Preview->SetBoolField(TEXT("wouldRestart"), !bBlockedByUnsaved && !McpMovieRenderRunning());
    Preview->SetBoolField(TEXT("renderRunning"), McpMovieRenderRunning());
    Preview->SetArrayField(TEXT("unsavedPackages"), NameValues);
    Preview->SetNumberField(TEXT("unsavedCount"), DirtyNames.Num());
    Preview->SetNumberField(TEXT("delaySeconds"), DelaySeconds);
    Preview->SetStringField(TEXT("projectPath"), FPaths::GetProjectFilePath());
    // A running render refuses the restart as well, and the message said it would proceed beside wouldRestart false.
    const TCHAR *Verdict = McpMovieRenderRunning()
        ? (bRelaunch ? TEXT("Restart would be refused: a Movie Render Queue render is running.") : TEXT("Closing the editor would be refused: a Movie Render Queue render is running."))
        : bBlockedByUnsaved
            ? (bRelaunch ? TEXT("Restart would be refused: unsaved packages would be lost.") : TEXT("Closing the editor would be refused: unsaved packages would be lost."))
            : (bRelaunch ? TEXT("Restart would proceed.") : TEXT("Closing the editor would proceed."));
    SendAutomationResponse(Socket, RequestId, true, Verdict, Preview, FString());
    return true;
  }

  if (bBlockedByUnsaved) {
    TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
    Details->SetArrayField(TEXT("unsavedPackages"), NameValues);
    Details->SetNumberField(TEXT("unsavedCount"), DirtyNames.Num());
    // Nothing closed or restarted: the grant is issued again, so the retry with discardUnsaved needs no new describe.
    McpPrequeueGate::RefundUnchangedConsent(RequestId);
    SendStandardErrorResponse(
        this, Socket, RequestId, TEXT("UNSAVED_CHANGES"),
        FString::Printf(
            TEXT("%d package(s) have unsaved changes that %s would "
                 "discard. Save them with control_editor.save_all, or pass "
                 "discardUnsaved to go ahead anyway."),
            DirtyNames.Num(), bRelaunch ? TEXT("a restart") : TEXT("closing the editor")),
        Details);
    return true;
  }

  McpDelayedExit::FApproval Approval;
  if (bDiscardUnsaved) {
    for (UPackage* Package : DirtyWorldPackages) Approval.Packages.Add(Package);
    for (UPackage* Package : DirtyContentPackages) Approval.Packages.Add(Package);
  }
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetBoolField(TEXT("restarting"), bRelaunch);
  Resp->SetBoolField(TEXT("closing"), !bRelaunch);
  Resp->SetNumberField(TEXT("delaySeconds"), DelaySeconds);
  Resp->SetBoolField(TEXT("scheduled"), true);
  Resp->SetNumberField(TEXT("pendingDiscardCount"), bRelaunch ? 0 : Approval.Packages.Num());
  const FDelegateHandle Watch = Approval.Watch();
  Resp->SetStringField(TEXT("projectPath"), FPaths::GetProjectFilePath());
  SendAutomationResponse(
      Socket, RequestId, true,
      bRelaunch
          ? TEXT("Editor restart requested; the bridge will drop and come back on "
                 "the same port once the editor has relaunched.")
          : TEXT("Editor close requested; the bridge will drop and stay down."),
      Resp, FString());

  // Requested off a ticker rather than inline so the receipt above reaches the
  // socket first. bWarn is false because the unsaved-package gate above has
  // already made that decision explicitly -- leaving it true would raise a
  // modal dialog that no remote caller can answer.
  FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda([bRelaunch, bDiscardUnsaved, Approval, Watch](float) {
        UPackage::PackageMarkedDirtyEvent.Remove(Watch);
        TArray<UPackage *> Dirty, Content;
        FEditorFileUtils::GetDirtyWorldPackages(Dirty);
        FEditorFileUtils::GetDirtyContentPackages(Content);
        Dirty.Append(Content);
        if (!GEditor || !Approval.Current(Dirty)) {
          UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Cancelled scheduled editor exit: editor state changed."));
          return false;
        }
        if (bRelaunch) {
          FUnrealEdMisc::Get().RestartEditor(/*bWarn=*/false);
        } else {
          if (bDiscardUnsaved) {
            for (UPackage *Package : Dirty) Package->SetDirtyFlag(false);
          }
          GEditor->CloseEditor(); // ends PIE first, then requests engine exit
        }
        return false;
      }),
      static_cast<float>(DelaySeconds));
  return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveDelayedExit, "EngineWire.Preservation.DelayedExit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveDelayedExit::RunTest(const FString&)
{
    McpDelayedExit::FApproval Scope;
    UPackage* Package = McpCreatePackageOrNull(TEXT("/Temp/McpExit_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!TestNotNull(TEXT("temporary package"), Package)) return false;
    Scope.Packages.Add(Package);
    TestFalse(TEXT("a new package cancels exit"), Scope.Current({Package, GetTransientPackage()}));
    const FDelegateHandle Watch = Scope.Watch();
    Package->SetDirtyFlag(true);
    Package->MarkPackageDirty();
    UPackage::PackageMarkedDirtyEvent.Remove(Watch);
    TestTrue(TEXT("subsequent marks invalidate prior approval"), *Scope.Edited);
    *Scope.Edited = false;
    ++Scope.Revision;
    TestFalse(TEXT("a new edit of the same package cancels exit"), Scope.Current({Package}));
    Package->SetDirtyFlag(false);
    Package->MarkAsGarbage();
    return true;
}
#endif

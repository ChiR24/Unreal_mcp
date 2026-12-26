#include "EngineWireSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "McpConnectionManager.h"
#include "Transport/WebSocket/McpBridgeWebSocket.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpAutomationShutdownCancellationTest,
    "EngineWire.Core.RequestQueue.ShutdownCancellation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAutomationShutdownCancellationTest::RunTest(
    const FString &Parameters) {
  (void)Parameters;
  UEngineWireSubsystem *Subsystem =
      NewObject<UEngineWireSubsystem>();
  int32 DispatchCount = 0;
  bool bCancellationCalled = false;
  TestTrue(
      TEXT("test handler registered"),
      Subsystem->RegisterHandler(
          TEXT("shutdown_cancellation_test"),
          [&DispatchCount](
              const FString &, const FString &,
              const TSharedPtr<FJsonObject> &,
              TSharedPtr<FMcpBridgeWebSocket>) {
            ++DispatchCount;
            return true;
          }));
  TestEqual(
      TEXT("queued request accepted"),
      Subsystem->QueueAutomationRequest(
          TEXT("queued-shutdown-request"),
          TEXT("shutdown_cancellation_test"),
          MakeShared<FJsonObject>(), nullptr),
      EAutomationQueueRejection::None);
  TestTrue(
      TEXT("asynchronous cancellation registered"),
      Subsystem->RegisterAutomationRequestCancellation(
          TEXT("async-shutdown-request"),
          [&bCancellationCalled]() { bCancellationCalled = true; }));

  Subsystem->StopAcceptingAutomationRequests();
  TestEqual(
      TEXT("late request admission is rejected"),
      Subsystem->QueueAutomationRequest(
          TEXT("late-shutdown-request"),
          TEXT("shutdown_cancellation_test"),
          MakeShared<FJsonObject>(), nullptr),
      EAutomationQueueRejection::NotAccepting);
  TestTrue(TEXT("shutdown cancellation finds outstanding work"),
           Subsystem->CancelAllAutomationRequests());
  Subsystem->ProcessPendingAutomationRequests();

  TestEqual(TEXT("queued request is not dispatched"), DispatchCount, 0);
  TestTrue(TEXT("asynchronous cancellation callback runs"),
           bCancellationCalled);
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpCancelScopeTest,
    "EngineWire.Core.ConnectionManager.CancelScope",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpCancelScopeTest::RunTest(const FString &Parameters) {
  AddExpectedError(TEXT("cancel_request received before bridge_hello handshake"), EAutomationExpectedErrorFlags::Contains, 0); // the cancel before the handshake is logged
  AddExpectedError(TEXT("cancel_request rejected"), EAutomationExpectedErrorFlags::Contains, 0); // each refused cancel is logged
  (void)Parameters;
  FMcpConnectionManager Manager;

  TSharedPtr<FMcpBridgeWebSocket> Owner = MakeShared<FMcpBridgeWebSocket>(0);
  TSharedPtr<FMcpBridgeWebSocket> Intruder = MakeShared<FMcpBridgeWebSocket>(0);

  // Record req-1 as owned by Owner and authenticate both sockets so the
  // bridge_hello handshake gate passes.
  Manager.RegisterRequestSocket(TEXT("req-1"), Owner);
  Manager.AuthenticatedSockets.Add(Owner.Get());
  Manager.AuthenticatedSockets.Add(Intruder.Get());

  int32 CancelledCount = 0;
  FString LastCancelledRequestId;
  Manager.SetOnAutomationRequestCancelled(
      FMcpRequestCancelledCallback::CreateLambda(
          [&](const FString &RequestId) {
            ++CancelledCount;
            LastCancelledRequestId = RequestId;
          }));

  // Owner cancels its own tracked request: must forward to the subsystem.
  Manager.HandleCancelRequest(Owner, TEXT("req-1"));
  TestEqual(TEXT("owner cancel is forwarded to the subsystem"),
            CancelledCount, 1);
  TestEqual(TEXT("owner cancel forwards the correct requestId"),
            LastCancelledRequestId, TEXT("req-1"));

  // A different authenticated socket must NOT cancel a tracked request it
  // does not own.
  Manager.HandleCancelRequest(Intruder, TEXT("req-1"));
  TestEqual(TEXT("non-owner cancel is rejected (not forwarded)"),
            CancelledCount, 1);

  // An untracked id is not this socket's request (its reply went, its socket closed, or it is a native request), so
  // forwarding it let one client cancel another's queued work.
  CancelledCount = 0;
  Manager.HandleCancelRequest(Owner, TEXT("unknown-req"));
  TestEqual(TEXT("untracked cancel is refused"), CancelledCount, 0);

  // Unauthenticated socket: rejected before any scoping decision.
  TSharedPtr<FMcpBridgeWebSocket> Stranger = MakeShared<FMcpBridgeWebSocket>(0);
  CancelledCount = 0;
  Manager.HandleCancelRequest(Stranger, TEXT("unknown-req"));
  TestEqual(TEXT("unauthenticated cancel is rejected"), CancelledCount, 0);

  // Ownership lifecycle: closing a socket must purge all of its in-flight
  // request mappings so a later socket reusing the same raw address cannot
  // inherit ownership of a stale request.
  Manager.RegisterRequestSocket(TEXT("req-owner-close"), Owner);
  Manager.HandleClosed(Owner, 1000, TEXT("closed-for-test"), true);
  TestFalse(
      TEXT("closing owner purges its pending request mapping"),
      Manager.PendingRequestsToSockets.Contains(TEXT("req-owner-close")));

  // A cancel for the now-orphaned request, arriving from a different
  // authenticated socket, is untracked: refused, never attributed to it.
  CancelledCount = 0;
  Manager.HandleCancelRequest(Intruder, TEXT("req-owner-close"));
  TestEqual(
      TEXT("cancel for closed-owner request is refused"),
      CancelledCount, 0);

  return true;
}

// A native call runs as the caller the gate kept for it. One whose caller was lost is refused, never run as nobody.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpNativeCallerTest,
    "EngineWire.Core.RequestQueue.NativeCaller",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeCallerTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  UEngineWireSubsystem *Subsystem = NewObject<UEngineWireSubsystem>();
  TArray<FString> Ran;
  Subsystem->RegisterHandler(
      TEXT("native_caller_test"),
      [&Ran](const FString &RequestId, const FString &, const TSharedPtr<FJsonObject> &,
             TSharedPtr<FMcpBridgeWebSocket>) {
        Ran.Add(RequestId);
        return true;
      });
  const FString Known = TEXT("native-caller-known"), Lost = TEXT("native-caller-lost");
  FMcpCapabilityPrincipal Caller;
  Caller.Identity = TEXT("test:native-caller");
  Caller.Scopes = {EMcpCapabilityScope::Admin};
  McpPrequeueGate::RememberRequestPrincipal(Known, Caller);
  FMcpResponseCaptureRegistry::Get().Begin(Lost);
  for (const FString &Id : {Known, Lost}) {
    TestEqual(TEXT("native request queued"),
              Subsystem->QueueAutomationRequest(Id, TEXT("native_caller_test"), MakeShared<FJsonObject>(), nullptr,
                                                ERequestOrigin::NativeHTTP),
              EAutomationQueueRejection::None);
  }
  Subsystem->ProcessPendingAutomationRequests();
  McpPrequeueGate::ForgetRequestPrincipal(Known);
  TestTrue(TEXT("only the one with its caller on record runs"), Ran.Num() == 1 && Ran[0] == Known);
  TestEqual(TEXT("the other is refused"), FMcpResponseCaptureRegistry::Get().End(Lost).ErrorCode,
            FString(TEXT("SCOPE_NOT_GRANTED")));
  return true;
}

// While a dialog runs its own loop, queued requests are answered EDITOR_MODAL_ACTIVE with its title, and none runs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpModalLoopAnswerTest,
    "EngineWire.Core.RequestQueue.ModalLoopAnswer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpModalLoopAnswerTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  UEngineWireSubsystem *Subsystem = NewObject<UEngineWireSubsystem>();
  int32 DispatchCount = 0;
  Subsystem->RegisterHandler(
      TEXT("modal_answer_test"),
      [&DispatchCount](const FString &, const FString &, const TSharedPtr<FJsonObject> &,
                       TSharedPtr<FMcpBridgeWebSocket>) {
        ++DispatchCount;
        return true;
      });
  const FString Ids[] = {TEXT("modal-answer-1"), TEXT("modal-answer-2")};
  for (const FString &Id : Ids) {
    FMcpResponseCaptureRegistry::Get().Begin(Id);
    TestEqual(TEXT("request queued"),
              Subsystem->QueueAutomationRequest(Id, TEXT("modal_answer_test"), MakeShared<FJsonObject>(), nullptr),
              EAutomationQueueRejection::None);
  }
  TestEqual(TEXT("both queued requests answered"), Subsystem->AnswerQueuedRequestsDuringModal(TEXT("Save Content")), 2);
  for (const FString &Id : Ids) {
    const FMcpCapturedResponse Reply = FMcpResponseCaptureRegistry::Get().End(Id);
    TestTrue(TEXT("a reply was sent"), Reply.bCaptured);
    TestFalse(TEXT("it is a refusal"), Reply.bSuccess);
    TestEqual(TEXT("error code"), Reply.ErrorCode, FString(TEXT("EDITOR_MODAL_ACTIVE")));
    FString Title;
    TestTrue(TEXT("names the dialog"),
             Reply.Result.IsValid() && Reply.Result->TryGetStringField(TEXT("modalWindowTitle"), Title) &&
                 Title == TEXT("Save Content"));
    TestFalse(TEXT("no longer queued"), Subsystem->IsAutomationRequestWaiting(Id));
  }
  Subsystem->ProcessPendingAutomationRequests();
  TestEqual(TEXT("no handler ran"), DispatchCount, 0);
  TestEqual(TEXT("an empty queue answers nothing"), Subsystem->AnswerQueuedRequestsDuringModal(TEXT("Save Content")), 0);
  return true;
}
#endif

#include "EngineWireSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Transport/WebSocket/McpBridgeWebSocket.h"

// A cancel of a call that has not started drops it in the same lock it checks, even once the drain has taken it into
// its batch: the call never runs. A call already running is not reported dropped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpTryCancelWaitingTest,
    "EngineWire.Core.RequestQueue.TryCancelWaiting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTryCancelWaitingTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  UEngineWireSubsystem *Subsystem = NewObject<UEngineWireSubsystem>();
  TArray<FString> Ran;
  bool bRunningDropped = true;
  bool bBatchedDropped = false;
  Subsystem->RegisterHandler(
      TEXT("try_cancel_waiting_test"),
      [&Ran, &bRunningDropped, &bBatchedDropped, Subsystem](
          const FString &RequestId, const FString &, const TSharedPtr<FJsonObject> &,
          TSharedPtr<FMcpBridgeWebSocket>) {
        Ran.Add(RequestId);
        if (RequestId == TEXT("try-cancel-first")) {
          // The second request is in this batch, taken from the queue but not started.
          bRunningDropped = Subsystem->TryCancelWaitingAutomationRequest(RequestId);
          bBatchedDropped = Subsystem->TryCancelWaitingAutomationRequest(TEXT("try-cancel-second"));
        }
        return true;
      });
  const FString Ids[] = {TEXT("try-cancel-first"), TEXT("try-cancel-second"), TEXT("try-cancel-queued")};
  for (const FString &Id : Ids) {
    TestEqual(TEXT("request queued"),
              Subsystem->QueueAutomationRequest(Id, TEXT("try_cancel_waiting_test"), MakeShared<FJsonObject>(), nullptr),
              EAutomationQueueRejection::None);
  }
  TestTrue(TEXT("a queued call is dropped"), Subsystem->TryCancelWaitingAutomationRequest(TEXT("try-cancel-queued")));
  TestFalse(TEXT("and is no longer waiting"), Subsystem->IsAutomationRequestWaiting(TEXT("try-cancel-queued")));
  Subsystem->ProcessPendingAutomationRequests();
  TestFalse(TEXT("a running call is not reported dropped"), bRunningDropped);
  TestTrue(TEXT("a batched call not yet started is dropped"), bBatchedDropped);
  TestTrue(TEXT("only the running call ran"), Ran.Num() == 1 && Ran[0] == TEXT("try-cancel-first"));
  TestFalse(TEXT("an unknown call is not reported dropped"), Subsystem->TryCancelWaitingAutomationRequest(TEXT("try-cancel-unknown")));
  return true;
}
#endif

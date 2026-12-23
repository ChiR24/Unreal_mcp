// McpCancelledWaitingCallTests.cpp — a call answered with its task and cancelled while it still waited in the queue gives
// its place among its session's open calls back; one whose work was told to stop keeps it until that work has replied.

#include "MCP/Transport/McpNativeTransport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpInflightLedger.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCancelledWaitingCallTest, "EngineWire.Transport.CancelledWaitingCall",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpCancelledWaitingCallTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Principal = TEXT("cancelled-waiting-test");
	const FString Waiting = TEXT("cancelled-waiting-a"), Stopping = TEXT("cancelled-waiting-b");
	const TStrongObjectPtr<UEngineWireSubsystem> Queue(NewObject<UEngineWireSubsystem>());
	FMcpNativeTransport Transport(Queue.Get());
	for (const FString& Id : {Waiting, Stopping})
	{
		const TSharedPtr<FSSEConnection> Conn = MakeShared<FSSEConnection>();
		Conn->StartTime = Conn->LastProgressTime = FPlatformTime::Seconds();
		Conn->Principal = Principal;
		Conn->bAnsweredRunning.store(true);
		Transport.SSEConnections.Add(Id, Conn);
		Transport.TaskResults.NoteRunning(Id, Principal, TEXT("a test call"), FDateTime::UtcNow());
	}
	Queue->QueueAutomationRequest(Waiting, TEXT("cancelled_waiting_test"), MakeShared<FJsonObject>(), nullptr);
	FString CancelId;
	TestTrue(TEXT("the waiting call is cancelled"), Transport.CancelTask(Waiting, Principal, false, CancelId) == EMcpTaskCancel::Stopped);
	Transport.SSEConnections[Stopping]->bCancelled.store(true);
	FMcpInflightLedger::Get().Dispatch(Stopping, TEXT("test.cancelled_waiting"), Principal);
	Transport.CleanupStaleRequests();
	FMcpInflightLedger::Get().Done(Stopping);

	TestFalse(TEXT("it no longer counts as open"), Transport.SSEConnections.Contains(Waiting));
	TestTrue(TEXT("the one whose work is still to reply does"), Transport.SSEConnections.Contains(Stopping));
	FMcpTaskStore::FTask Task;
	TestTrue(TEXT("its task stays cancelled"), Transport.TaskResults.Find(Waiting, Principal, Task) && Task.Status == EMcpTaskStatus::Cancelled);
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS

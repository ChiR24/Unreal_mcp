// McpHeldTaskQuestionTests.cpp — a get_task_result sent with waitSeconds is answered the moment its task ends, and once its
// time is over with how the task stands: over real connections. Sent without an id it lists the caller's own tasks.

#include "MCP/Transport/McpNativeTransport.h"
#include "Tests/Transport/McpBridgeSocketTestPair.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

namespace McpHeldTaskQuestion
{
// What the peer has been sent so far, up to a pause of half a second or the end of the connection.
FString Heard(FSocket* Peer)
{
	TArray<uint8> Got;
	uint8 Chunk[4096];
	int32 Count = 0;
	while (Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(500)) && Peer->Recv(Chunk, sizeof(Chunk), Count) && Count > 0)
	{
		Got.Append(Chunk, Count);
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Got.GetData()), Got.Num());
	return FString(Text.Length(), Text.Get());
}

bool SaysState(const FString& Reply, const TCHAR* State)
{
	const FString Field = FString::Printf(TEXT("\"state\":\"%s\""), State);
	return Reply.Contains(Field) || Reply.Contains(Field.Replace(TEXT("\""), TEXT("\\\"")));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHeldTaskQuestionTest, "EngineWire.Transport.HeldTaskQuestion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpHeldTaskQuestionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpHeldTaskQuestion;
	const FString Principal = TEXT("held-question-test"), Task = TEXT("held-question-a");
	const TStrongObjectPtr<UEngineWireSubsystem> Queue(NewObject<UEngineWireSubsystem>());
	FMcpNativeTransport Transport(Queue.Get());
	Transport.TaskResults.NoteRunning(Task, Principal, TEXT("a test call"), FDateTime::UtcNow() - FTimespan::FromMinutes(100));
	McpBridgeSocketTest::FPair Short = McpBridgeSocketTest::OpenPair(), Long = McpBridgeSocketTest::OpenPair();
	if (!TestTrue(TEXT("two connections"), Short.Accepted && Long.Accepted))
	{
		return false;
	}
	const TSharedPtr<FJsonValue> Id = MakeShared<FJsonValueNumber>(7);
	Transport.ParkTaskQuestion(Task, Principal, Id, Short.Accepted, FString(), FString(), 0.01);
	Transport.ParkTaskQuestion(Task, Principal, Id, Long.Accepted, FString(), FString(), 20.0);
	FPlatformProcess::Sleep(0.05f);
	Transport.SweepTaskWaiters(); // the keepalive thread's own round
	const FString Said = Heard(Short.Client);
	TestTrue(TEXT("its time over, the first hears that the task still runs, and for how long"),
		SaysState(Said, TEXT("running")) && Said.Contains(TEXT("still running after 600")));
	TestFalse(TEXT("the second is still held"), Heard(Long.Client).Contains(TEXT("state")));

	const TSharedPtr<FJsonObject> Outcome = MakeShared<FJsonObject>();
	Outcome->SetBoolField(TEXT("success"), true);
	Transport.TaskResults.NoteDone(Task, Principal, Outcome, Outcome);
	Transport.SettleTaskWaiters(Task);
	TestTrue(TEXT("and answered as the task ends"), SaysState(Heard(Long.Client), TEXT("done")));
	TestEqual(TEXT("with nobody left waiting"), Transport.TaskWaiters.Num(), 0);

	Transport.TaskResults.NoteRunning(TEXT("held-question-b"), Principal, TEXT("a later call"), FDateTime::UtcNow());
	Transport.TaskResults.NoteRunning(TEXT("held-question-c"), TEXT("somebody-else"), TEXT("another's call"), FDateTime::UtcNow());
	FString Listed;
	const TSharedPtr<FJsonObject> Own = Transport.DescribeTask(FString(), Principal, nullptr);
	for (const TSharedPtr<FJsonValue>& Row : Own->GetArrayField(TEXT("tasks")))
	{
		Listed += Row->AsObject()->GetStringField(TEXT("taskId")) + TEXT(" ") + Row->AsObject()->GetStringField(TEXT("state")) + TEXT("; ");
	}
	TestEqual(TEXT("without an id the caller's own tasks are listed, newest first"), Listed, FString(TEXT("held-question-b running; held-question-a done; ")));
	FString Stop;
	TestFalse(TEXT("a cancel without one stops nothing"), Transport.DescribeTask(FString(), Principal, &Stop)->GetBoolField(TEXT("success")));
	McpBridgeSocketTest::Destroy(Short.Client);
	McpBridgeSocketTest::Destroy(Long.Client);
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS

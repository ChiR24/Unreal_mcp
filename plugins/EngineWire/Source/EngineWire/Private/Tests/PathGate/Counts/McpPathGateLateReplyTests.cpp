#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Curves/CurveFloat.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "MCP/Ledger/McpReceiptLedger.h"
#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateLateReplyTest, "EngineWire.PathGate.LateReply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A call the queue refuses, whose session ended or that ran out of time is answered outside any request, where no caller
// is active: a held caller's reply then named the log's index, size and root, and its receipt the editor's revisions. The
// call keeps its caller, so such a reply is held as one from its handler is; the owner's names where the log stands.
bool FMcpPathGateLateReplyTest::RunTest(const FString&)
{
	FMcpPathGateFixture Fixture;
	const McpCapabilityPrincipal::FActiveRequestScope NoRequest(nullptr);
	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("LedgerTest"), FGuid::NewGuid().ToString());
	FMcpReceiptLedger& Ledger = FMcpReceiptLedger::Get();
	Ledger.SetDirectoryForTests(Dir);
	ON_SCOPE_EXIT
	{
		Ledger.SetDirectoryForTests(FString());
		IFileManager::Get().DeleteDirectory(*Dir, false, true);
	};
	const TStrongObjectPtr<UEngineWireSubsystem> Queue(NewObject<UEngineWireSubsystem>());
	FMcpNativeTransport Transport(Queue.Get());

	// The ledger block of the reply a call of a caller held to Prefixes (none: the owner) gets when the queue refuses it.
	const auto Refused = [&](const FString& Id, const TArray<FString>& Prefixes)
	{
		const TSharedPtr<FSSEConnection> Conn = MakeShared<FSSEConnection>();
		Conn->StartTime = Conn->LastProgressTime = FPlatformTime::Seconds();
		Conn->CapabilityId = TEXT("control_actor.list");
		Conn->Principal = Id;
		Conn->CallerPathPrefixes = Prefixes;
		Conn->bAnsweredRunning.store(true); // no socket: the reply is kept as the task's result
		Transport.SSEConnections.Add(Id, Conn);
		Transport.TaskResults.NoteRunning(Id, Id, TEXT("a test call"), FDateTime::UtcNow());
		Transport.CompletePendingRequest(Id, false, TEXT("Automation request rejected: queue is full"), nullptr, TEXT("AUTOMATION_QUEUE_FULL"));
		FMcpTaskStore::FTask Task;
		const TSharedPtr<FJsonObject>* Meta = nullptr;
		const TSharedPtr<FJsonObject>* Block = nullptr;
		return Transport.TaskResults.Find(Id, Id, Task) && Task.ToolResult.IsValid() &&
				Task.ToolResult->TryGetObjectField(TEXT("_meta"), Meta) && (*Meta)->TryGetObjectField(TEXT("dev.enginewire/ledger"), Block)
			? *Block
			: MakeShared<FJsonObject>();
	};
	const TSharedPtr<FJsonObject> Held = Refused(TEXT("late-reply-teama"), Fixture.A.AllowedPathPrefixes);
	const TSharedPtr<FJsonObject> Owner = Refused(TEXT("late-reply-owner"), {});
	TestTrue(TEXT("a held caller's refused call keeps its params nonce"), Held->HasField(TEXT("paramsNonce")));
	TestFalse(TEXT("and names no place, size or root of the log"),
		Held->HasField(TEXT("index")) || Held->HasField(TEXT("size")) || Held->HasField(TEXT("root")));
	TestTrue(TEXT("the owner's names where the log stands"), Owner->HasField(TEXT("index")) && Owner->HasField(TEXT("size")) &&
		Owner->HasField(TEXT("root")) && Owner->HasField(TEXT("paramsNonce")));
	TestEqual(TEXT("both calls are logged"), Ledger.Head().Size, static_cast<int64>(2));

	// The receipt of a finished call is counted within its caller's paths, as the one of a call refused before the queue is.
	FSSEConnection Call;
	Call.Principal = McpNativeCallOwner(Fixture.A);
	Call.Client = TEXT("window-1");
	Call.CallerPathPrefixes = Fixture.A.AllowedPathPrefixes;
	const FMcpReceiptContext Context = McpReceiptContextOf(Call);
	TestTrue(TEXT("a pending call's receipt knows its caller is held"), Context.IsCallerHeld());
	TestEqual(TEXT("whose it is"), Context.Caller, Call.Principal);
	TestEqual(TEXT("and which of its sessions"), Context.Client, Call.Client);
	const auto AssetRegistry = [&Context]()
	{
		const TSharedPtr<FJsonObject> Receipt = McpBuildSuccessReceipt(TEXT("control_actor.list"), MakeShared<FJsonObject>(), Context, nullptr, FString());
		return Receipt->GetObjectField(TEXT("liveRevisions"))->GetNumberField(TEXT("assetRegistry"));
	};
	const double Before = AssetRegistry();
	Fixture.Make<UCurveFloat>(Fixture.TeamB, TEXT("C_LateReplyTheirs"));
	TestEqual(TEXT("Team B's new asset leaves Team A's receipt as it was"), AssetRegistry(), Before);
	Fixture.Make<UCurveFloat>(Fixture.TeamA, TEXT("C_LateReplyMine"));
	TestTrue(TEXT("Team A's own moves it"), AssetRegistry() > Before);
	return true;
}
#endif

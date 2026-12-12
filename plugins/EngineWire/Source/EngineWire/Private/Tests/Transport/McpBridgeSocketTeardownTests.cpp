#include "EngineWireSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Transport/WebSocket/McpBridgeWebSocket.h"

// A bridge connection's worker thread outlives the game thread's last reference to it: the destructor waits for the
// worker, and the worker still tears the connection down and hands the game thread its events. These drive a real
// connection over loopback through the three ways it ends: the peer closes it, its owner drops it while the worker
// reads frames, and its owner drops it before the peer has sent its upgrade request.
namespace McpBridgeSocketTeardown
{
struct FPair
{
	FSocket* Accepted = nullptr;
	FSocket* Client = nullptr;
};

static void Destroy(FSocket*& Socket)
{
	if (Socket)
	{
		Socket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
		Socket = nullptr;
	}
}

// A connected loopback pair: the accepted end goes to the bridge connection, the client end plays the peer.
static FPair OpenPair()
{
	ISocketSubsystem* Subsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FPair Pair;
	FSocket* Listener = Subsystem->CreateSocket(NAME_Stream, TEXT("EngineWire teardown test listener"), NAME_None);
	TSharedRef<FInternetAddr> Address = Subsystem->CreateInternetAddr();
	bool bValidIp = false;
	Address->SetIp(TEXT("127.0.0.1"), bValidIp);
	Address->SetPort(0);
	if (Listener && bValidIp && Listener->Bind(*Address) && Listener->Listen(1))
	{
		Address->SetPort(Listener->GetPortNo());
		Pair.Client = Subsystem->CreateSocket(NAME_Stream, TEXT("EngineWire teardown test peer"), NAME_None);
		if (Pair.Client && Pair.Client->Connect(*Address))
		{
			Pair.Accepted = Listener->Accept(TEXT("EngineWire teardown test connection"));
		}
	}
	Destroy(Listener);
	if (!Pair.Accepted)
	{
		Destroy(Pair.Client);
	}
	return Pair;
}

static bool SendAll(FSocket* Socket, const TArray<uint8>& Bytes)
{
	int32 Offset = 0;
	while (Offset < Bytes.Num())
	{
		int32 Sent = 0;
		if (!Socket->Send(Bytes.GetData() + Offset, Bytes.Num() - Offset, Sent) || Sent <= 0)
		{
			return false;
		}
		Offset += Sent;
	}
	return true;
}

static TArray<uint8> UpgradeRequest()
{
	const FTCHARToUTF8 Text(TEXT("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
		"Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
		"Sec-WebSocket-Protocol: mcp-automation\r\n\r\n"));
	return TArray<uint8>(reinterpret_cast<const uint8*>(Text.Get()), Text.Length());
}

// Whether the connection ended on the peer's side within Seconds: a read finds the end (nothing, or an error).
static bool PeerSeesEnd(FSocket* Client, double Seconds)
{
	const double Deadline = FPlatformTime::Seconds() + Seconds;
	while (FPlatformTime::Seconds() < Deadline)
	{
		if (!Client->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(50)))
		{
			continue;
		}
		uint8 Buffer[512];
		int32 Read = 0;
		if (!Client->Recv(Buffer, sizeof(Buffer), Read) || Read <= 0)
		{
			return true;
		}
	}
	return false;
}

// Runs what the worker handed the game thread until Done holds or Seconds pass.
static void PumpGameThread(TFunctionRef<bool()> Done, double Seconds)
{
	const double Deadline = FPlatformTime::Seconds() + Seconds;
	while (!Done() && FPlatformTime::Seconds() < Deadline)
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FPlatformProcess::Sleep(0.01f);
	}
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBridgeSocketClosedOnceTest, "EngineWire.Transport.SocketTeardown.PeerCloseReportedOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBridgeSocketClosedOnceTest::RunTest(const FString& Parameters)
{
	using namespace McpBridgeSocketTeardown;
	FPair Pair = OpenPair();
	if (!TestTrue(TEXT("a loopback connection opens"), Pair.Accepted != nullptr))
	{
		return false;
	}
	int32 Closed = 0;
	int32 Errors = 0;
	TSharedPtr<FMcpBridgeWebSocket> Connection = MakeShared<FMcpBridgeWebSocket>(Pair.Accepted);
	Connection->ClosedDelegate.AddLambda([&Closed](TSharedPtr<FMcpBridgeWebSocket>, int32, const FString&, bool) { ++Closed; });
	Connection->ConnectionErrorDelegate.AddLambda([&Errors](const FString&) { ++Errors; });
	Connection->Connect();

	// The upgrade request and a masked close frame with no payload, in one write.
	TArray<uint8> Bytes = UpgradeRequest();
	Bytes.Append({0x88, 0x80, 0x01, 0x02, 0x03, 0x04});
	TestTrue(TEXT("the peer sends its upgrade and its close"), SendAll(Pair.Client, Bytes));
	TestTrue(TEXT("the connection ends on the peer's side"), PeerSeesEnd(Pair.Client, 5.0));
	PumpGameThread([&Closed] { return Closed > 0; }, 5.0);
	PumpGameThread([] { return false; }, 0.5);

	TestEqual(TEXT("the peer's close is reported to the owner once"), Closed, 1);
	TestEqual(TEXT("and not also as a connection error"), Errors, 0);
	Connection.Reset();
	Destroy(Pair.Client);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBridgeSocketDroppedWhileReadingTest, "EngineWire.Transport.SocketTeardown.DroppedWhileReading",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBridgeSocketDroppedWhileReadingTest::RunTest(const FString& Parameters)
{
	using namespace McpBridgeSocketTeardown;
	FPair Pair = OpenPair();
	if (!TestTrue(TEXT("a loopback connection opens"), Pair.Accepted != nullptr))
	{
		return false;
	}
	bool bConnected = false;
	TSharedPtr<FMcpBridgeWebSocket> Connection = MakeShared<FMcpBridgeWebSocket>(Pair.Accepted);
	Connection->ConnectedDelegate.AddLambda([&bConnected](TSharedPtr<FMcpBridgeWebSocket>) { bConnected = true; });
	Connection->Connect();
	TestTrue(TEXT("the peer sends its upgrade request"), SendAll(Pair.Client, UpgradeRequest()));
	PumpGameThread([&bConnected] { return bConnected; }, 5.0);
	TestTrue(TEXT("the connection is upgraded"), bConnected);
	Connection->NotifyMessageHandlerRegistered();
	FPlatformProcess::Sleep(0.2f);

	// The last reference goes while the worker waits for a frame: the destructor stops the worker and waits for it,
	// and the worker tears the connection down from inside that destructor.
	const double Start = FPlatformTime::Seconds();
	Connection.Reset();
	const double Took = FPlatformTime::Seconds() - Start;
	PumpGameThread([] { return false; }, 0.3);

	TestTrue(FString::Printf(TEXT("the connection is destroyed without waiting on the peer (%.2f s)"), Took), Took < 2.0);
	TestTrue(TEXT("the connection ends on the peer's side"), PeerSeesEnd(Pair.Client, 5.0));
	Destroy(Pair.Client);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBridgeSocketDroppedBeforeUpgradeTest, "EngineWire.Transport.SocketTeardown.DroppedBeforeUpgrade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBridgeSocketDroppedBeforeUpgradeTest::RunTest(const FString& Parameters)
{
	using namespace McpBridgeSocketTeardown;
	FPair Pair = OpenPair();
	if (!TestTrue(TEXT("a loopback connection opens"), Pair.Accepted != nullptr))
	{
		return false;
	}
	TSharedPtr<FMcpBridgeWebSocket> Connection = MakeShared<FMcpBridgeWebSocket>(Pair.Accepted);
	Connection->Connect();
	// The drop must find the worker running: before it runs, Close frees the socket on this thread instead of waking it.
	const double StartDeadline = FPlatformTime::Seconds() + 5.0;
	while (!Connection->IsWorkerRunning() && FPlatformTime::Seconds() < StartDeadline)
	{
		FPlatformProcess::Sleep(0.01f);
	}
	TestTrue(TEXT("the worker is running before the connection is dropped"), Connection->IsWorkerRunning());

	// The peer sends nothing, so the worker sits in its read of the upgrade request. If dropping the connection
	// could not wake it, the destructor would wait on the peer: this peer gives up after 5 s so the test ends.
	TAtomic<bool> bDropped{false};
	FSocket* Client = Pair.Client;
	TFuture<void> PeerGivesUp = Async(EAsyncExecution::Thread, [&bDropped, Client] {
		const double Deadline = FPlatformTime::Seconds() + 5.0;
		while (!bDropped && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.05f);
		}
		if (!bDropped)
		{
			Client->Shutdown(ESocketShutdownMode::ReadWrite);
		}
	});
	const double Start = FPlatformTime::Seconds();
	Connection.Reset();
	const double Took = FPlatformTime::Seconds() - Start;
	bDropped = true;
	PeerGivesUp.Wait();
	PumpGameThread([] { return false; }, 0.3);

	TestTrue(FString::Printf(TEXT("the connection is destroyed without waiting on the peer (%.2f s)"), Took), Took < 2.0);
	TestTrue(TEXT("the connection ends on the peer's side"), PeerSeesEnd(Pair.Client, 5.0));
	Destroy(Pair.Client);
	return true;
}

#endif

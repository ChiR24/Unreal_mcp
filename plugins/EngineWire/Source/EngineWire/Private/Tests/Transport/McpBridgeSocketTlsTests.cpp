#include "EngineWireSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_SSL && MCP_HAS_SOCKET_RELEASE_NATIVE
#include "Async/Async.h"
#include "Tests/Transport/McpBridgeSocketTlsPeer.h"

// The bridge's TLS connections against a TLS peer that misbehaves as a hung or hostile client does. Each peer gives up
// (closes its socket) after a while of its own, so a connection that waits on it shows as a long wait, not a hang.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBridgeSocketTlsStoppedReadingTest, "EngineWire.Transport.SocketTls.StoppedReading",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBridgeSocketTlsStoppedReadingTest::RunTest(const FString& Parameters)
{
	using namespace McpBridgeSocketTls;
	FTlsConnection Tls;
	if (!Tls.Open(*this))
	{
		return false;
	}
	// The peer reads nothing (a suspended client). Replies of 256 KiB fill both ends' buffers; the one that cannot go is
	// refused once the peer has taken no byte for 2 s, as on a plain connection, while the peer still holds its
	// connection. This peer gives up after 20 s: a send that waits for it shows as one that took that long.
	std::atomic<bool> bDone{false};
	std::atomic<bool> bGaveUp{false};
	TFuture<void> GivesUp = Async(EAsyncExecution::Thread, [&bDone, &bGaveUp, &Tls] {
		const double Deadline = FPlatformTime::Seconds() + 20.0;
		while (!bDone && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.05f);
		}
		if (!bDone)
		{
			bGaveUp = true;
			Tls.Peer.Close();
		}
	});
	const FString Reply = FString::ChrN(256 * 1024, TEXT('r'));
	double Longest = 0.0;
	int32 Sent = 0;
	bool bRefused = false;
	while (Sent < 128 && !bRefused)
	{
		const double Start = FPlatformTime::Seconds();
		bRefused = !Tls.Connection->Send(Reply);
		Longest = FMath::Max(Longest, FPlatformTime::Seconds() - Start);
		Sent += bRefused ? 0 : 1;
	}
	const bool bPeerThere = !bGaveUp;
	bDone = true;
	GivesUp.Wait();
	PumpGameThread([&Tls] { return Tls.Closed > 0; }, 5.0);
	// The fixture still holds the connection, as a caller may: its peer sees it end all the same.
	const bool bPeerSeesEnd = bPeerThere && Tls.Peer.EndsWithin(10.0);

	TestTrue(TEXT("a reply the peer does not read is refused"), bRefused);
	TestTrue(FString::Printf(TEXT("while the peer still holds its connection (longest send %.2f s, %d replies went)"), Longest, Sent),
		bPeerThere && Longest < 10.0);
	TestEqual(TEXT("and the connection ends"), Tls.Closed, 1);
	TestTrue(TEXT("its peer seeing it end while the connection is still held"), bPeerSeesEnd);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBridgeSocketTlsCloseWhileWriteWaitsTest, "EngineWire.Transport.SocketTls.CloseWhileWriteWaits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBridgeSocketTlsCloseWhileWriteWaitsTest::RunTest(const FString& Parameters)
{
	using namespace McpBridgeSocketTls;
	FTlsConnection Tls;
	if (!Tls.Open(*this))
	{
		return false;
	}
	// The peer reads nothing. A writer on another thread sends replies until one waits on the full socket, holding the
	// connection's send lock for up to 2 s; the owner then closes the connection. The close does not wait for that write,
	// and the write ends with it.
	std::atomic<double> WaitingSince{0.0};
	std::atomic<double> WriterEnded{0.0};
	std::atomic<bool> bLastRefused{false};
	const FString Reply = FString::ChrN(256 * 1024, TEXT('r'));
	TFuture<void> Writer = Async(EAsyncExecution::Thread, [&Tls, &Reply, &WaitingSince, &WriterEnded, &bLastRefused] {
		for (int32 Count = 0; Count < 128; ++Count)
		{
			WaitingSince = FPlatformTime::Seconds();
			const bool bSent = Tls.Connection->Send(Reply);
			WriterEnded = FPlatformTime::Seconds();
			WaitingSince = 0.0;
			if (!bSent)
			{
				bLastRefused = true;
				break;
			}
		}
	});
	// A send that has not returned for 0.3 s waits on the peer in the socket wait (WaitToSend, which ends it at 2 s): each
	// one that goes takes a few milliseconds. The close must find that same send still waiting, so the send has to end
	// after the close begins, refused.
	const double GiveUp = FPlatformTime::Seconds() + 10.0;
	double Since = 0.0;
	while (FPlatformTime::Seconds() < GiveUp && !((Since = WaitingSince) > 0.0 && FPlatformTime::Seconds() - Since > 0.3))
	{
		FPlatformProcess::Sleep(0.01f);
	}
	const double CloseAt = FPlatformTime::Seconds();
	const bool bWriteWaits = Since > 0.0 && WaitingSince == Since && CloseAt - Since < 1.5;
	Tls.Connection->Close();
	const double CloseTook = FPlatformTime::Seconds() - CloseAt;
	Writer.Wait();
	const double WriteEndedAfter = WriterEnded - CloseAt;

	TestTrue(FString::Printf(TEXT("a write waits on the peer when the close begins (for %.2f s)"), CloseAt - Since), bWriteWaits);
	TestTrue(FString::Printf(TEXT("the close does not wait for it (%.2f s)"), CloseTook), CloseTook < 0.5);
	TestTrue(FString::Printf(TEXT("and that write ends with the close, refused (%.2f s after it)"), WriteEndedAfter),
		bLastRefused && WriteEndedAfter >= 0.0 && WriteEndedAfter < 0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBridgeSocketTlsPingFloodTest, "EngineWire.Transport.SocketTls.PingFlood",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBridgeSocketTlsPingFloodTest::RunTest(const FString& Parameters)
{
	using namespace McpBridgeSocketTls;
	FTlsConnection Tls;
	if (!Tls.Open(*this))
	{
		return false;
	}
	// The peer sends pings and reads nothing. The worker's pongs fill both ends' buffers, and the pong it cannot write ends
	// the connection within 2 s rather than holding the lock every reply to this connection takes. This peer gives up
	// after 15 s.
	std::atomic<bool> bStop{false};
	std::atomic<int32> Pings{0};
	TFuture<void> Flood = Async(EAsyncExecution::Thread, [&bStop, &Pings, &Tls] {
		const TArray<uint8> Ping = MaskedFrame(0x9, 125);
		const double Deadline = FPlatformTime::Seconds() + 15.0;
		while (!bStop && FPlatformTime::Seconds() < Deadline)
		{
			ERR_clear_error();
			const int Result = SSL_write(Tls.Peer.Ssl, Ping.GetData(), Ping.Num());
			const int Error = Result > 0 ? SSL_ERROR_NONE : SSL_get_error(Tls.Peer.Ssl, Result);
			if (Result <= 0 && Error != SSL_ERROR_WANT_READ && Error != SSL_ERROR_WANT_WRITE)
			{
				return; // the connection ended
			}
			Pings += Result > 0 ? 1 : 0;
			if (Result <= 0)
			{
				FPlatformProcess::Sleep(0.001f);
			}
		}
		Tls.Peer.Close();
	});
	PumpGameThread([] { return false; }, 3.0);
	const double Start = FPlatformTime::Seconds();
	Tls.Connection->Send(TEXT("{\"type\":\"automation_response\"}"));
	const double ReplyTook = FPlatformTime::Seconds() - Start;
	PumpGameThread([&Tls] { return Tls.Closed > 0; }, 12.0);
	const double ClosedAfter = FPlatformTime::Seconds() - Start;
	bStop = true;
	Flood.Wait();

	TestTrue(FString::Printf(TEXT("the peer's pings went (%d)"), Pings.load()), Pings.load() > 0);
	TestTrue(FString::Printf(TEXT("a reply meanwhile returns within the bounded wait (%.2f s)"), ReplyTook), ReplyTook < 5.0);
	TestTrue(FString::Printf(TEXT("and the connection ends by itself (%.2f s after)"), ClosedAfter), Tls.Closed == 1 && ClosedAfter < 8.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBridgeSocketTlsConcurrentTest, "EngineWire.Transport.SocketTls.RepliesWhilePinged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBridgeSocketTlsConcurrentTest::RunTest(const FString& Parameters)
{
	using namespace McpBridgeSocketTls;
	FTlsConnection Tls;
	if (!Tls.Open(*this))
	{
		return false;
	}
	// The game thread sends replies while the worker reads the peer's pings and writes its pongs: three uses of the
	// connection's TLS state at once. Every reply and every pong reaches the peer whole and in order.
	constexpr int32 Replies = 300;
	constexpr int32 PingsToSend = 2000;
	const auto ReplyText = [](const int32 Index) {
		return FString::Printf(TEXT("%04d:"), Index) + FString::ChrN((Index * 977) % 20000, TEXT('a') + Index % 26);
	};
	std::atomic<int32> Texts{0}, Bad{0}, Pongs{0}, Pings{0};
	TFuture<bool> Peer = Async(EAsyncExecution::Thread, [&] {
		const TArray<uint8> Ping = MaskedFrame(0x9, 125);
		const double Deadline = FPlatformTime::Seconds() + 30.0;
		while (FPlatformTime::Seconds() < Deadline && (Texts < Replies || Pongs < PingsToSend))
		{
			if (Pings < PingsToSend)
			{
				ERR_clear_error();
				const int Result = SSL_write(Tls.Peer.Ssl, Ping.GetData(), Ping.Num());
				const int Error = Result > 0 ? SSL_ERROR_NONE : SSL_get_error(Tls.Peer.Ssl, Result);
				if (Result <= 0 && Error != SSL_ERROR_WANT_READ && Error != SSL_ERROR_WANT_WRITE)
				{
					return false;
				}
				Pings += Result > 0 ? 1 : 0;
			}
			if (!Tls.Peer.ReadSome())
			{
				return false;
			}
			uint8 OpCode = 0;
			TArray<uint8> Payload;
			while (Tls.Peer.NextFrame(OpCode, Payload))
			{
				const FTCHARToUTF8 Expected(*ReplyText(Texts));
				const bool bWhole = OpCode == 0x1 && Payload.Num() == Expected.Length() && FMemory::Memcmp(Payload.GetData(), Expected.Get(), Payload.Num()) == 0;
				Bad += OpCode == 0x1 ? (bWhole ? 0 : 1) : OpCode == 0xA ? (Payload.Num() == 125 ? 0 : 1) : 1;
				Texts += OpCode == 0x1 ? 1 : 0;
				Pongs += OpCode == 0xA ? 1 : 0;
			}
		}
		return true;
	});
	int32 Sent = 0;
	for (int32 Index = 0; Index < Replies; ++Index)
	{
		Sent += Tls.Connection->Send(ReplyText(Index)) ? 1 : 0;
	}
	const bool bPeerRan = Peer.Get();

	TestTrue(TEXT("the peer's connection stays up throughout"), bPeerRan && Tls.Closed == 0);
	TestEqual(TEXT("every reply is sent"), Sent, Replies);
	TestEqual(TEXT("every reply reaches the peer"), Texts.load(), Replies);
	TestEqual(FString::Printf(TEXT("every ping is answered (%d sent)"), Pings.load()), Pongs.load(), Pings.load());
	TestEqual(TEXT("and every frame arrives whole and in order"), Bad.load(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBridgeSocketCloseAsWorkerStartsTest, "EngineWire.Transport.SocketTls.CloseAsWorkerStarts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBridgeSocketCloseAsWorkerStartsTest::RunTest(const FString& Parameters)
{
	using namespace McpBridgeSocketTls;
	// A connection closed while its worker starts (a listener stopping as a client is accepted): the owner drops it right
	// after Connect, or closes it before Connect, plain and TLS, 100 times each. Each ends, and the editor stays up.
	const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWireTlsTest"), FGuid::NewGuid().ToString());
	const FString Cert = Folder / TEXT("cert.pem");
	const FString Key = Folder / TEXT("key.pem");
	if (!TestTrue(TEXT("a certificate is written"), WriteCertificate(Cert, Key)))
	{
		return false;
	}
	int32 Ended = 0;
	for (int32 Round = 0; Round < 400; ++Round)
	{
		FPair Pair = OpenPair();
		if (!Pair.Accepted)
		{
			continue;
		}
		const bool bTls = Round % 2 == 1;
		TSharedPtr<FMcpBridgeWebSocket> Connection = MakeShared<FMcpBridgeWebSocket>(Pair.Accepted, bTls, Cert, Key);
		if (Round % 4 >= 2)
		{
			Connection->Close();
		}
		Connection->Connect();
		Connection.Reset();
		Ended += PeerSeesEnd(Pair.Client, 2.0) ? 1 : 0;
		Destroy(Pair.Client);
	}
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	TestEqual(TEXT("every connection ends on the peer's side"), Ended, 400);
	return true;
}
#endif

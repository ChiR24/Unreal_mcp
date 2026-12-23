// McpTunnelWireTests.cpp — the tunnel bridge's wire format: the server's frames are read whole and joined under the
// 1 MiB message limit, anything RFC 6455 forbids is malformed, client frames are masked with the key given, the upgrade
// answer is accepted only when it confirms the upgrade in full, and a control message's numbers are whole and in range.

#include "MCP/RemoteAccess/Tunnel/McpTunnelWire.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "Misc/AutomationTest.h"

namespace
{
// A frame as a server sends it (unmasked unless asked), its payload Size bytes of Fill.
TArray<uint8> TunnelServerFrame(uint8 First, int32 Size, uint8 Fill = 'x', bool bMasked = false)
{
	TArray<uint8> Out;
	Out.Add(First);
	const uint8 MaskBit = bMasked ? 0x80 : 0x00;
	if (Size < 126)
	{
		Out.Add(MaskBit | static_cast<uint8>(Size));
	}
	else if (Size <= 0xFFFF)
	{
		Out.Append({ static_cast<uint8>(MaskBit | 126), static_cast<uint8>(Size >> 8), static_cast<uint8>(Size & 0xFF) });
	}
	else
	{
		Out.Add(MaskBit | 127);
		for (int32 Shift = 56; Shift >= 0; Shift -= 8)
		{
			Out.Add(static_cast<uint8>((static_cast<uint64>(Size) >> Shift) & 0xFF));
		}
	}
	if (bMasked)
	{
		Out.Append({ 1, 2, 3, 4 });
	}
	Out.Reserve(Out.Num() + Size);
	for (int32 Index = 0; Index < Size; ++Index)
	{
		Out.Add(Fill);
	}
	return Out;
}

struct FTunnelFramesCase
{
	const TCHAR* What;
	TArray<TArray<uint8>> Frames;
};

struct FTunnelAnswerCase
{
	const TCHAR* What;
	FString Head;
};

FMcpTunnelFrameReader::EEvent TunnelRead(const TArray<TArray<uint8>>& Frames, TArray<uint8>& OutPayload)
{
	FMcpTunnelFrameReader Reader;
	for (const TArray<uint8>& Frame : Frames)
	{
		Reader.Append(Frame.GetData(), Frame.Num());
	}
	return Reader.Next(OutPayload);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTunnelWireTest,
	"EngineWire.RemoteAccess.TunnelWire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTunnelWireTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using EEvent = FMcpTunnelFrameReader::EEvent;
	TArray<uint8> Payload;

	FMcpTunnelFrameReader Reader;
	const TArray<uint8> Hello = TunnelServerFrame(0x81, 2, 'h');
	Reader.Append(Hello.GetData(), 1);
	TestTrue(TEXT("half a frame waits for the rest"), Reader.Next(Payload) == EEvent::NeedMore);
	Reader.Append(Hello.GetData() + 1, Hello.Num() - 1);
	TestTrue(TEXT("a whole text frame is a text message"), Reader.Next(Payload) == EEvent::Text && Payload.Num() == 2);
	TestTrue(TEXT("and nothing follows it"), Reader.Next(Payload) == EEvent::NeedMore);
	const TArray<uint8> Parts[] = { TunnelServerFrame(0x02, 3, 'a'), TunnelServerFrame(0x89, 2, 'p'), TunnelServerFrame(0x80, 2, 'b') };
	for (const TArray<uint8>& Part : Parts)
	{
		Reader.Append(Part.GetData(), Part.Num());
	}
	TestTrue(TEXT("a ping between fragments is read on its own"), Reader.Next(Payload) == EEvent::Ping && Payload.Num() == 2);
	TestTrue(TEXT("the fragments join into one binary message"), Reader.Next(Payload) == EEvent::Binary
		&& Payload == TArray<uint8>({ 'a', 'a', 'a', 'b', 'b' }));
	TestTrue(TEXT("a 16-bit length is read"), TunnelRead({ TunnelServerFrame(0x82, 300) }, Payload) == EEvent::Binary && Payload.Num() == 300);
	TestTrue(TEXT("a 64-bit length is read"), TunnelRead({ TunnelServerFrame(0x82, 70000) }, Payload) == EEvent::Binary && Payload.Num() == 70000);
	TestTrue(TEXT("a close frame carries its code"), TunnelRead({ { 0x88, 0x02, 0x03, 0xE8 } }, Payload) == EEvent::Close
		&& Payload == TArray<uint8>({ 0x03, 0xE8 }));
	TestTrue(TEXT("a message of exactly 1 MiB is taken"), TunnelRead({ TunnelServerFrame(0x02, 512 * 1024), TunnelServerFrame(0x80, 512 * 1024) },
		Payload) == EEvent::Binary && Payload.Num() == McpTunnelWire::MaxMessageBytes);

	const FTunnelFramesCase Malformed[] = {
		{ TEXT("a continuation with no message open"), { TunnelServerFrame(0x80, 4) } },
		{ TEXT("a new message inside a fragmented one"), { TunnelServerFrame(0x02, 4), TunnelServerFrame(0x82, 4) } },
		{ TEXT("a masked server frame"), { TunnelServerFrame(0x82, 4, 'x', true) } },
		{ TEXT("a reserved bit"), { TunnelServerFrame(0xC2, 4) } },
		{ TEXT("a reserved data opcode"), { TunnelServerFrame(0x83, 4) } },
		{ TEXT("a reserved control opcode"), { TunnelServerFrame(0x8B, 4) } },
		{ TEXT("a fragmented ping"), { TunnelServerFrame(0x09, 4) } },
		{ TEXT("a ping over 125 bytes"), { TunnelServerFrame(0x89, 126) } } };
	for (const FTunnelFramesCase& Case : Malformed)
	{
		TestTrue(*FString::Printf(TEXT("%s is malformed"), Case.What), TunnelRead(Case.Frames, Payload) == EEvent::Malformed);
	}
	TestTrue(TEXT("a frame over 1 MiB is refused from its header"), TunnelRead({ { 0x82, 127, 0, 0, 0, 0, 0, 0x10, 0, 1 } }, Payload) == EEvent::TooBig);
	TestTrue(TEXT("fragments over 1 MiB together are refused"), TunnelRead({ TunnelServerFrame(0x02, 600 * 1024),
		TunnelServerFrame(0x00, 600 * 1024) }, Payload) == EEvent::TooBig);
	FMcpTunnelFrameReader Failed;
	const TArray<uint8> Stray = TunnelServerFrame(0x80, 1);
	Failed.Append(Stray.GetData(), Stray.Num());
	Failed.Next(Payload);
	Failed.Append(Hello.GetData(), Hello.Num());
	TestTrue(TEXT("after a failure nothing more is read"), Failed.Next(Payload) == EEvent::Malformed);

	// Each size with the header RFC 6455 5.2 gives it: FIN and binary, the mask bit, then a 7-, 16- or 64-bit length.
	const uint8 Mask[4] = { 0x11, 0x22, 0x33, 0x44 };
	const TArray<uint8> Headers[] = { { 0x82, 0x85 }, { 0x82, 0xFE, 0x01, 0x2C }, { 0x82, 0xFF, 0, 0, 0, 0, 0, 0x01, 0x11, 0x70 } };
	const int32 Sizes[] = { 5, 300, 70000 };
	for (int32 Form = 0; Form < 3; ++Form)
	{
		const int32 Size = Sizes[Form];
		const TArray<uint8>& Header = Headers[Form];
		TArray<uint8> Data;
		for (int32 Index = 0; Index < Size; ++Index)
		{
			Data.Add(static_cast<uint8>(Index * 7));
		}
		TArray<uint8> Frame;
		McpTunnelWire::EncodeFrame(2, Data.GetData(), Size, Mask, Frame);
		bool bUnmasks = Frame.Num() == Header.Num() + 4 + Size && FMemory::Memcmp(Frame.GetData() + Header.Num(), Mask, 4) == 0;
		for (int32 Index = 0; bUnmasks && Index < Size; ++Index)
		{
			bUnmasks = (Frame[Header.Num() + 4 + Index] ^ Mask[Index & 3]) == Data[Index];
		}
		TestTrue(*FString::Printf(TEXT("a %d-byte client frame has its header"), Size), Frame.Num() >= Header.Num()
			&& FMemory::Memcmp(Frame.GetData(), Header.GetData(), Header.Num()) == 0);
		TestTrue(*FString::Printf(TEXT("a %d-byte client frame carries the mask and unmasks to its data"), Size), bUnmasks);
	}

	// RFC 6455 1.3's own example key and answer.
	const FString Key = TEXT("dGhlIHNhbXBsZSBub25jZQ==");
	const FString Valid = TEXT("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n")
		TEXT("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\nSec-WebSocket-Protocol: opentunnel\r\n\r\n");
	auto Edited = [&Valid](const TCHAR* From, const TCHAR* To) { return Valid.Replace(From, To, ESearchCase::CaseSensitive); };
	TestTrue(TEXT("a full upgrade answer is accepted"), McpTunnelWire::AcceptsUpgrade(Valid, Key, TEXT("opentunnel")));
	TestTrue(TEXT("with no subprotocol chosen"), McpTunnelWire::AcceptsUpgrade(Edited(TEXT("Sec-WebSocket-Protocol: opentunnel\r\n"), TEXT("")), Key, TEXT("opentunnel")));
	TestTrue(TEXT("with Upgrade in a Connection token list, any case"), McpTunnelWire::AcceptsUpgrade(
		Edited(TEXT("Upgrade: websocket\r\nConnection: Upgrade"), TEXT("upgrade: WebSocket\r\nconnection: keep-alive, upgrade")), Key, TEXT("opentunnel")));
	TestTrue(TEXT("with no reason phrase"), McpTunnelWire::AcceptsUpgrade(Edited(TEXT("101 Switching Protocols"), TEXT("101")), Key, TEXT("opentunnel")));
	const FTunnelAnswerCase Refused[] = {
		{ TEXT("no Upgrade header"), Edited(TEXT("Upgrade: websocket\r\n"), TEXT("")) },
		{ TEXT("an upgrade to another protocol"), Edited(TEXT("Upgrade: websocket"), TEXT("Upgrade: h2c")) },
		{ TEXT("no Connection header"), Edited(TEXT("Connection: Upgrade\r\n"), TEXT("")) },
		{ TEXT("a Connection header without Upgrade"), Edited(TEXT("Connection: Upgrade"), TEXT("Connection: keep-alive")) },
		{ TEXT("status 1010"), Edited(TEXT("101 Switching"), TEXT("1010 Switching")) },
		{ TEXT("status 200"), Edited(TEXT("101 Switching Protocols"), TEXT("200 OK")) },
		{ TEXT("HTTP/1.0"), Edited(TEXT("HTTP/1.1"), TEXT("HTTP/1.0")) },
		{ TEXT("an accept for another key"), Edited(TEXT("s3pPLMBiTxaQ9kYGzzhZRbK+xOo="), TEXT("HSmrc0sMlYUkAGmm5OPpG2HaGWk=")) },
		{ TEXT("a second, wrong accept"), Edited(TEXT("\r\n\r\n"), TEXT("\r\nSec-WebSocket-Accept: HSmrc0sMlYUkAGmm5OPpG2HaGWk=\r\n\r\n")) },
		{ TEXT("a subprotocol not offered"), Edited(TEXT("Protocol: opentunnel"), TEXT("Protocol: other")) },
		{ TEXT("a subprotocol list"), Edited(TEXT("Protocol: opentunnel"), TEXT("Protocol: opentunnel, other")) },
		{ TEXT("an extension not offered"), Edited(TEXT("\r\n\r\n"), TEXT("\r\nSec-WebSocket-Extensions: permessage-deflate\r\n\r\n")) },
		{ TEXT("a header line with no colon"), Edited(TEXT("\r\n\r\n"), TEXT("\r\nbroken\r\n\r\n")) },
		{ TEXT("an empty answer"), FString() } };
	for (const FTunnelAnswerCase& Case : Refused)
	{
		TestFalse(*FString::Printf(TEXT("an answer with %s is refused"), Case.What), McpTunnelWire::AcceptsUpgrade(Case.Head, Key, TEXT("opentunnel")));
	}

	uint32 Conn = 0;
	int64 TimeSent = 0;
	auto Json = [](const TCHAR* Text)
	{
		const TSharedPtr<FJsonObject> Object = McpRemoteHttp::ParseJsonObject(Text);
		return Object.IsValid() ? Object.ToSharedRef() : MakeShared<FJsonObject>();
	};
	TestTrue(TEXT("conn 0 is an id"), McpTunnelWire::ConnId(*Json(TEXT("{\"conn\":0}")), Conn) && Conn == 0);
	TestTrue(TEXT("conn 2^32 - 1 is an id"), McpTunnelWire::ConnId(*Json(TEXT("{\"conn\":4294967295}")), Conn) && Conn == 4294967295u);
	const TCHAR* const BadConns[] = { TEXT("{\"conn\":-1}"), TEXT("{\"conn\":4294967296}"), TEXT("{\"conn\":1.5}"), TEXT("{\"conn\":\"7\"}"),
		TEXT("{\"conn\":true}"), TEXT("{\"conn\":null}"), TEXT("{\"conn\":1e300}"), TEXT("{}") };
	for (const TCHAR* Text : BadConns)
	{
		TestFalse(*FString::Printf(TEXT("%s has no connection id"), Text), McpTunnelWire::ConnId(*Json(Text), Conn));
	}
	TestTrue(TEXT("a millisecond time is whole"), McpTunnelWire::WholeNumber(*Json(TEXT("{\"time_sent\":1733800000000}")), TEXT("time_sent"), TimeSent)
		&& TimeSent == 1733800000000LL);
	TestTrue(TEXT("-2^63 fits"), McpTunnelWire::WholeNumber(*Json(TEXT("{\"t\":-9223372036854775808}")), TEXT("t"), TimeSent) && TimeSent == MIN_int64);
	const TCHAR* const BadTimes[] = { TEXT("{\"t\":0.5}"), TEXT("{\"t\":9223372036854775808}"), TEXT("{\"t\":1e19}"), TEXT("{\"t\":\"12\"}") };
	for (const TCHAR* Text : BadTimes)
	{
		TestFalse(*FString::Printf(TEXT("%s is not a whole int64"), Text), McpTunnelWire::WholeNumber(*Json(Text), TEXT("t"), TimeSent));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

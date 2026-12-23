// McpRemoteFetchTests.cpp — the rules an outbound fetch of a client's documents stands on: a URL anyone may name reaches
// only globally reachable addresses (IANA's special-purpose registries, IPv4 inside IPv6 judged as IPv4), and an answer
// is handed on only once its HTTP/1.1 framing (Content-Length, chunked, or a clean close) says it is whole.

#include "MCP/RemoteAccess/Net/McpRemoteAddress.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

namespace McpRemoteFetchTest
{
TArray<uint8> V4(uint8 A, uint8 B, uint8 C, uint8 D)
{
	return { A, B, C, D };
}

// Eight 16-bit groups, as written without the :: shorthand.
TArray<uint8> V6(std::initializer_list<uint16> Groups)
{
	TArray<uint8> Raw;
	for (const uint16 Group : Groups)
	{
		Raw.Append({ static_cast<uint8>(Group >> 8), static_cast<uint8>(Group & 0xFF) });
	}
	return Raw;
}

using McpRemoteHttp::EFraming;

EFraming Frame(const ANSICHAR* Text, bool bClosedCleanly, McpRemoteHttp::FAnswer& Out)
{
	FString Error;
	return McpRemoteHttp::FrameAnswer(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Text), FCStringAnsi::Strlen(Text)),
		bClosedCleanly, Out, Error);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteFetchAddressesTest,
	"EngineWire.RemoteAccess.Fetch.Addresses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteFetchAddressesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteFetchTest;
	// Nobody listens on this port of this machine: refused at once, on Windows after three knocks in two seconds.
	FString Refused;
	const double Dialled = FPlatformTime::Seconds();
	TestNull(TEXT("a closed port gives no connection"), McpRemoteAddress::Dial(TEXT("127.0.0.1"), 9, false, Refused));
	TestTrue(TEXT("told when it is refused, not when the wait for an answer ends (5 s)"), FPlatformTime::Seconds() - Dialled < 4.0);
	TestTrue(TEXT("and why"), Refused.Contains(TEXT("could not connect")));
	const TPair<const TCHAR*, TArray<uint8>> Reachable[] = {
		{ TEXT("8.8.8.8"), V4(8, 8, 8, 8) }, { TEXT("93.184.216.34"), V4(93, 184, 216, 34) },
		{ TEXT("100.63.255.255"), V4(100, 63, 255, 255) }, { TEXT("100.128.0.1"), V4(100, 128, 0, 1) },
		{ TEXT("172.32.0.1"), V4(172, 32, 0, 1) }, { TEXT("198.20.0.1"), V4(198, 20, 0, 1) },
		{ TEXT("192.0.0.9 (PCP anycast)"), V4(192, 0, 0, 9) }, { TEXT("192.0.0.10 (TURN anycast)"), V4(192, 0, 0, 10) },
		{ TEXT("192.31.196.1 (AS112)"), V4(192, 31, 196, 1) }, { TEXT("192.52.193.1 (AMT)"), V4(192, 52, 193, 1) },
		{ TEXT("223.255.255.254"), V4(223, 255, 255, 254) },
		{ TEXT("2606:4700:4700::1111"), V6({ 0x2606, 0x4700, 0x4700, 0, 0, 0, 0, 0x1111 }) },
		{ TEXT("2001:4860:4860::8888"), V6({ 0x2001, 0x4860, 0x4860, 0, 0, 0, 0, 0x8888 }) },
		{ TEXT("2001:1::1 (PCP anycast)"), V6({ 0x2001, 0x0001, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("2001:3::1 (AMT)"), V6({ 0x2001, 0x0003, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("2001:20::1 (ORCHIDv2)"), V6({ 0x2001, 0x0020, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("2620:4f:8000::1 (AS112)"), V6({ 0x2620, 0x004f, 0x8000, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("::ffff:8.8.8.8"), V6({ 0, 0, 0, 0, 0, 0xffff, 0x0808, 0x0808 }) },
		{ TEXT("64:ff9b::8.8.8.8"), V6({ 0x0064, 0xff9b, 0, 0, 0, 0, 0x0808, 0x0808 }) },
		{ TEXT("2002:808:808::1 (6to4 of 8.8.8.8)"), V6({ 0x2002, 0x0808, 0x0808, 0, 0, 0, 0, 0x0001 }) } };
	for (const TPair<const TCHAR*, TArray<uint8>>& Case : Reachable)
	{
		TestTrue(*FString::Printf(TEXT("%s is globally reachable"), Case.Key), McpRemoteAddress::IsGloballyReachable(Case.Value));
	}
	const TPair<const TCHAR*, TArray<uint8>> NotReachable[] = {
		{ TEXT("0.0.0.0"), V4(0, 0, 0, 0) }, { TEXT("0.1.2.3"), V4(0, 1, 2, 3) }, { TEXT("10.1.2.3"), V4(10, 1, 2, 3) },
		{ TEXT("100.64.0.1"), V4(100, 64, 0, 1) }, { TEXT("100.127.255.255"), V4(100, 127, 255, 255) },
		{ TEXT("127.0.0.1"), V4(127, 0, 0, 1) }, { TEXT("169.254.169.254"), V4(169, 254, 169, 254) },
		{ TEXT("172.16.0.1"), V4(172, 16, 0, 1) }, { TEXT("172.31.255.255"), V4(172, 31, 255, 255) },
		{ TEXT("192.0.0.8"), V4(192, 0, 0, 8) }, { TEXT("192.0.0.170"), V4(192, 0, 0, 170) },
		{ TEXT("192.0.2.1 (TEST-NET-1)"), V4(192, 0, 2, 1) }, { TEXT("192.88.99.1"), V4(192, 88, 99, 1) },
		{ TEXT("192.168.1.1"), V4(192, 168, 1, 1) }, { TEXT("198.18.0.1"), V4(198, 18, 0, 1) },
		{ TEXT("198.19.255.255"), V4(198, 19, 255, 255) }, { TEXT("198.51.100.7 (TEST-NET-2)"), V4(198, 51, 100, 7) },
		{ TEXT("203.0.113.9 (TEST-NET-3)"), V4(203, 0, 113, 9) }, { TEXT("224.0.0.1"), V4(224, 0, 0, 1) },
		{ TEXT("239.255.255.250"), V4(239, 255, 255, 250) }, { TEXT("240.0.0.1"), V4(240, 0, 0, 1) },
		{ TEXT("255.255.255.255"), V4(255, 255, 255, 255) },
		{ TEXT("::"), V6({ 0, 0, 0, 0, 0, 0, 0, 0 }) }, { TEXT("::1"), V6({ 0, 0, 0, 0, 0, 0, 0, 1 }) },
		{ TEXT("::8.8.8.8 (IPv4-compatible)"), V6({ 0, 0, 0, 0, 0, 0, 0x0808, 0x0808 }) },
		{ TEXT("::ffff:127.0.0.1"), V6({ 0, 0, 0, 0, 0, 0xffff, 0x7f00, 0x0001 }) },
		{ TEXT("::ffff:203.0.113.5"), V6({ 0, 0, 0, 0, 0, 0xffff, 0xcb00, 0x7105 }) },
		{ TEXT("64:ff9b::10.0.0.1"), V6({ 0x0064, 0xff9b, 0, 0, 0, 0, 0x0a00, 0x0001 }) },
		{ TEXT("64:ff9b:1::1 (local-use NAT64)"), V6({ 0x0064, 0xff9b, 0x0001, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("2002:c0a8:101::1 (6to4 of 192.168.1.1)"), V6({ 0x2002, 0xc0a8, 0x0101, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("100::1 (discard)"), V6({ 0x0100, 0, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("2001::1 (Teredo)"), V6({ 0x2001, 0, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("2001:2::1 (benchmarking)"), V6({ 0x2001, 0x0002, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("2001:10::1 (deprecated ORCHID)"), V6({ 0x2001, 0x0010, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("2001:db8::1"), V6({ 0x2001, 0x0db8, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("3fff::1"), V6({ 0x3fff, 0, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("5f00::1 (SRv6)"), V6({ 0x5f00, 0, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("fd12:3456::1"), V6({ 0xfd12, 0x3456, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("fe80::1"), V6({ 0xfe80, 0, 0, 0, 0, 0, 0, 0x0001 }) }, { TEXT("fec0::1"), V6({ 0xfec0, 0, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("ff02::1"), V6({ 0xff02, 0, 0, 0, 0, 0, 0, 0x0001 }) },
		{ TEXT("3 bytes"), TArray<uint8>({ 8, 8, 8 }) }, { TEXT("no bytes"), TArray<uint8>() } };
	for (const TPair<const TCHAR*, TArray<uint8>>& Case : NotReachable)
	{
		TestFalse(*FString::Printf(TEXT("%s is not globally reachable"), Case.Key), McpRemoteAddress::IsGloballyReachable(Case.Value));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteFetchFramingTest,
	"EngineWire.RemoteAccess.Fetch.Framing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteFetchFramingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteFetchTest;
	// Whole answers, each with the body {}.
	const ANSICHAR* const Whole[] = {
		"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}",
		"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}left over",
		"HTTP/1.1 200 OK\r\nContent-Length: 2\r\ncontent-length: 2, 2\r\n\r\n{}",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding:chunked\r\n\r\n1\r\n{\r\n1\r\n}\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\ntransfer-encoding:  Chunked \r\n\r\n2;name=value\r\n{}\r\n0\r\nX-Sum: 1\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: , chunked\r\n\r\n02 ;x\r\n{}\r\n000\r\n\r\n",
		"HTTP/1.1 200 OK\r\nContent-Length: 99\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding:\r\n chunked\r\n\r\n2\r\n{}\r\n0\r\n\r\n",
		"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 103 Early Hints\r\nLink: </a>\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}" };
	for (const ANSICHAR* Text : Whole)
	{
		McpRemoteHttp::FAnswer Answer;
		const FString Name = FString(ANSI_TO_TCHAR(Text)).Replace(TEXT("\r\n"), TEXT("|"));
		TestTrue(*FString::Printf(TEXT("'%s' is whole"), *Name), Frame(Text, false, Answer) == EFraming::Complete);
		TestTrue(*FString::Printf(TEXT("'%s' is 200 with the body {}"), *Name), Answer.Status == 200 && Answer.Text() == TEXT("{}"));
	}
	McpRemoteHttp::FAnswer Final;
	Frame(Whole[9], false, Final);
	TestEqual(TEXT("the head kept is the final answer's"), Final.Header(TEXT("Content-Length")), FString(TEXT("2")));

	// Not whole yet, even when the connection then ends: the body is never handed on short.
	const ANSICHAR* const Short[] = {
		"HTTP/1.1 200 OK\r\nContent-Le",
		"HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n{}",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\n" };
	for (const ANSICHAR* Text : Short)
	{
		McpRemoteHttp::FAnswer Answer;
		Answer.Status = 999;
		const FString Name = FString(ANSI_TO_TCHAR(Text)).Replace(TEXT("\r\n"), TEXT("|"));
		TestTrue(*FString::Printf(TEXT("'%s' needs more"), *Name), Frame(Text, false, Answer) == EFraming::NeedMore);
		TestTrue(*FString::Printf(TEXT("'%s' needs more after a clean close"), *Name), Frame(Text, true, Answer) == EFraming::NeedMore);
		TestEqual(*FString::Printf(TEXT("'%s' leaves the answer untouched"), *Name), Answer.Status, 999);
	}

	// Broken framing.
	const ANSICHAR* const Broken[] = {
		"SSH-2.0-OpenSSH_9.6\r\n\r\n", "HTTP/2 200\r\n\r\n", "HTTP/1.1 2OO OK\r\n\r\n", "HTTP/1.1 700 Odd\r\n\r\n",
		"HTTP/1.1 200 OK\r\nNo colon here\r\n\r\n",
		"HTTP/1.1 200 OK\r\nContent-Length: 2, 3\r\n\r\n{}", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\n{}",
		"HTTP/1.1 200 OK\r\nContent-Length: -2\r\n\r\n{}", "HTTP/1.1 200 OK\r\nContent-Length: two\r\n\r\n{}",
		"HTTP/1.1 200 OK\r\nContent-Length:\r\n\r\n{}", "HTTP/1.1 200 OK\r\nContent-Length: 99999999999\r\n\r\n{}",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\n{}", "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked, chunked\r\n\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nTransfer-Encoding: identity\r\n\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked;q=1\r\n\r\n0\r\n\r\n",
		"HTTP/1.0 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}XY0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\n{}\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n{}\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n-2\r\n{}\r\n0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFFFF\r\n{}\r\n0\r\n\r\n" };
	for (const ANSICHAR* Text : Broken)
	{
		McpRemoteHttp::FAnswer Answer;
		const FString Name = FString(ANSI_TO_TCHAR(Text)).Replace(TEXT("\r\n"), TEXT("|"));
		TestTrue(*FString::Printf(TEXT("'%s' is refused"), *Name), Frame(Text, true, Answer) == EFraming::Invalid);
	}

	// A body framed by the connection's end is whole only after a clean close.
	const ANSICHAR* const Closed = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n{}";
	McpRemoteHttp::FAnswer Answer;
	TestTrue(TEXT("a close-framed body needs the close"), Frame(Closed, false, Answer) == EFraming::NeedMore);
	TestTrue(TEXT("and is whole after a clean close"), Frame(Closed, true, Answer) == EFraming::Complete && Answer.Text() == TEXT("{}"));
	TestTrue(TEXT("204 has no body"), Frame("HTTP/1.1 204 No Content\r\n\r\n", false, Answer) == EFraming::Complete
		&& Answer.Status == 204 && Answer.Body.Num() == 0);
	TestTrue(TEXT("304 has no body"), Frame("HTTP/1.1 304 Not Modified\r\nContent-Length: 50\r\n\r\n", false, Answer) == EFraming::Complete
		&& Answer.Body.Num() == 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

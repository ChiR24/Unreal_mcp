// Copyright (c) 2025 EngineWire Contributors

#include "Transport/McpListenPort.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "IPAddress.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpListenPortTest, "EngineWire.Transport.PortAlone",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A port one listener has is refused to a second, and free again once the first closes: two editors held one port, and a
// call went to either.
bool FMcpListenPortTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
	bool bValidIp = false;
	Address->SetIp(TEXT("127.0.0.1"), bValidIp);
	Address->SetPort(0); // any free one
	const auto Open = [Sockets, &Address]()
	{
		FSocket* Socket = Sockets->CreateSocket(NAME_Stream, TEXT("McpListenPortTest"), Address->GetProtocolType());
		if (Socket && (!McpBindAlone(*Sockets, *Socket, *Address) || !Socket->Listen(1)))
		{
			Sockets->DestroySocket(Socket);
			Socket = nullptr;
		}
		return Socket;
	};
	const auto Close = [Sockets](FSocket* Socket)
	{
		if (Socket)
		{
			Socket->Close();
			Sockets->DestroySocket(Socket);
		}
	};
	FSocket* First = Open();
	if (!TestNotNull(TEXT("a listener on a free port"), First))
	{
		return false;
	}
	const int32 Port = First->GetPortNo();
	Address->SetPort(Port);
	TestTrue(TEXT("its port is taken"), McpPortTaken(TEXT("127.0.0.1"), Port));
	FSocket* Second = Open();
	TestNull(TEXT("a second listener does not get it"), Second);
	Close(Second);
	Close(First);
	TestFalse(TEXT("closed, it is free"), McpPortTaken(TEXT("127.0.0.1"), Port));
	FSocket* Third = Open();
	TestNotNull(TEXT("and can be had again at once"), Third);
	Close(Third);
	TestFalse(TEXT("a name is no address"), McpPortTaken(TEXT("not an address"), Port));
	return true;
}
#endif

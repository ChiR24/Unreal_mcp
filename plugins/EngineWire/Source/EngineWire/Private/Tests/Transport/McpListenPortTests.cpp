// Copyright (c) 2025 EngineWire Contributors

#include "Transport/McpListenPort.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EngineWireSettings.h"
#include "IPAddress.h"
#include "McpConnectionManager.h"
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

namespace McpListenerRetryTest
{
/** A connection manager that shall listen on a port another listener has; the settings go back when the test is over. */
struct FRun
{
	UEngineWireSettings* Settings = GetMutableDefault<UEngineWireSettings>();
	const bool bAlwaysListen = Settings->bAlwaysListen;
	const FString ListenPorts = Settings->ListenPorts;
	const float Delay = Settings->AutoReconnectDelay;
	const TSharedRef<FMcpConnectionManager> Manager = MakeShared<FMcpConnectionManager>();
	FSocket* Other = nullptr;
	const double Until = FPlatformTime::Seconds() + 10.0;

	void CloseOther()
	{
		if (Other)
		{
			Other->Close();
			ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Other);
			Other = nullptr;
		}
	}
	~FRun()
	{
		CloseOther();
		Manager->Stop();
		Settings->bAlwaysListen = bAlwaysListen;
		Settings->ListenPorts = ListenPorts;
		Settings->AutoReconnectDelay = Delay;
	}
};
} // namespace McpListenerRetryTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpListenerRetryTest, "EngineWire.Transport.ListenerRetry",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The WebSocket listener that finds its port taken is dropped, where each try left a dead one behind, and the port is tried
// again: free within half a minute, it is had.
bool FMcpListenerRetryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using McpListenerRetryTest::FRun;
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
	bool bValidIp = false;
	Address->SetIp(TEXT("127.0.0.1"), bValidIp);
	Address->SetPort(0); // any free one
	const TSharedRef<FRun> Run = MakeShared<FRun>();
	Run->Other = Sockets->CreateSocket(NAME_Stream, TEXT("McpListenerRetryTest"), Address->GetProtocolType());
	if (!TestTrue(TEXT("another listener has a port"), Run->Other && McpBindAlone(*Sockets, *Run->Other, *Address) && Run->Other->Listen(1)))
	{
		return false;
	}
	const int32 Port = Run->Other->GetPortNo();
	Run->Settings->bAlwaysListen = true;
	Run->Settings->ListenPorts = FString::FromInt(Port);
	Run->Settings->AutoReconnectDelay = 0.5f;
	AddExpectedError(TEXT("Automation bridge server error"), EAutomationExpectedErrorFlags::Contains, 0);
	Run->Manager->Initialize(Run->Settings);
	Run->Manager->Start();
	TestEqual(TEXT("one listener is started"), Run->Manager->GetActiveSocketCount(), 1);
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run, Port]()
	{
		const bool bLate = FPlatformTime::Seconds() >= Run->Until;
		if (Run->Other && (bLate || Run->Manager->GetActiveSocketCount() == 0))
		{
			TestFalse(TEXT("the one that did not open is dropped"), bLate);
			Run->CloseOther();
		}
		if (!bLate && !Run->Manager->GetListeningPorts().Contains(Port))
		{
			return false;
		}
		TestTrue(TEXT("once the port is free, a later try has it"), Run->Manager->GetListeningPorts().Contains(Port));
		TestEqual(TEXT("and no other is left of the tries"), Run->Manager->GetActiveSocketCount(), 1);
		return true;
	}));
	return true;
}
#endif

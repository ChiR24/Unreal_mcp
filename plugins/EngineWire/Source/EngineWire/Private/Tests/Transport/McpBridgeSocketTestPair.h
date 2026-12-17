#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

// A real connection over loopback for the bridge socket tests: the accepted end goes to the bridge connection, the client
// end plays the peer.
namespace McpBridgeSocketTest
{
struct FPair
{
	FSocket* Accepted = nullptr;
	FSocket* Client = nullptr;
};

inline void Destroy(FSocket*& Socket)
{
	if (Socket)
	{
		Socket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
		Socket = nullptr;
	}
}

// A connected loopback pair.
inline FPair OpenPair()
{
	ISocketSubsystem* Subsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FPair Pair;
	FSocket* Listener = Subsystem->CreateSocket(NAME_Stream, TEXT("EngineWire socket test listener"), NAME_None);
	TSharedRef<FInternetAddr> Address = Subsystem->CreateInternetAddr();
	bool bValidIp = false;
	Address->SetIp(TEXT("127.0.0.1"), bValidIp);
	Address->SetPort(0);
	if (Listener && bValidIp && Listener->Bind(*Address) && Listener->Listen(1))
	{
		Address->SetPort(Listener->GetPortNo());
		Pair.Client = Subsystem->CreateSocket(NAME_Stream, TEXT("EngineWire socket test peer"), NAME_None);
		if (Pair.Client && Pair.Client->Connect(*Address))
		{
			Pair.Accepted = Listener->Accept(TEXT("EngineWire socket test connection"));
		}
	}
	Destroy(Listener);
	if (!Pair.Accepted)
	{
		Destroy(Pair.Client);
	}
	return Pair;
}

inline TArray<uint8> UpgradeRequest()
{
	const FTCHARToUTF8 Text(TEXT("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
		"Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
		"Sec-WebSocket-Protocol: mcp-automation\r\n\r\n"));
	return TArray<uint8>(reinterpret_cast<const uint8*>(Text.Get()), Text.Length());
}

// Whether the connection ended on the peer's side within Seconds: a read finds the end (nothing, or an error).
inline bool PeerSeesEnd(FSocket* Client, double Seconds)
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
inline void PumpGameThread(TFunctionRef<bool()> Done, double Seconds)
{
	const double Deadline = FPlatformTime::Seconds() + Seconds;
	while (!Done() && FPlatformTime::Seconds() < Deadline)
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FPlatformProcess::Sleep(0.01f);
	}
}
} // namespace McpBridgeSocketTest
#endif

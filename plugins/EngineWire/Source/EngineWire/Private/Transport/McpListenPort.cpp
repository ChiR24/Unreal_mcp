// Copyright (c) 2025 EngineWire Contributors
//
// Taking a port for this editor alone.
//
// Windows needs nothing set for that: the connections a closed listener leaves do not hold the port there, and its
// SO_REUSEADDR lets a second program take a port in use. With it set, two editors listened on one port, both said they had
// started, and a call landed in either, in another project's editor too.
//
// Elsewhere those connections hold the port for about a minute (TIME_WAIT), so the address is reused, or a listener could
// not come back when switched off and on, or right after an editor restart. On Linux and Mac that also lets a second
// listener with the same option share the port, so who listens is asked first.
//
// ponytail: on Windows a listener on every address (0.0.0.0, an opt-in) and one on 127.0.0.1 can still hold one port, and
// local calls go to the narrower one. SO_EXCLUSIVEADDRUSE closes that, which FSocket does not offer.

#include "Transport/McpListenPort.h"

#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

bool McpPortTaken(ISocketSubsystem& Sockets, const FInternetAddr& Address)
{
	FSocket* Probe = Sockets.CreateSocket(NAME_Stream, TEXT("McpPortProbe"), Address.GetProtocolType());
	if (!Probe)
	{
		return false;
	}
#if PLATFORM_WINDOWS
	// Taken when a socket of its own cannot have it: asking who listens would wait here, where a refused connection is
	// tried again for seconds.
	const bool bTaken = !Probe->Bind(Address);
#else
	// Nothing listening answers at once on loopback; a listener too busy to answer within the wait is still a listener.
	Probe->SetNonBlocking(true);
	bool bTaken = Probe->Connect(Address);
	// On macOS poll reports a refused connect as a hangup, readable but not writable.
	if (bTaken && (Probe->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromMilliseconds(500)) ||
				   Probe->Wait(ESocketWaitConditions::WaitForRead, FTimespan::Zero())))
	{
		uint8 Byte = 0;
		int32 Read = 0;
		bTaken = Probe->Recv(&Byte, 1, Read); // refused: an error; connected: nothing to read yet
	}
#endif
	Probe->Close();
	Sockets.DestroySocket(Probe);
	return bTaken;
}

bool McpPortTaken(const FString& Host, const int32 Port)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets)
	{
		return false;
	}
	const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
	bool bValidIp = false;
	Address->SetIp(*Host, bValidIp);
	Address->SetPort(Port);
	return bValidIp && McpPortTaken(*Sockets, *Address);
}

bool McpBindAlone(ISocketSubsystem& Sockets, FSocket& Socket, const FInternetAddr& Address)
{
#if !PLATFORM_WINDOWS
	if (McpPortTaken(Sockets, Address))
	{
		return false;
	}
	Socket.SetReuseAddr(true);
#endif
	return Socket.Bind(Address);
}

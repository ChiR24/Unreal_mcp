#pragma once

// What the remote door tests share: a client on this machine that reaches the door the way a tunnel forwards an app.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace McpRemoteDoorTest
{
/** A connection to the door on 127.0.0.1, or null when it could not be made. */
inline FSocket* Connect(int32 Port)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedPtr<FInternetAddr> Address;
	if (Sockets)
	{
		Address = Sockets->CreateInternetAddr();
	}
	bool bValid = false;
	if (Address.IsValid())
	{
		Address->SetIp(TEXT("127.0.0.1"), bValid);
		Address->SetPort(Port);
	}
	FSocket* Socket = bValid ? Sockets->CreateSocket(NAME_Stream, TEXT("McpDoorTest"), Address->GetProtocolType()) : nullptr;
	if (Socket && !Socket->Connect(*Address))
	{
		Socket->Close();
		Sockets->DestroySocket(Socket);
		Socket = nullptr;
	}
	return Socket;
}

inline void Release(FSocket* Socket)
{
	if (Socket)
	{
		Socket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
	}
}

/** Sends one GET for Path naming Host and reads until the door ends the connection, for up to three seconds however
 *  slowly the answer comes: the whole reply, status line included, or empty when nothing answered. The door closes
 *  first, so the port keeps that connection for about a minute after (TIME_WAIT), as it does after any app's call. */
inline FString Ask(int32 Port, const FString& Host, const FString& Path)
{
	FSocket* Socket = Connect(Port);
	if (!Socket)
	{
		return FString();
	}
	TArray<uint8> Reply;
	const FTCHARToUTF8 Request(*FString::Printf(TEXT("GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n"), *Path, *Host));
	int32 Sent = 0;
	Socket->Send(reinterpret_cast<const uint8*>(Request.Get()), Request.Length(), Sent);
	const double Until = FPlatformTime::Seconds() + 3.0;
	uint8 Buffer[512];
	int32 Read = 0;
	while (FPlatformTime::Seconds() < Until)
	{
		if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(200)))
		{
			continue;   // nothing yet: keep waiting until the deadline
		}
		if (!Socket->Recv(Buffer, sizeof(Buffer), Read) || Read <= 0)
		{
			break;   // the door ended the connection
		}
		Reply.Append(Buffer, Read);
	}
	Release(Socket);
	if (Reply.Num() == 0)
	{
		return FString();
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Reply.GetData()), Reply.Num());
	return FString(Text.Length(), Text.Get());
}

/** True when this editor's door answered a request for its protected resource metadata (another program on the port
 *  is not it). */
inline bool Answers(int32 Port, const FString& Authority)
{
	return Ask(Port, Authority, TEXT("/.well-known/oauth-protected-resource/mcp")).Contains(TEXT("bearer_methods_supported"));
}
}
#endif

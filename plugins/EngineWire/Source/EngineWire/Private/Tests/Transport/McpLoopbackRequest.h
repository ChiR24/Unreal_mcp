#pragma once

// A request to this editor's own MCP port over a real loopback connection, for the tests that check what a client gets.

#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace McpLoopbackRequest
{
/** A POST to /mcp as a client writes it: the Host named, the extra header lines given, the body counted. */
inline FString PostTo(const FString& HostHeader, const TArray<FString>& HeaderLines, const FString& Body)
{
	FString Text = FString::Printf(TEXT("POST /mcp HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n")
		TEXT("Accept: application/json, text/event-stream\r\n"), *HostHeader);
	for (const FString& Line : HeaderLines)
	{
		Text += Line + TEXT("\r\n");
	}
	return Text + FString::Printf(TEXT("Content-Length: %d\r\n\r\n%s"), FTCHARToUTF8(*Body).Length(), *Body);
}

/** Sends one request to 127.0.0.1:Port over a real connection and answers the whole reply, head and body, which the
 *  server ends by closing the connection; what had come when Seconds ran out, or nothing when no one answered. */
inline FString ReplyTo(int32 Port, const FString& RequestText, double Seconds = 5.0)
{
	ISocketSubsystem* Subsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedPtr<FInternetAddr> Where = Subsystem ? Subsystem->CreateInternetAddr() : TSharedPtr<FInternetAddr>();
	bool bValid = false;
	if (Where.IsValid())
	{
		Where->SetIp(TEXT("127.0.0.1"), bValid);
		Where->SetPort(Port);
	}
	FSocket* Line = bValid ? Subsystem->CreateSocket(NAME_Stream, TEXT("McpLoopbackRequest"), Where->GetProtocolType()) : nullptr;
	if (!Line)
	{
		return FString();
	}
	TArray<uint8> Got;
	if (Line->Connect(*Where))
	{
		const FTCHARToUTF8 Bytes(*RequestText);
		int32 Sent = 0;
		Line->Send(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length(), Sent);
		const double GiveUp = FPlatformTime::Seconds() + Seconds;
		uint8 Chunk[1024];
		while (FPlatformTime::Seconds() < GiveUp)
		{
			if (!Line->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(200)))
			{
				continue;
			}
			int32 Count = 0;
			if (!Line->Recv(Chunk, sizeof(Chunk), Count) || Count <= 0)
			{
				break;   // the server ended the connection
			}
			Got.Append(Chunk, Count);
		}
	}
	Line->Close();
	Subsystem->DestroySocket(Line);
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Got.GetData()), Got.Num());
	return FString(Text.Length(), Text.Get());
}
} // namespace McpLoopbackRequest

#pragma once

// A request to this editor's own MCP port over a real loopback connection, for the tests that check what a client gets.

#include "CoreMinimal.h"
#include "Async/Async.h"
#include "Editor.h"
#include "EngineWireSettings.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Security/McpCapToken.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "MCP/Transport/McpNativeTransport.h"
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

/** This editor's own server, as a local client reaches it. */
struct FServer
{
	int32 Port = 0;       // 0: it serves none, or has no capability token yet
	TArray<FString> Head; // the header lines of every request: the content type and this editor's own token
};

inline FServer ThisEditor()
{
	FServer Server;
	const UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	const UEngineWireSettings* Settings = GetDefault<UEngineWireSettings>();
	const FString Token = McpCapabilityTokenStore::ResolveEffectiveToken(Settings, /*bAutoGenerate=*/false);
	if (Bridge && Bridge->NativeTransport && Bridge->NativeTransport->IsRunning() && !(Settings->bRequireCapabilityToken && Token.IsEmpty()))
	{
		Server.Port = Bridge->NativeTransport->GetListenPort();
		Server.Head.Add(TEXT("Content-Type: application/json"));
		if (!Token.IsEmpty()) Server.Head.Add(TEXT("X-MCP-Capability-Token: ") + Token);
	}
	return Server;
}

/** A call of the unreal tool with these arguments. MCP 2026-07-28 needs no session: the version rides in _meta and is
 *  mirrored into the headers. */
inline FString CallTo(const FServer& Server, const FString& Arguments)
{
	TArray<FString> Head = Server.Head;
	Head.Append({TEXT("MCP-Protocol-Version: 2026-07-28"), TEXT("Mcp-Method: tools/call"), TEXT("Mcp-Name: unreal")});
	return PostTo(FString::Printf(TEXT("127.0.0.1:%d"), Server.Port), Head, FString::Printf(
		TEXT(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"unreal","arguments":%s,"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{}}}})"),
		*Arguments));
}

/** The replies to Requests, sent one after the other from a thread of their own: an execute runs on the game thread,
 *  which must go on ticking meanwhile. */
inline TSharedRef<TFuture<TArray<FString>>> SendAll(const FServer& Server, const TArray<FString>& Requests)
{
	return MakeShared<TFuture<TArray<FString>>>(Async(EAsyncExecution::Thread, [Requests, Port = Server.Port]
	{
		TArray<FString> Replies;
		for (const FString& Request : Requests) Replies.Add(ReplyTo(Port, Request, 60.0));
		return Replies;
	}));
}
} // namespace McpLoopbackRequest

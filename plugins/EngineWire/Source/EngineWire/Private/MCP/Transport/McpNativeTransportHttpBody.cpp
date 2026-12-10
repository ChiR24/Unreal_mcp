#include "MCP/Transport/McpNativeTransportHttpBody.h"

#include "MCP/Transport/McpNativeTransportPrivate.h"

// Reads exactly Count bytes, taking only what is already there each time: a blocking Recv on a peer that sent its
// headers and then nothing never returned, so the deadline was never checked again and the worker was held.
bool McpHttpBody::ReadExact(FSocket* Socket, uint8* Dst, int32 Count, double Deadline)
{
	int32 Total = 0;
	while (Total < Count)
	{
		if (FPlatformTime::Seconds() > Deadline)
		{
			UE_LOG(LogMcpNativeTransport, Warning, TEXT("HTTP body read timeout"));
			return false;
		}
		uint32 Pending = 0;
		if (!Socket->HasPendingData(Pending))
		{
			FPlatformProcess::Sleep(0.001f);
			continue;
		}
		int32 BytesRead = 0;
		if (!Socket->Recv(Dst + Total, static_cast<int32>(FMath::Min<uint32>(Pending, static_cast<uint32>(Count - Total))), BytesRead)
			|| BytesRead <= 0)
		{
			UE_LOG(LogMcpNativeTransport, Warning, TEXT("HTTP body read: peer closed connection (read %d/%d)"), Total, Count);
			return false;
		}
		Total += BytesRead;
	}
	return true;
}

namespace
{
// One CRLF-ended line of a chunked body (a chunk size or a trailer), at most 1 KB, without its line end.
bool ReadLine(FSocket* Socket, FString& OutLine, double Deadline)
{
	TArray<uint8> Line;
	uint8 Byte = 0;
	while (Line.Num() < 1024)
	{
		if (!McpHttpBody::ReadExact(Socket, &Byte, 1, Deadline))
		{
			return false;
		}
		if (Byte == '\n')
		{
			if (Line.Num() > 0 && Line.Last() == '\r')
			{
				Line.Pop();
			}
			Line.Add(0);
			OutLine = ANSI_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Line.GetData()));
			return true;
		}
		Line.Add(Byte);
	}
	return false;
}

}

// Transfer-Encoding: chunked (RFC 9112 7.1): hex sizes, extensions after ';' ignored, trailers read and dropped. Clients
// that stream a body send it this way; read as Content-Length 0 it was taken for an empty request.
bool McpHttpBody::ReadChunked(FSocket* Socket, TArray<uint8>& Out, double Deadline)
{
	for (;;)
	{
		FString SizeLine;
		if (!ReadLine(Socket, SizeLine, Deadline))
		{
			return false;
		}
		FString Hex = SizeLine;
		SizeLine.Split(TEXT(";"), &Hex, nullptr);
		Hex.TrimStartAndEndInline();
		if (Hex.IsEmpty() || Hex.Len() > 7)
		{
			return false;
		}
		for (const TCHAR Ch : Hex)
		{
			if (!FChar::IsHexDigit(Ch))
			{
				return false;
			}
		}
		const int32 Size = static_cast<int32>(FParse::HexNumber(*Hex));
		if (Size > McpHttpBody::MaxBodySize - Out.Num())
		{
			UE_LOG(LogMcpNativeTransport, Warning, TEXT("Chunked HTTP body over %d bytes"), McpHttpBody::MaxBodySize);
			return false;
		}
		if (Size == 0)
		{
			break;
		}
		const int32 At = Out.Num();
		Out.AddUninitialized(Size);
		uint8 Crlf[2] = { 0, 0 };
		if (!McpHttpBody::ReadExact(Socket, Out.GetData() + At, Size, Deadline) || !McpHttpBody::ReadExact(Socket, Crlf, 2, Deadline)
			|| Crlf[0] != '\r' || Crlf[1] != '\n')
		{
			return false;
		}
	}
	for (FString Trailer; ReadLine(Socket, Trailer, Deadline);)
	{
		if (Trailer.IsEmpty())
		{
			return true;
		}
	}
	return false;
}

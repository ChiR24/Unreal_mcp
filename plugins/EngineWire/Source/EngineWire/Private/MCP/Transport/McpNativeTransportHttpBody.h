#pragma once

#include "CoreMinimal.h"

class FSocket;

// Reading an HTTP request's body off the native transport's socket: Content-Length bytes or chunked framing.
namespace McpHttpBody
{
	constexpr int32 MaxBodySize = 5 * 1024 * 1024;

	/** Reads exactly Count bytes before Deadline (FPlatformTime seconds); false on timeout or a closed peer. */
	bool ReadExact(FSocket* Socket, uint8* Dst, int32 Count, double Deadline);
	/** Reads a chunked body (RFC 9112 7.1) up to MaxBodySize, trailers dropped. */
	bool ReadChunked(FSocket* Socket, TArray<uint8>& Out, double Deadline);

	/**
	 * Whether a Content-Type header says the body is JSON: its media type, the text before any ';', is application/json
	 * in any letter case. The media type is compared whole, as a browser's own rule reads it: a page on another site may
	 * send "text/plain; application/json" without asking first, and that is text/plain.
	 */
	inline bool IsJsonContentType(const FString& ContentType)
	{
		FString MediaType = ContentType;
		int32 Semicolon = INDEX_NONE;
		if (MediaType.FindChar(TEXT(';'), Semicolon))
		{
			MediaType.LeftInline(Semicolon);
		}
		return MediaType.TrimStartAndEnd().Equals(TEXT("application/json"), ESearchCase::IgnoreCase);
	}
}

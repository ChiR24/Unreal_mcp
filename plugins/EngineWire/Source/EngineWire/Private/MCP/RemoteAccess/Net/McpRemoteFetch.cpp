#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteTlsClient.h"

// One HTTPS request on a connection of its own, read to its end. A client document (CIMD, a JWK set) comes from a URL
// anyone may name, so it is fetched with bPublicOnly and nothing is followed: the engine's HTTP module would follow
// redirects and resolve the host again, past the check.
namespace
{
// An HTTP/1.1 answer read to the end of the connection: its status, head and body (de-chunked).
bool ParseAnswer(const TArray<uint8>& Raw, McpRemoteHttp::FAnswer& Out)
{
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Raw.GetData()), FMath::Min(Raw.Num(), 16384));
	const FString Head(Text.Length(), Text.Get());
	const int32 End = Head.Find(TEXT("\r\n\r\n"));
	if (End == INDEX_NONE || !Head.StartsWith(TEXT("HTTP/1.")) || !LexTryParseString(Out.Status, *Head.Mid(9, 3)))
	{
		return false;
	}
	Out.Head = Head.Left(End);
	const int32 Start = FTCHARToUTF8(*Head.Left(End + 4)).Length();
	TArray<uint8> Body(Raw.GetData() + Start, Raw.Num() - Start);
	if (!Out.Head.Contains(TEXT("\r\nTransfer-Encoding: chunked"), ESearchCase::IgnoreCase))
	{
		Out.Body = MoveTemp(Body);
		return true;
	}
	for (int32 At = 0;;)
	{
		int32 LineEnd = At;
		while (LineEnd + 1 < Body.Num() && !(Body[LineEnd] == '\r' && Body[LineEnd + 1] == '\n'))
		{
			++LineEnd;
		}
		const FString SizeText(LineEnd - At, reinterpret_cast<const ANSICHAR*>(Body.GetData() + At));
		const int32 Size = static_cast<int32>(FParse::HexNumber(*SizeText));
		At = LineEnd + 2;
		if (Size <= 0 || At + Size > Body.Num())
		{
			return Size == 0;
		}
		Out.Body.Append(Body.GetData() + At, Size);
		At += Size + 2;
	}
}
}

namespace McpRemoteHttp
{
FString FAnswer::Header(const TCHAR* Name) const
{
	TArray<FString> Lines;
	Head.ParseIntoArray(Lines, TEXT("\r\n"));
	for (const FString& Line : Lines)
	{
		FString Key, Value;
		if (Line.Split(TEXT(":"), &Key, &Value) && Key.TrimEnd().Equals(Name, ESearchCase::IgnoreCase))
		{
			return Value.TrimStartAndEnd();
		}
	}
	return FString();
}

FString FAnswer::Text() const
{
	const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Body.GetData()), Body.Num());
	return FString(Converted.Length(), Converted.Get());
}

bool Send(const FRequest& Request, FAnswer& Out, FString& OutError)
{
	FString Rest;
	if (!Request.Url.StartsWith(TEXT("https://")) || Request.Url.Contains(TEXT("#")) || Request.Url.Len() > 2048)
	{
		OutError = TEXT("the URL must be https, with no fragment");
		return false;
	}
	FString Authority = Request.Url.Mid(8), Path = TEXT("/");
	if (Authority.Split(TEXT("/"), &Authority, &Rest))
	{
		Path += Rest;
	}
	FString Host = Authority, PortText;
	Authority.Split(TEXT(":"), &Host, &PortText);
	int32 Port = 443;
	if ((!PortText.IsEmpty() && !LexTryParseString(Port, *PortText)) || Host.IsEmpty() || Host.Contains(TEXT("@"))
		|| Host.StartsWith(TEXT("[")))
	{
		OutError = TEXT("the URL's host is not a DNS name");
		return false;
	}
	FMcpTlsClient Client;
	if (!Client.Connect(Host, Port, Request.bPublicOnly, OutError))
	{
		return false;
	}
	const FTCHARToUTF8 Body(*Request.Body);
	FString Head = FString::Printf(TEXT("%s %s HTTP/1.1\r\nHost: %s\r\nAccept: application/json\r\nUser-Agent: EngineWire\r\n")
		TEXT("Connection: close\r\n"), *Request.Method, *Path, *Authority);
	for (const TPair<FString, FString>& Header : Request.Headers)
	{
		Head += Header.Key + TEXT(": ") + Header.Value + TEXT("\r\n");
	}
	if (Request.Method != TEXT("GET"))
	{
		Head += FString::Printf(TEXT("Content-Length: %d\r\n"), Body.Length());
	}
	const FTCHARToUTF8 HeadUtf8(*(Head + TEXT("\r\n")));
	TArray<uint8> Raw;
	const double Deadline = FPlatformTime::Seconds() + Request.TimeoutSeconds;
	bool bEnded = !Client.Write(HeadUtf8.Get(), HeadUtf8.Length()) || (Body.Length() > 0 && !Client.Write(Body.Get(), Body.Length()));
	uint8 Buffer[16384];
	while (!bEnded && Raw.Num() <= Request.MaxBytes + 16384 && FPlatformTime::Seconds() < Deadline)
	{
		const int32 Read = Client.Read(Buffer, sizeof(Buffer), Deadline - FPlatformTime::Seconds());
		bEnded = Read < 0;
		Raw.Append(Buffer, FMath::Max(Read, 0));
	}
	if (Raw.Num() == 0 || !ParseAnswer(Raw, Out))
	{
		OutError = FString::Printf(TEXT("%s sent no HTTP answer"), *Host);
		return false;
	}
	if (Out.Body.Num() > Request.MaxBytes)
	{
		OutError = FString::Printf(TEXT("the answer is over %d bytes"), Request.MaxBytes);
		return false;
	}
	return true;
}

bool FetchJson(const FString& Url, int32 MaxBytes, TSharedPtr<FJsonObject>& OutObject, FString& OutError)
{
	FRequest Request;
	Request.Url = Url;
	Request.MaxBytes = MaxBytes;
	Request.TimeoutSeconds = 8.0;
	Request.bPublicOnly = true;
	FAnswer Answer;
	if (!Send(Request, Answer, OutError))
	{
		return false;
	}
	if (Answer.Status != 200)
	{
		OutError = FString::Printf(TEXT("the server answered HTTP %d (redirects are not followed)"), Answer.Status);
		return false;
	}
	OutObject = ParseJsonObject(Answer.Text());
	OutError = OutObject.IsValid() ? FString() : TEXT("the document is not a JSON object");
	return OutObject.IsValid();
}
}

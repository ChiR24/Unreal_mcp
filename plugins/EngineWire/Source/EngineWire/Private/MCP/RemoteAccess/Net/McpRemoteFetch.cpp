#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteTlsClient.h"

// One HTTPS request on a connection of its own, read until its framing says the answer is whole. A client document
// (CIMD, a JWK set) comes from a URL anyone may name, so it is fetched with bPublicOnly and nothing is followed: the
// engine's HTTP module would follow redirects and resolve the host again, past the check.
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
	FString Scheme, Authority, Path;
	if (Request.Url.Len() > 2048 || Request.Url.Contains(TEXT("#")) || !SplitUrl(Request.Url, Scheme, Authority, Path)
		|| Scheme != TEXT("https"))
	{
		OutError = TEXT("the URL must be https, with no fragment");
		return false;
	}
	Path = Path.StartsWith(TEXT("/")) ? Path : TEXT("/") + Path;  // a query may follow the host with no path between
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
	const double Deadline = FPlatformTime::Seconds() + Request.TimeoutSeconds;
	if (!Client.Write(HeadUtf8.Get(), HeadUtf8.Length(), Request.TimeoutSeconds)
		|| (Body.Length() > 0 && !Client.Write(Body.Get(), Body.Length(), Deadline - FPlatformTime::Seconds())))
	{
		OutError = FString::Printf(TEXT("could not send the request to %s"), *Host);
		return false;
	}
	// Read until the answer's own framing says it is whole; a short or broken answer is never handed on.
	TArray<uint8> Raw;
	uint8 Buffer[16384];
	EFraming Framing = EFraming::NeedMore;
	bool bEnded = false;
	FString FramingError;
	while (Framing == EFraming::NeedMore && !bEnded && Raw.Num() <= Request.MaxBytes + 16384 && FPlatformTime::Seconds() < Deadline)
	{
		const int32 Read = Client.Read(Buffer, sizeof(Buffer), Deadline - FPlatformTime::Seconds());
		bEnded = Read < 0;
		Raw.Append(Buffer, FMath::Max(Read, 0));
		Framing = Read != 0 ? FrameAnswer(Raw, bEnded && Client.ClosedCleanly(), Out, FramingError) : Framing;
	}
	if (Framing == EFraming::Complete && Out.Body.Num() <= Request.MaxBytes)
	{
		return true;
	}
	Out = FAnswer();
	OutError = Framing == EFraming::Invalid ? FString::Printf(TEXT("%s sent a malformed HTTP answer: %s"), *Host, *FramingError)
		: Framing == EFraming::Complete || Raw.Num() > Request.MaxBytes + 16384 ? FString::Printf(TEXT("the answer is over %d bytes"), Request.MaxBytes)
		: Raw.Num() == 0 ? FString::Printf(TEXT("%s sent no HTTP answer"), *Host)
		: bEnded ? FString::Printf(TEXT("the connection to %s ended before the whole answer came"), *Host)
		: FString::Printf(TEXT("%s did not send the whole answer in time"), *Host);
	return false;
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

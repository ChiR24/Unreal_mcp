#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"

#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
int32 HexValue(TCHAR Ch)
{
	return FChar::IsDigit(Ch) ? Ch - TEXT('0')
		: (Ch >= TEXT('a') && Ch <= TEXT('f')) ? Ch - TEXT('a') + 10
		: (Ch >= TEXT('A') && Ch <= TEXT('F')) ? Ch - TEXT('A') + 10 : -1;
}

// Splits an absolute URL into scheme, authority and the rest; false when it is not one.
bool SplitUrl(const FString& Url, FString& OutScheme, FString& OutAuthority, FString& OutRest)
{
	if (!Url.Split(TEXT("://"), &OutScheme, &OutAuthority) || OutScheme.IsEmpty())
	{
		return false;
	}
	OutScheme = OutScheme.ToLower();
	int32 Cut = INDEX_NONE;
	for (int32 Index = 0; Index < OutAuthority.Len() && Cut == INDEX_NONE; ++Index)
	{
		const TCHAR Ch = OutAuthority[Index];
		Cut = (Ch == TEXT('/') || Ch == TEXT('?') || Ch == TEXT('#')) ? Index : INDEX_NONE;
	}
	OutRest = Cut == INDEX_NONE ? FString() : OutAuthority.Mid(Cut);
	OutAuthority = Cut == INDEX_NONE ? OutAuthority : OutAuthority.Left(Cut);
	return !OutAuthority.IsEmpty();
}
}

namespace McpRemoteHttp
{
TMap<FString, FString> ParseForm(const FString& Encoded, bool* bOutRepeated)
{
	TMap<FString, FString> Out;
	TArray<FString> Pairs;
	Encoded.ParseIntoArray(Pairs, TEXT("&"), true);
	for (const FString& Pair : Pairs)
	{
		FString Key = Pair;
		FString Value;
		Pair.Split(TEXT("="), &Key, &Value);
		Key = UrlDecode(Key);
		if (Out.Contains(Key))
		{
			if (bOutRepeated)
			{
				*bOutRepeated = true;
			}
			continue;
		}
		Out.Add(Key, UrlDecode(Value));
	}
	return Out;
}

FString UrlDecode(const FString& In)
{
	TArray<uint8> Bytes;
	for (int32 Index = 0; Index < In.Len(); ++Index)
	{
		const TCHAR Ch = In[Index];
		if (Ch == TEXT('+'))
		{
			Bytes.Add(' ');
		}
		else if (Ch == TEXT('%') && Index + 2 < In.Len() && HexValue(In[Index + 1]) >= 0 && HexValue(In[Index + 2]) >= 0)
		{
			Bytes.Add(static_cast<uint8>(HexValue(In[Index + 1]) * 16 + HexValue(In[Index + 2])));
			Index += 2;
		}
		else
		{
			const FTCHARToUTF8 Utf8(FString(1, &In[Index]));
			Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		}
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	return FString(Text.Length(), Text.Get());
}

FString UrlEncode(const FString& In)
{
	FString Out;
	const FTCHARToUTF8 Utf8(*In);
	for (int32 Index = 0; Index < Utf8.Length(); ++Index)
	{
		const uint8 Byte = static_cast<uint8>(Utf8.Get()[Index]);
		const bool bPlain = FChar::IsAlnum(static_cast<TCHAR>(Byte)) && Byte < 128;
		if (bPlain || Byte == '-' || Byte == '_' || Byte == '.' || Byte == '~')
		{
			Out.AppendChar(static_cast<TCHAR>(Byte));
		}
		else
		{
			Out += FString::Printf(TEXT("%%%02X"), Byte);
		}
	}
	return Out;
}

FString HtmlEscape(const FString& In)
{
	return In.Replace(TEXT("&"), TEXT("&amp;")).Replace(TEXT("<"), TEXT("&lt;")).Replace(TEXT(">"), TEXT("&gt;"))
		.Replace(TEXT("\""), TEXT("&quot;")).Replace(TEXT("'"), TEXT("&#39;"));
}

FString JsonText(const TSharedRef<FJsonObject>& Object)
{
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Object, Writer);
	return Out;
}

TSharedPtr<FJsonObject> ParseJsonObject(const FString& Text)
{
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	return FJsonSerializer::Deserialize(Reader, Object) ? Object : nullptr;
}

FString Str(const FJsonObject& Object, const TCHAR* Field)
{
	FString Value;
	Object.TryGetStringField(Field, Value);
	return Value;
}

FMcpRemoteReply Json(int32 Status, const TSharedRef<FJsonObject>& Object)
{
	FMcpRemoteReply Reply;
	Reply.Status = Status;
	Reply.Body = JsonText(Object);
	Reply.Headers.Add(TEXT("Cache-Control"), TEXT("no-store"));
	Reply.Headers.Add(TEXT("Pragma"), TEXT("no-cache"));
	Reply.Headers.Add(TEXT("Access-Control-Allow-Origin"), TEXT("*"));
	Reply.Headers.Add(TEXT("Access-Control-Allow-Headers"), TEXT("Authorization, Content-Type, MCP-Protocol-Version"));
	return Reply;
}

FMcpRemoteReply OAuthError(int32 Status, const FString& Error, const FString& Description)
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("error"), Error);
	Body->SetStringField(TEXT("error_description"), Description);
	return Json(Status, Body);
}

FMcpRemoteReply Html(int32 Status, const FString& Page, const FString& FormTargets)
{
	FMcpRemoteReply Reply;
	Reply.Status = Status;
	Reply.ContentType = TEXT("text/html; charset=utf-8");
	Reply.Body = Page;
	Reply.Headers.Add(TEXT("Content-Security-Policy"), FString::Printf(TEXT("default-src 'none'; style-src 'unsafe-inline'; ")
		TEXT("img-src https: data:; form-action 'self' %s; frame-ancestors 'none'; base-uri 'none'"), *FormTargets));
	Reply.Headers.Add(TEXT("X-Frame-Options"), TEXT("DENY"));
	Reply.Headers.Add(TEXT("X-Content-Type-Options"), TEXT("nosniff"));
	Reply.Headers.Add(TEXT("Referrer-Policy"), TEXT("no-referrer"));
	Reply.Headers.Add(TEXT("Cache-Control"), TEXT("no-store"));
	return Reply;
}

FMcpRemoteReply Redirect(const FString& Location)
{
	FMcpRemoteReply Reply;
	Reply.Status = 303;
	Reply.ContentType = TEXT("text/plain");
	Reply.Headers.Add(TEXT("Location"), Location);
	Reply.Headers.Add(TEXT("Cache-Control"), TEXT("no-store"));
	Reply.Headers.Add(TEXT("Referrer-Policy"), TEXT("no-referrer"));
	return Reply;
}

FString WithQuery(const FString& Location, const TArray<TPair<FString, FString>>& Params)
{
	FString Out = Location;
	FString Fragment;
	Location.Split(TEXT("#"), &Out, &Fragment);
	for (const TPair<FString, FString>& Param : Params)
	{
		Out += (Out.Contains(TEXT("?")) ? TEXT("&") : TEXT("?")) + UrlEncode(Param.Key) + TEXT("=") + UrlEncode(Param.Value);
	}
	return Out;
}

FString OriginOf(const FString& Url)
{
	FString Scheme, Authority, Rest;
	return SplitUrl(Url, Scheme, Authority, Rest) ? Scheme + TEXT("://") + Authority.ToLower() : FString();
}

bool IsAcceptableRedirect(const FString& Uri)
{
	FString Scheme, Authority, Rest;
	if (Uri.Len() > 2048 || !SplitUrl(Uri, Scheme, Authority, Rest) || Uri.Contains(TEXT("#")) || Authority.Contains(TEXT("@")))
	{
		return false;
	}
	for (const TCHAR Ch : Uri)
	{
		if (Ch <= 32 || Ch == TEXT('<') || Ch == TEXT('>') || Ch == TEXT('"') || Ch == 127)
		{
			return false;
		}
	}
	return Scheme == TEXT("https") || (Scheme == TEXT("http") && McpRemoteConfig::IsLoopbackHost(Authority));
}

bool IsLoopbackRedirect(const FString& Uri)
{
	FString Scheme, Authority, Rest;
	return SplitUrl(Uri, Scheme, Authority, Rest) && McpRemoteConfig::IsLoopbackHost(Authority);
}

bool RedirectMatches(const FString& Registered, const FString& Presented)
{
	if (Registered.Equals(Presented, ESearchCase::CaseSensitive))
	{
		return true;
	}
	FString SchemeA, AuthA, RestA, SchemeB, AuthB, RestB;
	if (!SplitUrl(Registered, SchemeA, AuthA, RestA) || !SplitUrl(Presented, SchemeB, AuthB, RestB)
		|| SchemeA != TEXT("http") || SchemeB != TEXT("http") || !McpRemoteConfig::IsLoopbackHost(AuthA))
	{
		return false;
	}
	// The loopback host must be the same one (localhost is not 127.0.0.1); only the port may differ.
	const auto HostOf = [](const FString& Authority)
	{
		int32 End = INDEX_NONE;
		if (Authority.StartsWith(TEXT("[")))
		{
			return Authority.FindChar(TEXT(']'), End) ? Authority.Left(End + 1) : Authority;
		}
		FString Host = Authority, Port;
		Authority.Split(TEXT(":"), &Host, &Port);
		return Host;
	};
	const FString HostA = HostOf(AuthA), HostB = HostOf(AuthB);
	return HostA.Equals(HostB, ESearchCase::IgnoreCase) && RestA.Equals(RestB, ESearchCase::CaseSensitive);
}
}

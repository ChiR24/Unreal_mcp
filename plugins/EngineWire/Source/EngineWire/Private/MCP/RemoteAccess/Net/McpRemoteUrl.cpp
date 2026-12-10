#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"

#include "MCP/RemoteAccess/McpRemoteConfig.h"

// URL rules of the authorization server: an origin, and which redirect URIs an app may register and return to.
namespace
{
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

// An authority a browser can open: a DNS name or IPv4 address, or an IPv6 address in brackets, then a port of 1 to
// 65535 when a colon names one. No user info.
bool IsValidAuthority(const FString& Authority)
{
	const bool bBracketed = Authority.StartsWith(TEXT("["));
	FString Host = Authority;
	FString Port;
	bool bPort = false;
	if (bBracketed)
	{
		int32 Close = INDEX_NONE;
		if (!Authority.FindChar(TEXT(']'), Close))
		{
			return false;
		}
		Host = Authority.Mid(1, Close - 1);
		Port = Authority.Mid(Close + 1);
		bPort = Port.RemoveFromStart(TEXT(":"));
		if (!bPort && !Port.IsEmpty())
		{
			return false;
		}
	}
	else
	{
		bPort = Authority.Split(TEXT(":"), &Host, &Port);
	}
	bool bValid = !Host.IsEmpty() && Host[0] != TEXT('.') && Host[0] != TEXT('-') && (!bBracketed || Host.Contains(TEXT(":")));
	for (const TCHAR Ch : Host)
	{
		const bool bNameChar = Ch < 128 && (FChar::IsAlnum(Ch) || Ch == TEXT('.') || Ch == TEXT('-'));
		const bool bAddressChar = Ch < 128 && (FChar::IsHexDigit(Ch) || Ch == TEXT(':') || Ch == TEXT('.'));
		bValid = bValid && (bBracketed ? bAddressChar : bNameChar);
	}
	int32 Number = 0;
	for (const TCHAR Ch : Port)
	{
		bValid = bValid && Ch >= TEXT('0') && Ch <= TEXT('9');
		Number = FMath::Min(Number * 10 + (Ch - TEXT('0')), 100000);
	}
	return bValid && (!bPort || (Port.Len() <= 5 && Number >= 1 && Number <= 65535));
}
}

namespace McpRemoteHttp
{
FString OriginOf(const FString& Url)
{
	FString Scheme, Authority, Rest;
	return SplitUrl(Url, Scheme, Authority, Rest) ? Scheme + TEXT("://") + Authority.ToLower() : FString();
}

bool IsAcceptableRedirect(const FString& Uri)
{
	FString Scheme, Authority, Rest;
	if (Uri.Len() > 2048 || !SplitUrl(Uri, Scheme, Authority, Rest) || Uri.Contains(TEXT("#")) || !IsValidAuthority(Authority))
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
	// The address the browser is sent to must be one it can open, whatever was registered.
	if (!IsAcceptableRedirect(Presented))
	{
		return false;
	}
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

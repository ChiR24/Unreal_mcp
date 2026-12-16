// The address rules of remote access (declared in McpRemoteConfig.h): the public URL and Tunnel Server, the Host header
// a request names, loopback, and the paths the remote door serves as MCP endpoints.
#include "MCP/RemoteAccess/McpRemoteConfig.h"

namespace
{
const TCHAR ConnectPrefix[] = TEXT("/connect/");
constexpr int32 ConnectPrefixLength = UE_ARRAY_COUNT(ConnectPrefix) - 1;

bool IsHostChar(TCHAR Ch)
{
	return FChar::IsAlnum(Ch) || Ch == TEXT('.') || Ch == TEXT('-');
}

// The host part of a Host header or authority: "[::1]:3000" -> "[::1]", "a.b:443" -> "a.b".
FString RemoteHostOnly(const FString& Authority, FString* OutPort = nullptr)
{
	FString Host = Authority;
	FString Port;
	if (Host.StartsWith(TEXT("[")))
	{
		int32 End = INDEX_NONE;
		if (Host.FindChar(TEXT(']'), End))
		{
			Port = Host.Mid(End + 1);
			Host = Host.Left(End + 1);
			Port.RemoveFromStart(TEXT(":"));
		}
	}
	else
	{
		Authority.Split(TEXT(":"), &Host, &Port);
		if (Host.IsEmpty())
		{
			Host = Authority;
		}
	}
	if (OutPort)
	{
		*OutPort = Port;
	}
	return Host.ToLower();
}

// A port as RFC 3986 writes one, digits only (leading zeros too), from 1 to 65535.
bool ParsePortNumber(const FString& Text, int32& OutPort)
{
	int32 Value = 0;
	for (const TCHAR Ch : Text)
	{
		if (Ch < TEXT('0') || Ch > TEXT('9'))
		{
			return false;
		}
		Value = Value * 10 + (Ch - TEXT('0'));
		if (Value > 65535)
		{
			return false;
		}
	}
	OutPort = Value;
	return !Text.IsEmpty() && Value >= 1;
}

// host[:port] as authorities are compared: the port a plain number, left out when it is the scheme's default (an empty
// port, as in "host:", is the default too). False when the port is not a port.
bool NormalAuthority(const FString& Host, const FString& Port, int32 DefaultPort, FString& OutAuthority)
{
	int32 Number = DefaultPort;
	if (!Port.IsEmpty() && !ParsePortNumber(Port, Number))
	{
		return false;
	}
	OutAuthority = Number == DefaultPort ? Host : FString::Printf(TEXT("%s:%d"), *Host, Number);
	return true;
}
}

namespace McpRemoteConfig
{
bool ParsePublicUrl(const FString& In, FString& OutOrigin, FString& OutAuthority, FString& OutError)
{
	FString Scheme;
	FString Rest;
	if (!In.Split(TEXT("://"), &Scheme, &Rest))
	{
		OutError = TEXT("it must start with https://");
		return false;
	}
	Scheme = Scheme.ToLower();
	Rest.RemoveFromEnd(TEXT("/"));
	if (Rest.IsEmpty() || Rest.Contains(TEXT("/")) || Rest.Contains(TEXT("?")) || Rest.Contains(TEXT("#"))
		|| Rest.Contains(TEXT("@")))
	{
		OutError = TEXT("give the address alone, with no path, query or user name");
		return false;
	}
	FString Port;
	const FString Host = RemoteHostOnly(Rest, &Port);
	if (Host.IsEmpty() || Host.StartsWith(TEXT("[")) || Host.StartsWith(TEXT(".")) || Host.StartsWith(TEXT("-")))
	{
		OutError = TEXT("the host name is missing or not a DNS name");
		return false;
	}
	for (const TCHAR Ch : Host)
	{
		if (!IsHostChar(Ch))
		{
			OutError = TEXT("the host name may hold only letters, digits, dots and hyphens");
			return false;
		}
	}
	// OAuth 2.1 requires https for every endpoint but a loopback one, which never leaves this machine.
	if (Scheme != TEXT("https") && !(Scheme == TEXT("http") && IsLoopbackHost(Host)))
	{
		OutError = TEXT("it must be https (http only for localhost)");
		return false;
	}
	FString Authority;
	if (!NormalAuthority(Host, Port, Scheme == TEXT("https") ? 443 : 80, Authority))
	{
		OutError = TEXT("the port is not a number from 1 to 65535");
		return false;
	}
	OutAuthority = Authority;
	OutOrigin = Scheme + TEXT("://") + OutAuthority;
	return true;
}

bool ParseTunnelServer(const FString& In, FString& OutOrigin, FString& OutError)
{
	FString Authority;
	if (!In.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase))
	{
		OutError = TEXT("it must be https, also on this machine: the built-in tunnel reaches its server only over TLS");
		return false;
	}
	return ParsePublicUrl(In, OutOrigin, Authority, OutError);
}

bool HostMatches(const FString& HostHeader, const FMcpRemoteConfig& Config)
{
	if (!Config.bEnabled)
	{
		return false;
	}
	FString Port;
	const FString Host = RemoteHostOnly(HostHeader.TrimStartAndEnd(), &Port);
	FString Named;
	return NormalAuthority(Host, Port, Config.Origin.StartsWith(TEXT("https:")) ? 443 : 80, Named)
		&& Named.Equals(Config.Authority, ESearchCase::CaseSensitive);
}

bool NamesRemoteDoor(const FString& HostHeader, bool bForwarded, const FMcpRemoteConfig& Config)
{
	return !Config.Authority.IsEmpty() && HostMatches(HostHeader, Config) && (bForwarded || !IsLoopbackHost(Config.Authority));
}

bool IsLoopbackHost(const FString& HostHeader)
{
	const FString Named = HostHeader.TrimStartAndEnd();
	const FString Host = RemoteHostOnly(Named);
	// What follows the host is nothing or ":<port>". RemoteHostOnly reads "localhost:evil" and "[::1]evil.test" as a
	// loopback host with a port text; neither is an address, no client sends one, and the Origin rule refuses both.
	const FString After = Named.Mid(Host.Len());
	int32 Port = 0;
	if (!After.IsEmpty() && !(After.StartsWith(TEXT(":")) && (After.Len() == 1 || ParsePortNumber(After.Mid(1), Port))))
	{
		return false;
	}
	bool bDotted = Host.StartsWith(TEXT("127.")) && Host.Len() <= 15;
	for (const TCHAR Ch : Host)
	{
		bDotted = bDotted && ((Ch >= TEXT('0') && Ch <= TEXT('9')) || Ch == TEXT('.'));   // ASCII digits: FChar::IsDigit takes others
	}
	// An empty or missing Host names no machine at all (HTTP/1.1 requires one): it is not this machine's name.
	return Host == TEXT("localhost") || Host == TEXT("[::1]") || Host == TEXT("::1") || bDotted;
}

bool IsForwardingHeader(const FString& Name)
{
	// The de-facto family every reverse proxy and tunnel uses (For, Host, Proto, Port, Server, Prefix...).
	if (Name.StartsWith(TEXT("X-Forwarded-"), ESearchCase::IgnoreCase))
	{
		return true;
	}
	// RFC 7239 and RFC 9110 7.6.3, nginx's convention, and the client-address headers of the common edges and meshes.
	static const TCHAR* const Names[] = { TEXT("Forwarded"), TEXT("Via"), TEXT("X-Real-IP"), TEXT("X-Client-IP"),
		TEXT("X-Original-Host"), TEXT("X-Original-Forwarded-For"), TEXT("CF-Connecting-IP"), TEXT("True-Client-IP"),
		TEXT("Fastly-Client-IP"), TEXT("Fly-Client-IP"), TEXT("X-Envoy-External-Address"), TEXT("X-Azure-ClientIP") };
	for (const TCHAR* Known : Names)
	{
		if (Name.Equals(Known, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

int32 FindConnectCode(const FString& Path)
{
	const int32 At = Path.Find(ConnectPrefix, ESearchCase::IgnoreCase);
	return At == INDEX_NONE ? INDEX_NONE : At + ConnectPrefixLength;
}

bool IsMcpPath(const FString& Path)
{
	if (Path.Equals(TEXT("/mcp"), ESearchCase::CaseSensitive))
	{
		return true;
	}
	const FString Code = FindConnectCode(Path) == ConnectPrefixLength ? Path.Mid(ConnectPrefixLength) : FString();
	bool bCode = Code.Len() >= 16 && Code.Len() <= 64;
	for (const TCHAR Ch : Code)
	{
		bCode &= (FChar::IsAlnum(Ch) && Ch < 128) || Ch == TEXT('-') || Ch == TEXT('_');
	}
	return bCode;
}
}

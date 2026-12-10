// The tunnel's files in Saved/MCP/tunnel/<server host>/. Each one is written whole to <name>.tmp and moved over the old
// one.
#include "MCP/RemoteAccess/Tunnel/McpTunnelIdentity.h"

#include "HAL/FileManager.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if PLATFORM_LINUX || PLATFORM_MAC
#include <sys/stat.h>
#endif

namespace
{
FString ReadPart(const FString& Directory, const TCHAR* Name)
{
	FString Text;
	FFileHelper::LoadFileToString(Text, *FPaths::Combine(Directory, Name));
	return Text;
}

// Secrets (the token, the private key, the route) are readable by this account only, as OpenTunnel's own clients keep
// them. A failed write leaves the file before it as it was.
bool WritePart(const FString& Directory, const TCHAR* Name, const FString& Text, bool bSecret = false)
{
	IFileManager& Files = IFileManager::Get();
	const FString Path = FPaths::Combine(Directory, Name);
	const FString Temp = Path + TEXT(".tmp");
	if (!Files.MakeDirectory(*Directory, true) || !FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return false;
	}
#if PLATFORM_LINUX || PLATFORM_MAC
	if (bSecret && chmod(TCHAR_TO_UTF8(*FPaths::ConvertRelativePathToFull(Temp)), S_IRUSR | S_IWUSR) != 0)
	{
		Files.Delete(*Temp);
		return false;
	}
#endif
	return Files.Move(*Path, *Temp, true, true);
}

bool DeletePart(const FString& Directory, const TCHAR* Name)
{
	return IFileManager::Get().Delete(*FPaths::Combine(Directory, Name), false, true, true);
}

bool IsHostname(const FString& Name)
{
	bool bValid = Name.Len() > 3 && Name.Len() < 254 && Name.Contains(TEXT("."));
	for (const TCHAR Ch : Name)
	{
		bValid &= (FChar::IsLower(Ch) || FChar::IsDigit(Ch) || Ch == TEXT('.') || Ch == TEXT('-')) && Ch < 128;
	}
	return bValid;
}

bool IsRouteLabel(const FString& Label)
{
	bool bValid = Label.Len() >= 16 && Label.Len() <= 63;
	for (const TCHAR Ch : Label)
	{
		bValid &= (FChar::IsLower(Ch) || FChar::IsDigit(Ch)) && Ch < 128;
	}
	return bValid;
}
}

namespace McpTunnelStore
{
FString Directory(const FString& Api)
{
	FString Host = Api;
	Host.RemoveFromStart(TEXT("https://"));
	Host.Split(TEXT("/"), &Host, nullptr);
	FString Safe;
	for (const TCHAR Ch : Host.ToLower())
	{
		Safe.AppendChar((FChar::IsAlnum(Ch) && Ch < 128) || Ch == TEXT('.') || Ch == TEXT('-') ? Ch : TEXT('_'));
	}
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("tunnel"), Safe);
}

FString MetadataJson(const FMcpTunnelIdentity& Identity)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), Identity.Id);
	Json->SetStringField(TEXT("hostname"), Identity.Hostname);
	return McpRemoteHttp::JsonText(Json);
}

bool ReadMetadata(const FString& Text, FMcpTunnelIdentity& Out)
{
	const TSharedPtr<FJsonObject> Json = McpRemoteHttp::ParseJsonObject(Text);
	if (!Json.IsValid())
	{
		return false;
	}
	Out.Id = McpRemoteHttp::Str(*Json, TEXT("id"));
	Out.Hostname = McpRemoteHttp::Str(*Json, TEXT("hostname"));
	return true;
}

FString CertificateJson(const FMcpTunnelIdentity& Identity)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("certificate"), Identity.CertificatePem);
	Json->SetStringField(TEXT("chain"), Identity.ChainPem);
	return McpRemoteHttp::JsonText(Json);
}

bool ReadCertificate(const FString& Text, FMcpTunnelIdentity& Out)
{
	const TSharedPtr<FJsonObject> Json = McpRemoteHttp::ParseJsonObject(Text);
	const FString Certificate = Json.IsValid() ? McpRemoteHttp::Str(*Json, TEXT("certificate")) : FString();
	if (Certificate.IsEmpty())
	{
		return false;
	}
	Out.CertificatePem = Certificate;
	Out.ChainPem = McpRemoteHttp::Str(*Json, TEXT("chain"));
	return true;
}

FMcpTunnelIdentity Load(const FString& Directory)
{
	FMcpTunnelIdentity Out;
	ReadMetadata(ReadPart(Directory, TEXT("tunnel.json")), Out);
	Out.Token = ReadPart(Directory, TEXT("token")).TrimStartAndEnd();
	Out.PrivateKeyPem = ReadPart(Directory, TEXT("private-key.pem"));
	Out.CsrPem = ReadPart(Directory, TEXT("csr.pem"));
	if (!ReadCertificate(ReadPart(Directory, TEXT("certificate.json")), Out))
	{
		// Saved before the certificate and its chain shared one file; the next save moves them into it.
		Out.CertificatePem = ReadPart(Directory, TEXT("certificate.pem"));
		Out.ChainPem = ReadPart(Directory, TEXT("chain.pem"));
	}
	McpTunnelKeys::CertificateExpiry(Out.CertificatePem, Out.CertificateExpiry);
	return Out;
}

bool SavePending(const FString& Directory, const FMcpTunnelIdentity& Identity)
{
	// A certificate left from an earlier tunnel goes first (it would not match this key), and tunnel.json last: a
	// directory that has it holds everything needed to bind the key.
	return DeletePart(Directory, TEXT("certificate.json")) && DeletePart(Directory, TEXT("certificate.pem"))
		&& DeletePart(Directory, TEXT("chain.pem")) && WritePart(Directory, TEXT("token"), Identity.Token, true)
		&& WritePart(Directory, TEXT("private-key.pem"), Identity.PrivateKeyPem, true) && WritePart(Directory, TEXT("csr.pem"), Identity.CsrPem)
		&& WritePart(Directory, TEXT("tunnel.json"), MetadataJson(Identity));
}

bool SaveCertificate(const FString& Directory, const FMcpTunnelIdentity& Identity)
{
	const FString Text = CertificateJson(Identity);
	if (ReadPart(Directory, TEXT("certificate.json")) == Text)
	{
		return true;
	}
	if (!WritePart(Directory, TEXT("certificate.json"), Text))
	{
		return false;
	}
	DeletePart(Directory, TEXT("certificate.pem"));
	DeletePart(Directory, TEXT("chain.pem"));
	return true;
}

// 26 base32 characters (130 random bits): the route nobody can guess from the tunnel's hostname.
bool EnsureRoute(const FString& Directory, FMcpTunnelIdentity& Identity)
{
	Identity.Route = ReadPart(Directory, TEXT("route")).TrimStartAndEnd();
	TArray<uint8> Bytes;
	if (IsRouteLabel(Identity.Route) || !McpRemoteCrypto::RandomBytes(Bytes, 26))
	{
		return IsRouteLabel(Identity.Route);
	}
	Identity.Route.Reset();
	for (const uint8 Byte : Bytes)
	{
		Identity.Route.AppendChar(TEXT("abcdefghijklmnopqrstuvwxyz234567")[Byte & 31]);
	}
	return WritePart(Directory, TEXT("route"), Identity.Route, true);
}
}

namespace McpTunnelIdentity
{
bool IsTunnelId(const FString& Id)
{
	bool bValid = Id.Len() >= 1 && Id.Len() <= 63;
	for (const TCHAR Ch : Id)
	{
		bValid &= (FChar::IsAlnum(Ch) || Ch == TEXT('-') || Ch == TEXT('_')) && Ch < 128;
	}
	return bValid;
}

bool IsAllocated(const FMcpTunnelIdentity& Identity)
{
	return IsTunnelId(Identity.Id) && IsHostname(Identity.Hostname) && !Identity.Token.IsEmpty();
}

void Forget(const FString& Api)
{
	IFileManager::Get().DeleteDirectory(*McpTunnelStore::Directory(Api), false, true);
}
}

// The tunnel's files in Saved/MCP/tunnel/<server host>/. Each one is written whole to <name>.tmp and moved over the old
// one; a secret is created readable by this account only, before any of its bytes are written.
#include "MCP/RemoteAccess/Tunnel/McpTunnelIdentity.h"

#include "HAL/FileManager.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <sddl.h>
#include "Windows/HideWindowsPlatformTypes.h"
#elif PLATFORM_LINUX || PLATFORM_MAC
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace
{
FString ReadPart(const FString& Directory, const TCHAR* Name)
{
	FString Text;
	FFileHelper::LoadFileToString(Text, *FPaths::Combine(Directory, Name));
	return Text;
}

// Creates Path, which must not exist, so that only this account can open it, and writes Bytes. The restriction comes
// with the file: a handle another account opened before it was set would still read what is written after.
bool WriteOwnerOnly(const FString& Path, const FTCHARToUTF8& Bytes)
{
#if PLATFORM_WINDOWS
	// A protected DACL with a single entry, full access for the file's owner: nothing is inherited from Saved, which may
	// sit on a drive every local account can read.
	PSECURITY_DESCRIPTOR Descriptor = nullptr;
	if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;OW)", SDDL_REVISION_1, &Descriptor, nullptr))
	{
		return false;
	}
	SECURITY_ATTRIBUTES Attributes;
	Attributes.nLength = static_cast<DWORD>(sizeof(Attributes));
	Attributes.lpSecurityDescriptor = Descriptor;
	Attributes.bInheritHandle = 0;
	const HANDLE File = ::CreateFileW(*Path, GENERIC_WRITE, 0, &Attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	::LocalFree(Descriptor);
	if (File == INVALID_HANDLE_VALUE)
	{
		return false;
	}
	DWORD Written = 0;
	const bool bWritten = ::WriteFile(File, Bytes.Get(), static_cast<DWORD>(Bytes.Length()), &Written, nullptr) != 0
		&& Written == static_cast<DWORD>(Bytes.Length());
	return ::CloseHandle(File) != 0 && bWritten;
#elif PLATFORM_LINUX || PLATFORM_MAC
	const int File = open(TCHAR_TO_UTF8(*Path), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
	if (File < 0)
	{
		return false;
	}
	bool bWritten = true;
	for (int32 At = 0; bWritten && At < Bytes.Length();)
	{
		const ssize_t Count = write(File, Bytes.Get() + At, static_cast<size_t>(Bytes.Length() - At));
		bWritten = Count > 0 || (Count < 0 && errno == EINTR);
		At += Count > 0 ? static_cast<int32>(Count) : 0;
	}
	return close(File) == 0 && bWritten;
#else
	return false;   // no editor platform lands here; a secret is never written unrestricted
#endif
}

// Secrets (the token, the private key, the route) are readable by this account only, as OpenTunnel's own clients keep
// them. A failed write leaves the file before it as it was.
bool WritePart(const FString& Directory, const TCHAR* Name, const FString& Text, bool bSecret = false)
{
	IFileManager& Files = IFileManager::Get();
	const FString Path = FPaths::Combine(Directory, Name);
	const FString Temp = Path + TEXT(".tmp");
	Files.Delete(*Temp, false, true, true);
	const bool bWritten = Files.MakeDirectory(*Directory, true) && (bSecret
		? WriteOwnerOnly(FPaths::ConvertRelativePathToFull(Temp), FTCHARToUTF8(*Text))
		: FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	if (!bWritten || !Files.Move(*Path, *Temp, true, true))
	{
		Files.Delete(*Temp, false, true, true);
		return false;
	}
	return true;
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
#if WITH_DEV_AUTOMATION_TESTS
namespace
{
FCriticalSection GTestRootMutex;  // a tunnel's own thread asks for its directory too
FString GTestRoot;                // a test's folder in place of Saved/MCP/tunnel
}

FTestRootScope::FTestRootScope(const FString& Root)
{
	FScopeLock Lock(&GTestRootMutex);
	GTestRoot = Root;
}

FTestRootScope::~FTestRootScope()
{
	FScopeLock Lock(&GTestRootMutex);
	GTestRoot.Reset();
}
#endif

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
#if WITH_DEV_AUTOMATION_TESTS
	{
		FScopeLock Lock(&GTestRootMutex);
		if (!GTestRoot.IsEmpty())
		{
			return FPaths::Combine(GTestRoot, Safe);
		}
	}
#endif
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("tunnel"), Safe);
}

bool HoldsTunnel(const FString& Root)
{
	bool bHolds = false;
	IFileManager::Get().IterateDirectory(*Root, [&bHolds](const TCHAR* Path, bool bDirectory)
	{
		bHolds = bDirectory && IFileManager::Get().FileExists(*FPaths::Combine(Path, TEXT("tunnel.json")));
		return !bHolds;
	});
	return bHolds;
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

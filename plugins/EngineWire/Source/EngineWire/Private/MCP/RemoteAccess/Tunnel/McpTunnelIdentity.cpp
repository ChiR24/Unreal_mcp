#include "MCP/RemoteAccess/Tunnel/McpTunnelIdentity.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"

#if PLATFORM_LINUX || PLATFORM_MAC
#include <sys/stat.h>
#endif

namespace
{
FString TunnelDirectory(const FString& Api)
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

FString ReadPart(const FString& Directory, const TCHAR* Name)
{
	FString Text;
	FFileHelper::LoadFileToString(Text, *FPaths::Combine(Directory, Name));
	return Text;
}

// Secrets (the token, the private key) are readable by this user only, as OpenTunnel's own clients keep them.
bool WritePart(const FString& Directory, const TCHAR* Name, const FString& Text, bool bSecret = false)
{
	const FString Path = FPaths::Combine(Directory, Name);
	const FString Temp = Path + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return false;
	}
#if PLATFORM_LINUX || PLATFORM_MAC
	if (bSecret && chmod(TCHAR_TO_UTF8(*FPaths::ConvertRelativePathToFull(Temp)), S_IRUSR | S_IWUSR) != 0)
	{
		IFileManager::Get().Delete(*Temp);
		return false;
	}
#endif
	return IFileManager::Get().Move(*Path, *Temp, true, true);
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

bool IsHostname(const FString& Name)
{
	bool bValid = Name.Len() > 3 && Name.Len() < 254 && Name.Contains(TEXT("."));
	for (const TCHAR Ch : Name)
	{
		bValid &= (FChar::IsLower(Ch) || FChar::IsDigit(Ch) || Ch == TEXT('.') || Ch == TEXT('-')) && Ch < 128;
	}
	return bValid;
}

// docs/protocol.md "Retries and errors": transient failures are retried with capped exponential backoff, as far as
// the request may be repeated.
bool CallApi(const FString& Api, const FString& Method, const FString& Path, const FString& Token, const FString& Body,
	bool bRepeatable, TSharedPtr<FJsonObject>& OutJson, FString& OutError, TFunctionRef<bool()> ShouldStop)
{
	for (int32 Attempt = 0;; ++Attempt)
	{
		McpRemoteHttp::FRequest Request;
		Request.Method = Method;
		Request.Url = Api + Path;
		Request.Body = Body;
		Request.TimeoutSeconds = 20.0;
		if (!Token.IsEmpty())
		{
			Request.Headers.Add({ TEXT("Authorization"), TEXT("Bearer ") + Token });
		}
		if (!Body.IsEmpty())
		{
			Request.Headers.Add({ TEXT("Content-Type"), TEXT("application/json") });
		}
		McpRemoteHttp::FAnswer Answer;
		const bool bAnswered = McpRemoteHttp::Send(Request, Answer, OutError);
		static const TSet<int32> OnceRetryable = { 429, 503, 521, 522, 523, 525 };
		const bool bTransient = bAnswered ? (bRepeatable ? Answer.Status == 429 || Answer.Status >= 500 : OnceRetryable.Contains(Answer.Status))
			: bRepeatable || OutError.Contains(TEXT("could not connect")) || OutError.Contains(TEXT("does not resolve"));
		if (!bTransient || Attempt >= 6 || ShouldStop())
		{
			OutJson = bAnswered ? McpRemoteHttp::ParseJsonObject(Answer.Text()) : nullptr;
			if (bAnswered && (Answer.Status < 200 || Answer.Status > 299))
			{
				const FString Message = OutJson.IsValid() ? McpRemoteHttp::Str(*OutJson, TEXT("message")) : FString();
				OutError = FString::Printf(TEXT("%s %s answered HTTP %d%s%s"), *Method, *Path, Answer.Status,
					Message.IsEmpty() ? TEXT("") : TEXT(": "), *Message.Left(200));
				return false;
			}
			return bAnswered && OutJson.IsValid();
		}
		const FString RetryAfter = bAnswered ? Answer.Header(TEXT("Retry-After")) : FString();
		const double Cap = FMath::Min(0.25 * FMath::Pow(2.0, static_cast<double>(FMath::Min(Attempt, 16))), 8.0);
		const double Delay = RetryAfter.IsNumeric() ? FMath::Min(FCString::Atod(*RetryAfter), 8.0) : FMath::FRandRange(Cap / 2.0, Cap);
		FPlatformProcess::Sleep(static_cast<float>(Delay));
	}
}

// A CertificateInfo in state "ready": the certificate, its chain and expiry; false for every other state.
bool ReadyCertificate(const FJsonObject& Info, FMcpTunnelIdentity& Identity, FString& OutState)
{
	const TSharedPtr<FJsonObject>* State = nullptr;
	if (!Info.TryGetObjectField(TEXT("state"), State))
	{
		return false;
	}
	OutState = McpRemoteHttp::Str(**State, TEXT("type"));
	FDateTime Expiry;
	if (OutState == TEXT("failed"))
	{
		OutState += TEXT(": ") + McpRemoteHttp::Str(**State, TEXT("reason")).Left(200);
	}
	if (OutState != TEXT("ready") || !FDateTime::ParseIso8601(*McpRemoteHttp::Str(**State, TEXT("expiry")), Expiry))
	{
		return false;
	}
	Identity.CertificatePem = McpRemoteHttp::Str(**State, TEXT("certificate"));
	Identity.ChainPem = McpRemoteHttp::Str(**State, TEXT("chain"));
	Identity.CertificateExpiry = Expiry;
	return !Identity.CertificatePem.IsEmpty();
}

bool SaveCertificate(const FString& Api, const FMcpTunnelIdentity& Identity)
{
	const FString Directory = TunnelDirectory(Api);
	return WritePart(Directory, TEXT("certificate.pem"), Identity.CertificatePem) && WritePart(Directory, TEXT("chain.pem"), Identity.ChainPem)
		&& WritePart(Directory, TEXT("tunnel.json"), FString::Printf(TEXT("{\"id\":\"%s\",\"hostname\":\"%s\",\"certificateExpiry\":\"%s\"}"),
			*Identity.Id, *Identity.Hostname, *Identity.CertificateExpiry.ToIso8601()));
}
}

namespace McpTunnelIdentity
{
bool LoadOrProvision(const FString& Api, FMcpTunnelIdentity& Out, FString& OutError, TFunctionRef<bool()> ShouldStop)
{
	const FString Directory = TunnelDirectory(Api);
	const TSharedPtr<FJsonObject> Saved = McpRemoteHttp::ParseJsonObject(ReadPart(Directory, TEXT("tunnel.json")));
	Out = FMcpTunnelIdentity();
	if (Saved.IsValid())
	{
		Out.Id = McpRemoteHttp::Str(*Saved, TEXT("id"));
		Out.Hostname = McpRemoteHttp::Str(*Saved, TEXT("hostname"));
		FDateTime::ParseIso8601(*McpRemoteHttp::Str(*Saved, TEXT("certificateExpiry")), Out.CertificateExpiry);
	}
	Out.Token = ReadPart(Directory, TEXT("token")).TrimStartAndEnd();
	Out.PrivateKeyPem = ReadPart(Directory, TEXT("private-key.pem"));
	Out.CsrPem = ReadPart(Directory, TEXT("csr.pem"));
	Out.CertificatePem = ReadPart(Directory, TEXT("certificate.pem"));
	Out.ChainPem = ReadPart(Directory, TEXT("chain.pem"));
	TSharedPtr<FJsonObject> Json;
	if (Out.HasCertificate() && !Out.Token.IsEmpty() && IsHostname(Out.Hostname))
	{
		// A saved certificate serves while the server cannot be asked, until it expires.
		const bool bUsable = RefreshCertificate(Api, Out, ShouldStop) || Out.CertificateExpiry > FDateTime::UtcNow();
		OutError = bUsable ? FString() : TEXT("the tunnel's certificate expired and the tunnel server cannot be reached");
		if (bUsable && !EnsureRoute(Directory, Out))
		{
			OutError = FString::Printf(TEXT("could not save the tunnel's route in %s"), *Directory);
		}
		return OutError.IsEmpty();
	}
	if (Out.Id.IsEmpty() || Out.Token.IsEmpty() || Out.PrivateKeyPem.IsEmpty() || Out.CsrPem.IsEmpty() || !IsHostname(Out.Hostname))
	{
		const TSharedPtr<FJsonObject>* Tunnel = nullptr;
		if (!CallApi(Api, TEXT("POST"), TEXT("/api/tunnel"), FString(), TEXT("{}"), false, Json, OutError, ShouldStop)
			|| !Json->TryGetObjectField(TEXT("tunnel"), Tunnel))
		{
			OutError = TEXT("could not create a tunnel: ") + OutError;
			return false;
		}
		Out.Id = McpRemoteHttp::Str(**Tunnel, TEXT("id"));
		Out.Hostname = McpRemoteHttp::Str(**Tunnel, TEXT("hostname")).ToLower();
		Out.Token = McpRemoteHttp::Str(*Json, TEXT("token"));
		// The pending identity is saved before the CSR is bound, so an interrupted provision resumes with this tunnel.
		if (!IsHostname(Out.Hostname) || Out.Token.IsEmpty() || !McpTunnelKeys::MakeKeyAndCsr(Out.Hostname, Out.PrivateKeyPem, Out.CsrPem)
			|| !IFileManager::Get().MakeDirectory(*Directory, true) || !WritePart(Directory, TEXT("token"), Out.Token, true)
			|| !WritePart(Directory, TEXT("private-key.pem"), Out.PrivateKeyPem, true) || !WritePart(Directory, TEXT("csr.pem"), Out.CsrPem)
			|| !WritePart(Directory, TEXT("tunnel.json"), FString::Printf(TEXT("{\"id\":\"%s\",\"hostname\":\"%s\"}"), *Out.Id, *Out.Hostname)))
		{
			OutError = FString::Printf(TEXT("could not make or save the tunnel's key in %s"), *Directory);
			return false;
		}
		UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: created tunnel %s; waiting for its certificate"), *Out.Hostname);
	}
	const TSharedRef<FJsonObject> Bind = MakeShared<FJsonObject>();
	Bind->SetStringField(TEXT("csr"), Out.CsrPem);
	const FString CertificatePath = FString::Printf(TEXT("/api/tunnel/%s/certificate"), *Out.Id);
	FString State;
	if (!CallApi(Api, TEXT("POST"), CertificatePath, Out.Token, McpRemoteHttp::JsonText(Bind), true, Json, OutError, ShouldStop))
	{
		OutError = TEXT("could not bind the tunnel's key: ") + OutError;
		return false;
	}
	for (int32 Poll = 0; !ReadyCertificate(*Json, Out, State); ++Poll)
	{
		if (State.StartsWith(TEXT("failed")) || Poll >= 300 || ShouldStop())
		{
			OutError = FString::Printf(TEXT("the tunnel's certificate is not ready (%s)"), *State);
			return false;
		}
		FPlatformProcess::Sleep(2.0f);
		if (!CallApi(Api, TEXT("GET"), CertificatePath, Out.Token, FString(), true, Json, OutError, ShouldStop))
		{
			return false;
		}
	}
	if (!SaveCertificate(Api, Out) || !EnsureRoute(Directory, Out))
	{
		OutError = FString::Printf(TEXT("could not save the tunnel's certificate in %s"), *Directory);
		return false;
	}
	return true;
}

bool RefreshCertificate(const FString& Api, FMcpTunnelIdentity& Identity, TFunctionRef<bool()> ShouldStop)
{
	TSharedPtr<FJsonObject> Json;
	FString Error, State;
	FMcpTunnelIdentity Fresh = Identity;
	const bool bAsked = CallApi(Api, TEXT("GET"), FString::Printf(TEXT("/api/tunnel/%s/certificate"), *Identity.Id), Identity.Token,
		FString(), true, Json, Error, ShouldStop);
	if (!bAsked || !ReadyCertificate(*Json, Fresh, State) || Fresh.CertificatePem == Identity.CertificatePem)
	{
		return bAsked;
	}
	Identity = Fresh;
	SaveCertificate(Api, Identity);
	UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: the tunnel's certificate was renewed (expires %s)"),
		*Identity.CertificateExpiry.ToIso8601());
	return true;
}

void Forget(const FString& Api)
{
	IFileManager::Get().DeleteDirectory(*TunnelDirectory(Api), false, true);
}
}

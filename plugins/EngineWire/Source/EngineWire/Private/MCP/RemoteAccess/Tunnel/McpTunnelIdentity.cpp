#include "MCP/RemoteAccess/Tunnel/McpTunnelIdentity.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"

namespace
{
// An allocated tunnel with its key, and the CSR to bind or the certificate it was bound to: provisioning goes on from it.
bool IsResumable(const FMcpTunnelIdentity& Identity)
{
	return McpTunnelIdentity::IsAllocated(Identity) && !Identity.PrivateKeyPem.IsEmpty()
		&& (!Identity.CsrPem.IsEmpty() || Identity.HasCertificate());
}

// Waits Seconds in short steps; false as soon as ShouldStop says so.
bool WaitUnlessStopped(double Seconds, TFunctionRef<bool()> ShouldStop)
{
	for (const double Until = FPlatformTime::Seconds() + Seconds; !ShouldStop();)
	{
		const double Left = Until - FPlatformTime::Seconds();
		if (Left <= 0.0)
		{
			return true;
		}
		FPlatformProcess::Sleep(static_cast<float>(FMath::Min(Left, 0.1)));
	}
	return false;
}

// docs/protocol.md "Retries and errors": transient failures are retried with capped exponential backoff, as far as
// the request may be repeated. Nothing is sent once ShouldStop says so: the tunnel's owner may be waiting for this.
bool CallApi(const FString& Api, const FString& Method, const FString& Path, const FString& Token, const FString& Body,
	bool bRepeatable, TSharedPtr<FJsonObject>& OutJson, FString& OutError, TFunctionRef<bool()> ShouldStop)
{
	for (int32 Attempt = 0;; ++Attempt)
	{
		if (ShouldStop())
		{
			OutJson = nullptr;
			OutError = TEXT("the tunnel was stopped");
			return false;
		}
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
		WaitUnlessStopped(Delay, ShouldStop);
	}
}

// A CertificateInfo in state "ready": its certificate and chain, the expiry read from the certificate. False for every
// other state, and Identity is left as it was.
bool ReadyCertificate(const FJsonObject& Info, FMcpTunnelIdentity& Identity, FString& OutState)
{
	const TSharedPtr<FJsonObject>* State = nullptr;
	if (!Info.TryGetObjectField(TEXT("state"), State))
	{
		OutState = TEXT("no state");
		return false;
	}
	OutState = McpRemoteHttp::Str(**State, TEXT("type"));
	if (OutState == TEXT("failed"))
	{
		OutState += TEXT(": ") + McpRemoteHttp::Str(**State, TEXT("reason")).Left(200);
	}
	const FString Certificate = McpRemoteHttp::Str(**State, TEXT("certificate"));
	FDateTime Expiry;
	if (OutState != TEXT("ready") || !McpTunnelKeys::CertificateExpiry(Certificate, Expiry))
	{
		OutState += OutState == TEXT("ready") ? TEXT(", but its certificate does not parse") : TEXT("");
		return false;
	}
	Identity.CertificatePem = Certificate;
	Identity.ChainPem = McpRemoteHttp::Str(**State, TEXT("chain"));
	Identity.CertificateExpiry = Expiry;
	return true;
}

bool AllocateTunnel(const FString& Api, FMcpTunnelIdentity& Out, FString& OutError, TFunctionRef<bool()> ShouldStop)
{
	TSharedPtr<FJsonObject> Json;
	const TSharedPtr<FJsonObject>* Tunnel = nullptr;
	if (!CallApi(Api, TEXT("POST"), TEXT("/api/tunnel"), FString(), TEXT("{}"), false, Json, OutError, ShouldStop)
		|| !Json->TryGetObjectField(TEXT("tunnel"), Tunnel))
	{
		OutError = TEXT("could not create a tunnel: ") + OutError;
		return false;
	}
	FMcpTunnelIdentity Made;
	Made.Id = McpRemoteHttp::Str(**Tunnel, TEXT("id"));
	Made.Hostname = McpRemoteHttp::Str(**Tunnel, TEXT("hostname")).ToLower();
	Made.Token = McpRemoteHttp::Str(*Json, TEXT("token"));
	if (!McpTunnelIdentity::IsAllocated(Made))
	{
		OutError = TEXT("the tunnel server answered with a tunnel id, hostname or token this editor cannot use");
		return false;
	}
	Out = Made;
	UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: created tunnel %s; waiting for its certificate"), *Out.Hostname);
	return true;
}

// The saved certificate serves while the server cannot be asked, but never once it has expired.
bool KeepSavedCertificate(const FString& Api, const FString& Directory, FMcpTunnelIdentity& Out, FString& OutError,
	TFunctionRef<bool()> ShouldStop)
{
	FString State;
	const bool bAnswered = McpTunnelIdentity::RefreshCertificate(Api, Out, State, ShouldStop);
	if (Out.CertificateExpiry <= FDateTime::UtcNow())
	{
		OutError = bAnswered
			? FString::Printf(TEXT("the tunnel's certificate expired and the tunnel server has no usable newer one (its state: %s)"), *State)
			: FString(TEXT("the tunnel's certificate expired and the tunnel server cannot be reached"));
		return false;
	}
	if (!McpTunnelStore::EnsureRoute(Directory, Out))
	{
		OutError = FString::Printf(TEXT("could not save the tunnel's route in %s"), *Directory);
		return false;
	}
	return true;
}
}

namespace McpTunnelIdentity
{
bool LoadOrProvision(const FString& Api, FMcpTunnelIdentity& InOut, FString& OutError, TFunctionRef<bool()> ShouldStop)
{
	const FString Directory = McpTunnelStore::Directory(Api);
	FMcpTunnelIdentity Saved = McpTunnelStore::Load(Directory);
	// A tunnel allocated earlier in this run whose files were not all saved goes on from memory: allocating another
	// would leave it on the server, which limits tunnels per address.
	bool bUnsaved = !IsResumable(Saved) && IsAllocated(InOut);
	FMcpTunnelIdentity& Out = InOut;
	if (!bUnsaved)
	{
		Out = MoveTemp(Saved);
	}
	if (!bUnsaved && !IsResumable(Out))
	{
		if (!AllocateTunnel(Api, Out, OutError, ShouldStop))
		{
			Out = FMcpTunnelIdentity();
			return false;
		}
		bUnsaved = true;
	}
	if (bUnsaved)
	{
		// The pending identity is saved before the CSR is bound, so an interrupted provision resumes with this tunnel.
		if (!IsResumable(Out) && !McpTunnelKeys::MakeKeyAndCsr(Out.Hostname, Out.PrivateKeyPem, Out.CsrPem))
		{
			OutError = TEXT("could not make the tunnel's key");
			return false;
		}
		if (!McpTunnelStore::SavePending(Directory, Out))
		{
			OutError = FString::Printf(TEXT("could not save the tunnel's key in %s; trying again with the same tunnel"), *Directory);
			return false;
		}
	}
	if (Out.HasCertificate())
	{
		return KeepSavedCertificate(Api, Directory, Out, OutError, ShouldStop);
	}
	TSharedPtr<FJsonObject> Json;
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
		if (State.StartsWith(TEXT("failed")) || Poll >= 300 || !WaitUnlessStopped(2.0, ShouldStop))
		{
			OutError = FString::Printf(TEXT("the tunnel's certificate is not ready (%s)"), *State);
			return false;
		}
		if (!CallApi(Api, TEXT("GET"), CertificatePath, Out.Token, FString(), true, Json, OutError, ShouldStop))
		{
			return false;
		}
	}
	if (Out.CertificateExpiry <= FDateTime::UtcNow())
	{
		OutError = TEXT("the tunnel server issued a certificate that has already expired");
		return false;
	}
	if (!McpTunnelStore::SaveCertificate(Directory, Out) || !McpTunnelStore::EnsureRoute(Directory, Out))
	{
		OutError = FString::Printf(TEXT("could not save the tunnel's certificate in %s"), *Directory);
		return false;
	}
	return true;
}

bool RefreshCertificate(const FString& Api, FMcpTunnelIdentity& Identity, FString& OutState, TFunctionRef<bool()> ShouldStop)
{
	TSharedPtr<FJsonObject> Json;
	FString Error;
	if (!IsTunnelId(Identity.Id) || !CallApi(Api, TEXT("GET"), FString::Printf(TEXT("/api/tunnel/%s/certificate"), *Identity.Id),
		Identity.Token, FString(), true, Json, Error, ShouldStop))
	{
		return false;
	}
	FMcpTunnelIdentity Fresh = Identity;
	const bool bReady = ReadyCertificate(*Json, Fresh, OutState);
	// A refresh stopped while it ran changes nothing: the tunnel may have moved to another identity meanwhile.
	if (ShouldStop())
	{
		return true;
	}
	if (bReady && McpTunnelKeys::ShouldTake(Fresh, Identity, FDateTime::UtcNow()))
	{
		Identity = Fresh;
		UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: the tunnel's certificate was renewed (expires %s)"),
			*Identity.CertificateExpiry.ToIso8601());
	}
	// The saved copy follows the certificate in use, so a save that failed before is made again here.
	if (!McpTunnelStore::SaveCertificate(McpTunnelStore::Directory(Api), Identity))
	{
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("Remote access: could not save the tunnel's certificate in %s; the next check tries again"),
			*McpTunnelStore::Directory(Api));
	}
	return true;
}
}

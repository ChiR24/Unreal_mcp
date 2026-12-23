#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"

// Small HTTP pieces of the authorization server: form and query decoding, escaping, the replies it sends, redirect URI
// rules, and the fetch of a client's published documents.
namespace McpRemoteHttp
{
	/** application/x-www-form-urlencoded (a body or a query string), decoded. A repeated key sets bOutRepeated: OAuth
	 *  refuses a request that repeats a parameter (RFC 6749 3.1). */
	TMap<FString, FString> ParseForm(const FString& Encoded, bool* bOutRepeated = nullptr);
	FString UrlDecode(const FString& In);
	FString UrlEncode(const FString& In);
	FString HtmlEscape(const FString& In);

	FString JsonText(const TSharedRef<FJsonObject>& Object);
	TSharedPtr<FJsonObject> ParseJsonObject(const FString& Text);
	FString Str(const FJsonObject& Object, const TCHAR* Field);

	/** A JSON answer nothing may cache (tokens, registrations, metadata), readable by any page (no cookie is involved). */
	FMcpRemoteReply Json(int32 Status, const TSharedRef<FJsonObject>& Object);
	/** An OAuth error answer (RFC 6749 5.2). */
	FMcpRemoteReply OAuthError(int32 Status, const FString& Error, const FString& Description);
	/** An HTML page under a strict policy: no script, no framing, forms only to this server and FormTargets (origins a
	 *  form's redirect may lead to, which Chrome holds to form-action). */
	FMcpRemoteReply Html(int32 Status, const FString& Page, const FString& FormTargets = FString());
	/** 303 to Location. */
	FMcpRemoteReply Redirect(const FString& Location);
	/** Location with parameters added to its query (a redirect URI may already carry one). */
	FString WithQuery(const FString& Location, const TArray<TPair<FString, FString>>& Params);
	/** An absolute URL as its scheme (lower-cased), its authority, which ends at the first '/', '?' or '#', and the rest
	 *  from there; false when it is not one. */
	bool SplitUrl(const FString& Url, FString& OutScheme, FString& OutAuthority, FString& OutRest);
	/** scheme://host[:port] of a URL, lower-cased; empty when it has none. */
	FString OriginOf(const FString& Url);

	/** A redirect URI a client may use: https, or http on a loopback host; absolute, no fragment, no user info, and an
	 *  authority a browser can open (a host, then a port of 1 to 65535 when one is named). */
	bool IsAcceptableRedirect(const FString& Uri);
	/** Exact match, except that http on a loopback host matches on any port (RFC 8252 7.3: native apps take a free port).
	 *  Presented must itself be acceptable. */
	bool RedirectMatches(const FString& Registered, const FString& Presented);
	/** Whether a redirect URI goes to this machine (the sign-in page warns: an app there is not a cloud service). */
	bool IsLoopbackRedirect(const FString& Uri);

	/** One HTTPS request, sent on a connection of its own (Connection: close). */
	struct FRequest
	{
		FString Method = TEXT("GET");
		FString Url;
		TArray<TPair<FString, FString>> Headers;
		FString Body;
		int32 MaxBytes = 65536;
		double TimeoutSeconds = 15.0;
		bool bPublicOnly = false;   // refuse a host that resolves to any non-public address
	};

	struct FAnswer
	{
		int32 Status = 0;
		FString Head;               // the status line and headers
		TArray<uint8> Body;
		FString Header(const TCHAR* Name) const;
		FString Text() const;
	};

	/** Sends Request and reads its whole answer; false when no whole HTTP answer came (OutError says why), and then Out
	 *  holds nothing of it. Redirects are not followed. */
	bool Send(const FRequest& Request, FAnswer& Out, FString& OutError);

	enum class EFraming : uint8
	{
		Complete,   // the whole answer is in: Out holds it
		NeedMore,   // the answer is not whole yet
		Invalid,    // its framing is broken (OutError says how)
	};

	/** Frames an HTTP/1.1 answer from the bytes read so far (RFC 9112 6): interim 1xx answers skipped, the body by
	 *  Transfer-Encoding chunked (no other coding is taken), else Content-Length, else up to the connection's end, which
	 *  counts only when bClosedCleanly (the server ended TLS with close_notify, not a bare close or a failure). Out is
	 *  written only when Complete. */
	EFraming FrameAnswer(TArrayView<const uint8> Raw, bool bClosedCleanly, FAnswer& Out, FString& OutError);

	/** GETs a small JSON document over https from a public address: the host must resolve only to public addresses and
	 *  is connected at the address checked, the certificate is verified against the host, redirects are not followed,
	 *  and the body may not pass MaxBytes. */
	bool FetchJson(const FString& Url, int32 MaxBytes, TSharedPtr<FJsonObject>& OutObject, FString& OutError);
}

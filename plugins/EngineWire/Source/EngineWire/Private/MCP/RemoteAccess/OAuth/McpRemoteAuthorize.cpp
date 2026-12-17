// The authorization request and its approval: through a live connect link at once, otherwise on the approval page by
// the owner (a click in the editor that shows the same code, or the project's capability token where TLS ends in the
// editor).
#include "MCP/RemoteAccess/OAuth/McpRemoteEndpoints.h"

#include "EngineWireSettings.h"
#include "Foundation/BridgeHelpers/Security/McpCapToken.h"
#include "Foundation/McpSecureTokenCompare.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"

namespace
{
using FParams = TArray<TPair<FString, FString>>;

// How long a state the editor keeps to send back (RFC 6749 sets none; apps use a few dozen to a few hundred characters).
constexpr int32 MaxStateLength = 2048;

FMcpRemoteReply ProblemPage(int32 Status, const FString& Title, const FString& Text)
{
	return McpRemoteHttp::Html(Status, McpRemotePages::Message(Title, Text));
}

// RFC 6749 4.1.2 with RFC 9207: back to the app with these parameters, its state, and who answered.
FMcpRemoteReply BackToApp(const FMcpRemotePending& Pending, FParams Params)
{
	if (!Pending.State.IsEmpty())
	{
		Params.Add({ TEXT("state"), Pending.State });
	}
	Params.Add({ TEXT("iss"), McpRemoteConfig::Get().Origin });
	return McpRemoteHttp::Redirect(McpRemoteHttp::WithQuery(Pending.RedirectUri, Params));
}

FMcpRemoteReply EndedPage()
{
	return ProblemPage(400, TEXT("This sign-in has ended"), TEXT("Start again from the app: sign-ins last 10 minutes."));
}

// Hands an approved sign-in's code to the app once; a denied one returns access_denied.
FMcpRemoteReply Finish(const FString& Id)
{
	FMcpRemotePending Pending;
	if (!McpRemoteStore::TakeCode(Id, Pending))
	{
		return EndedPage();
	}
	if (Pending.Status == FMcpRemotePending::EState::Denied)
	{
		return BackToApp(Pending, { { TEXT("error"), TEXT("access_denied") },
			{ TEXT("error_description"), TEXT("The editor's owner did not approve this app") } });
	}
	if (Pending.Code.IsEmpty())
	{
		return ProblemPage(200, TEXT("Done"), TEXT("This sign-in is complete. You can close this window."));
	}
	return BackToApp(Pending, { { TEXT("code"), Pending.Code } });
}

FMcpRemoteReply ConsentReply(const FMcpRemotePending& Pending, const FString& Error)
{
	FMcpRemoteClient Client;
	const bool bSelfRegistered = McpRemoteClients::FindRegistered(Pending.ClientId, Client);
	return McpRemoteHttp::Html(Error.IsEmpty() ? 200 : 400, McpRemotePages::Consent(Pending, bSelfRegistered, Error),
		McpRemoteHttp::OriginOf(Pending.RedirectUri));
}

bool IsOwnerToken(const FString& Presented)
{
	const UEngineWireSettings* Settings = GetDefault<UEngineWireSettings>();
	const FString Effective = Settings ? McpCapabilityTokenStore::ResolveEffectiveToken(Settings) : FString();
	return !Effective.IsEmpty() && !Presented.IsEmpty() && McpConstantTimeTokenEquals(Presented, Effective);
}
}

namespace McpRemoteEndpoints
{
bool TakesOwnerToken()
{
	return McpRemoteConfig::Get().bTunnel;
}

FMcpRemoteReply Authorize(const FParsedHttpRequest& Request)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	bool bRepeated = false;
	const TMap<FString, FString> Params = McpRemoteHttp::ParseForm(Request.Query, &bRepeated);
	FMcpRemoteClient Client;
	FString Error;
	if (Request.Method != TEXT("GET") || bRepeated)
	{
		return ProblemPage(400, TEXT("Sign-in refused"), TEXT("The sign-in request is not a GET, or repeats a parameter."));
	}
	bool bTemporary = false;
	if (!McpRemoteClients::Resolve(Params.FindRef(TEXT("client_id")), Client, Error, &bTemporary))
	{
		return bTemporary ? ProblemPage(503, TEXT("This app could not be checked right now"), Error)
			: ProblemPage(400, TEXT("This app could not be identified"), Error);
	}
	// RFC 6749 4.1.2.1: with a redirect URI the app never registered, nothing may be sent to it.
	FMcpRemotePending Pending;
	Pending.RedirectUri = Params.FindRef(TEXT("redirect_uri"));
	Pending.bRedirectUriGiven = !Pending.RedirectUri.IsEmpty();  // RFC 6749 4.1.3: the token request must then repeat it
	Pending.RedirectUri = Pending.RedirectUri.IsEmpty() && Client.RedirectUris.Num() == 1 ? Client.RedirectUris[0]
		: Pending.RedirectUri;
	if (!Client.RedirectUris.ContainsByPredicate([&Pending](const FString& Registered)
		{ return McpRemoteHttp::RedirectMatches(Registered, Pending.RedirectUri); }))
	{
		return ProblemPage(400, TEXT("Sign-in refused"), TEXT("The app asked to return to an address it did not register."));
	}
	Pending.ClientId = Client.ClientId;
	Pending.ClientName = Client.Name;
	Pending.State = Params.FindRef(TEXT("state"));
	Pending.CodeChallenge = Params.FindRef(TEXT("code_challenge"));
	Pending.Resource = Params.FindRef(TEXT("resource")).IsEmpty() ? Config.ResourceUrl() : Params.FindRef(TEXT("resource"));
	Pending.bSelfRegistered = Client.bSelfRegistered;
	if (Params.FindRef(TEXT("response_type")) != TEXT("code"))
	{
		return BackToApp(Pending, { { TEXT("error"), TEXT("unsupported_response_type") } });
	}
	// RFC 6749 4.1.2: the state comes back exactly as sent, so one too long to keep is refused (with it), never cut.
	if (Pending.State.Len() > MaxStateLength)
	{
		return BackToApp(Pending, { { TEXT("error"), TEXT("invalid_request") }, { TEXT("error_description"),
			FString::Printf(TEXT("state is longer than %d characters"), MaxStateLength) } });
	}
	if (Pending.CodeChallenge.Len() != 43 || Params.FindRef(TEXT("code_challenge_method")) != TEXT("S256"))
	{
		return BackToApp(Pending, { { TEXT("error"), TEXT("invalid_request") },
			{ TEXT("error_description"), TEXT("PKCE with code_challenge_method S256 is required") } });
	}
	const FString ResourcePath = Pending.Resource.StartsWith(Config.Origin + TEXT("/")) ? Pending.Resource.Mid(Config.Origin.Len())
		: FString();
	if (!McpRemoteConfig::IsMcpPath(ResourcePath))
	{
		return BackToApp(Pending, { { TEXT("error"), TEXT("invalid_target") },
			{ TEXT("error_description"), TEXT("resource must be this editor's MCP endpoint") } });
	}
	const TArray<FString> Asked = McpRemoteStore::ScopeWords(Params.FindRef(TEXT("scope")));
	// What the page ticks for the owner: never destructive, which an app has only once the owner ticks it.
	Pending.bAskedDestructive = Asked.Contains(TEXT("destructive"));
	Pending.Choice.Scopes = Asked.Num() > 0 ? Asked.FilterByPredicate([](const FString& S) { return S != TEXT("destructive"); })
		: TArray<FString>{ TEXT("read"), TEXT("write") };
	// A connect link is the owner's approval, made in the editor before the app asked: the first sign-in through it is
	// approved with the link's choice (narrowed to what the app asked for), and the link is spent then, only once the
	// sign-in is approved: one refused on the way leaves it for the next try. A spent or expired link is no approval: the
	// owner approves on the page instead, which says why it asks.
	FMcpRemoteChoice LinkChoice;
	const FString LinkCode = ResourcePath.StartsWith(TEXT("/connect/")) ? ResourcePath.Mid(9) : FString();
	const bool bLink = !LinkCode.IsEmpty() && McpRemoteStore::PeekLink(LinkCode, &LinkChoice);
	Pending.bSpentLink = !LinkCode.IsEmpty() && !bLink;
	Pending.bThroughLink = bLink;
	FMcpRemoteChoice Granted = LinkChoice;
	Granted.Scopes = Asked.Num() > 0 ? LinkChoice.Scopes.FilterByPredicate([&Asked](const FString& S) { return Asked.Contains(S); })
		: LinkChoice.Scopes;
	if (bLink && Granted.Scopes.Num() == 0)
	{
		return BackToApp(Pending, { { TEXT("error"), TEXT("access_denied") },
			{ TEXT("error_description"), TEXT("The connect link does not allow the scopes the app asked for") } });
	}
	bool bBusy = false;
	const FString Id = McpRemoteStore::AddPending(Pending, &bBusy);
	if (Id.IsEmpty() || !McpRemoteStore::GetPending(Id, Pending))
	{
		// RFC 6749 4.1.2.1: temporarily_unavailable when the sign-ins other apps hold leave this one no room for now.
		return BackToApp(Pending, bBusy ? FParams{ { TEXT("error"), TEXT("temporarily_unavailable") }, { TEXT("error_description"),
			TEXT("too many apps are signing in to this editor right now; try again in a few minutes") } }
			: FParams{ { TEXT("error"), TEXT("server_error") } });
	}
	// Another sign-in may have spent the link since: the owner approves this one on the page.
	if (!bLink || !McpRemoteStore::TakeLink(LinkCode, LinkChoice))
	{
		Pending.bSpentLink = !LinkCode.IsEmpty();
		return ConsentReply(Pending, FString());
	}
	if (!McpRemoteStore::Approve(Id, TEXT("link"), Granted))
	{
		return BackToApp(Pending, { { TEXT("error"), TEXT("server_error") } });
	}
	UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: %s signed in through a connect link (%s)"), *Client.Name,
		*FString::Join(Granted.Scopes, TEXT(", ")));
	return Finish(Id);
}

FMcpRemoteReply Decide(const FParsedHttpRequest& Request)
{
	const TMap<FString, FString> Form = McpRemoteHttp::ParseForm(Request.Body);
	const FString Id = Form.FindRef(TEXT("id"));
	// Enter in the token box submits the form's first button (ask in the editor): a typed token means the token.
	const FString Action = Form.FindRef(TEXT("owner_token")).TrimStartAndEnd().IsEmpty() ? Form.FindRef(TEXT("action"))
		: Form.FindRef(TEXT("action")) == TEXT("deny") ? TEXT("deny") : TEXT("token");
	FMcpRemotePending Pending;
	if (Request.Method != TEXT("POST") || !McpRemoteStore::GetPending(Id, Pending))
	{
		return EndedPage();
	}
	if (Pending.Status == FMcpRemotePending::EState::Approved || Pending.Status == FMcpRemotePending::EState::Denied)
	{
		return Finish(Id);
	}
	if (Action == TEXT("deny"))
	{
		McpRemoteStore::Deny(Id);  // changes nothing once the editor answered: Finish says what holds
		return Finish(Id);
	}
	const FString TypedPaths = Form.FindRef(TEXT("paths"));
	FString PathProblem;
	Pending.Choice.Scopes = McpRemoteStore::ScopesOfForm(Form);
	if (!McpRemoteStore::ParsePaths(TypedPaths, Pending.Choice.Paths, PathProblem))
	{
		// The page shows the folders as typed, to correct: emptied, the field would mean the whole project.
		Pending.Choice.Paths = { TypedPaths.Left(4096) };
		return ConsentReply(Pending, PathProblem);
	}
	if (Pending.Choice.Scopes.Num() == 0)
	{
		return ConsentReply(Pending, TEXT("Choose at least one scope."));
	}
	if (Action == TEXT("token") && !TakesOwnerToken())
	{
		return ConsentReply(Pending, TEXT("This address does not take the capability token. Approve in the editor, or make a ")
			TEXT("connect link."));
	}
	if (Action == TEXT("token"))
	{
		if (!McpRemoteStore::OwnerAttemptAllowed())
		{
			return ConsentReply(Pending, TEXT("Too many wrong tokens in the last 10 minutes. Approve in the editor instead."));
		}
		if (!IsOwnerToken(Form.FindRef(TEXT("owner_token")).TrimStartAndEnd()))
		{
			McpRemoteStore::NoteOwnerAttemptFailed();
			UE_LOG(LogMcpRemoteAccess, Warning, TEXT("Remote access: a wrong capability token was typed to approve %s"),
				*Pending.ClientName);
			return ConsentReply(Pending, TEXT("That is not this project's capability token."));
		}
		FMcpRemotePending Live;
		if (!McpRemoteStore::Approve(Id, TEXT("token"), Pending.Choice) && McpRemoteStore::GetPending(Id, Live)
			&& Live.Status != FMcpRemotePending::EState::Approved && Live.Status != FMcpRemotePending::EState::Denied)
		{
			// Still undecided, so the approval itself failed (no random bytes): the owner can try again here.
			return ConsentReply(Pending, TEXT("The editor could not approve this sign-in. Try again."));
		}
		return Finish(Id);
	}
	// The waiting page says the editor shows a notification, so the sign-in waits only once one is taken; otherwise this
	// page says why, and the owner can ask again or use the token.
	FString WhyNot;
	if (!TakeOwnerNotification(Pending, WhyNot))
	{
		return ConsentReply(Pending, WhyNot);
	}
	// Answered in the editor since the page was read, or ended: this changes nothing.
	if (!McpRemoteStore::AskOwner(Id, Pending.Choice))
	{
		return Finish(Id);
	}
	Pending.Status = FMcpRemotePending::EState::Waiting;
	AskOwnerInEditor(Pending);
	return McpRemoteHttp::Redirect(McpRemoteConfig::Get().Origin + TEXT("/oauth/wait?id=") + McpRemoteHttp::UrlEncode(Id));
}

FMcpRemoteReply Wait(const FParsedHttpRequest& Request)
{
	const FString Id = McpRemoteHttp::ParseForm(Request.Query).FindRef(TEXT("id"));
	FMcpRemotePending Pending;
	if (!McpRemoteStore::GetPending(Id, Pending))
	{
		return EndedPage();
	}
	switch (Pending.Status)
	{
	case FMcpRemotePending::EState::Approved:
	case FMcpRemotePending::EState::Denied:
		return Finish(Id);
	case FMcpRemotePending::EState::Waiting:
		return McpRemoteHttp::Html(200, McpRemotePages::Waiting(Pending));
	default:
		return ConsentReply(Pending, FString());
	}
}
}

#pragma once

#include "CoreMinimal.h"
#include "Foundation/McpCapabilityPrincipal.h"

// The authorization server's state. Codes, access tokens, refresh tokens and connect links are looked up only by their
// SHA-256; the one raw secret it holds is an approved sign-in's code, in memory until the sign-in page hands it to the
// app's redirect (FMcpRemotePending::Code). Grants persist in Saved/MCP/remote-access.json (McpRemoteStoreFile.cpp) and
// apps that registered themselves in Saved/MCP/remote-clients.json (McpRemoteRegister.cpp); sign-ins, links, codes and
// access tokens live in memory (a restart costs an app one refresh).

/** What an approval lets an app do: scopes from read, write and destructive (never admin, as for scoped tokens), and
 *  the folders it may touch (none: everywhere). */
struct FMcpRemoteChoice
{
	TArray<FString> Scopes;
	TArray<FString> Paths;
};

/** An approved app. */
struct FMcpRemoteGrant
{
	FString Id;
	FString ClientId;
	FString ClientName;
	FString Resource;
	FMcpRemoteChoice Choice;
	FString ApprovedBy;     // link, token or editor
	int64 CreatedAt = 0;    // Unix seconds
	int64 LastUsedAt = 0;
	FString RefreshHash;
	FString RefreshKey;     // signs each refresh token with this grant's id (McpRemoteRefresh.cpp); opens nothing itself
	TArray<FString> SpentRefreshHashes;  // the last 16 rotated out before refresh tokens were signed (RFC 9700 4.14.2)
};

/** A sign-in between the authorization request and its approval. */
struct FMcpRemotePending
{
	enum class EState : uint8 { Open, Waiting, Approved, Denied };

	FString Id;             // the sign-in page's handle (random, in its URL)
	FString ClientId;
	FString ClientName;
	FString RedirectUri;
	bool bRedirectUriGiven = false;  // the authorization request named it, so the token request must repeat it
	FString State;
	FString CodeChallenge;
	FString Resource;
	FMcpRemoteChoice Choice;
	FString PairCode;       // shown on the page and in the editor, so the owner approves the sign-in they started
	bool bSelfRegistered = false;
	bool bSpentLink = false;  // it came through a connect link that was already used or has expired
	bool bAskedDestructive = false;  // the app asked for destructive, which the page leaves for the owner to tick
	EState Status = EState::Open;
	FString Code;           // the authorization code once approved, until the page hands it to the redirect
	double CreatedAt = 0.0;
	double FinishedAt = 0.0;  // when it was denied, or its code handed over; 0 before
};

/** What a token exchange gives. */
struct FMcpRemoteTokens
{
	FString AccessToken;
	FString RefreshToken;
	FString Scope;
	int32 ExpiresIn = 0;
};

/** Why a token exchange was refused, as the token endpoint names it (RFC 6749 5.2). Unavailable is the editor's own
 *  failure (no random bytes, no digest, the grants file not written): nothing changed, and the app may try again. */
struct FMcpRemoteTokenError
{
	// InvalidTarget: RFC 8707 2.2, a resource other than the one the code or sign-in was made for.
	enum class EKind : uint8 { InvalidRequest, InvalidGrant, InvalidScope, InvalidTarget, Unavailable };

	EKind Kind = EKind::InvalidGrant;
	FString Text;
};

namespace McpRemoteStore
{
	/** Keeps a sign-in for 10 minutes; returns its id. An app holds at most 4 (a fifth takes its oldest one's place), and
	 *  apps not signed in now hold at most 32 in all: past that, a new one takes the place of the asking app's own oldest,
	 *  else of the oldest of the app holding the most, while that app keeps one. Only a sign-in nobody acted on yet gives
	 *  up its place: one the owner was asked about in the editor stays, and so does an app's only one nobody acted on, so
	 *  with none to give up the new one is refused: empty, with bOutBusy (without it when the editor could not make its id,
	 *  or the app's registration is gone). Apps signed in now (a grant used within the sign-in days) are not held to the 32,
	 *  and a sign-in through a live connect link (ApproveThroughLink) to neither limit. Of the sign-ins that are over
	 *  (denied, or the code handed to the app), the last 32 are kept. */
	FString AddPending(FMcpRemotePending Pending, bool* bOutBusy = nullptr);
	bool GetPending(const FString& Id, FMcpRemotePending& Out);
	/** Copies a live sign-in; an approved one's code is in Out the first time only (the page hands it to the app once). */
	bool TakeCode(const FString& Id, FMcpRemotePending& Out);
	/** Sign-ins waiting for the owner's click in the editor. */
	TArray<FMcpRemotePending> ListWaiting();
	/** The client_id of every sign-in in progress: undecided, or approved with its code still to be exchanged. */
	TArray<FString> SigningInClients();

	// A sign-in's status changes only here, under the store's lock, and only while it is Open or Waiting: once
	// Approved (one through a connect link from its start) or Denied it stays so.
	/** Approves a sign-in with the owner's choice: its authorization code (one use, 60 seconds) is minted now. False when
	 *  it is gone, approved or denied, or Choice holds a scope or folder no approval may (see ParsePaths). */
	bool Approve(const FString& Id, const FString& ApprovedBy, const FMcpRemoteChoice& Choice);
	/** Denies a sign-in; false when it is gone, approved or denied. */
	bool Deny(const FString& Id);
	/** Puts a sign-in with Choice to the owner in the editor (Waiting); false when it is gone, approved or denied. */
	bool AskOwner(const FString& Id, const FMcpRemoteChoice& Choice);

	/** Exchanges an authorization code (RFC 6749 4.1.3 with PKCE S256). A code presented twice revokes the grant the
	 *  first use made (RFC 9700 4.2.1). A refused exchange spends the code too, unless the app that holds it only named
	 *  another resource (InvalidTarget). Tokens are given only once the grant is saved. */
	bool RedeemCode(const FString& Code, const FString& ClientId, const FString& RedirectUri, const FString& Verifier,
		const FString& Resource, FMcpRemoteTokens& Out, FMcpRemoteTokenError& OutError);

	/** Exchanges a refresh token for new tokens and a new refresh token; Scopes, when given, may only narrow. The new
	 *  refresh token is given only once it is saved: until then the one presented stays good. */
	bool Refresh(const FString& RefreshToken, const FString& ClientId, const FString& Resource,
		const TArray<FString>& Scopes, FMcpRemoteTokens& Out, FMcpRemoteTokenError& OutError);

	/** Whether the editor holds Value as Kind: authorization_code (a code, used or not, until it is swept), refresh_token
	 *  (a grant's current refresh token or one it rotated out), or anything else for either token, the refresh token of
	 *  a sign-out not saved yet with them (revoking it again tries again). True also when the editor cannot compute a digest, so the request meets the editor's own refusal. Read only: the token endpoint asks
	 *  it before it checks the client, so a request with nothing the editor issued costs no client document fetch and
	 *  no assertion marker. */
	bool IsIssued(const FString& Kind, const FString& Value);
	/** RFC 7009: a refresh token ends its grant, an access token itself; unknown tokens are ignored. False when a grant's
	 *  sign-out could not be saved yet (it is out of use here at once; revoking again tries again). */
	bool RevokeToken(const FString& Token, const FString& ClientId);
	/** Signs an app out; false when no such app is signed in. bOutSaved: whether no restart can bring it back (its grant
	 *  is out of the grants file). Until it is, the app is out of use here, ListGrants still shows it, and revoking it
	 *  again tries the save again. */
	bool RevokeGrant(const FString& GrantId, bool* bOutSaved = nullptr);
	/** The apps signed in, and any whose sign-out is not saved yet. */
	TArray<FMcpRemoteGrant> ListGrants();
	/** Whether the app with this grant is still signed in: false once it is signed out, saved yet or not. */
	bool HasGrant(const FString& GrantId);

	/** The principal an access token stands for now: unauthenticated when unknown, expired, or bound elsewhere. */
	FMcpCapabilityPrincipal ResolveAccess(const FString& AccessToken, const FString& Resource);

	/** A one-time connect link's code: whoever signs in through it first is approved with Choice. */
	FString CreateLink(const FMcpRemoteChoice& Choice, int32 Seconds);
	/** Starts the sign-in Pending approved with Choice (the link's, narrowed to what the app asked for) and spends the
	 *  link, both or neither; its id. Empty with bOutLinkGone when the link is unknown, spent or expired (another sign-in
	 *  took it), and without when the editor could not make its id or code, Choice may not be approved, or the app's
	 *  registration is gone: the link stays. */
	FString ApproveThroughLink(FMcpRemotePending Pending, const FString& LinkCode, const FMcpRemoteChoice& Choice,
		bool& bOutLinkGone);
	/** Whether a link code is live, and its choice where asked (read without spending the link). */
	bool PeekLink(const FString& Code, FMcpRemoteChoice* OutChoice = nullptr);
	/** Ends every connect link not yet used (remote access switched off, or a new link asked for). */
	void ClearLinks();

	/** The owner-token approval allows 5 wrong tokens per 10 minutes, for everyone together. */
	bool OwnerAttemptAllowed();
	void NoteOwnerAttemptFailed();

	/** Scope words as EngineWire scopes; unknown words dropped. */
	TArray<EMcpCapabilityScope> ScopesOf(const TArray<FString>& Words);
	/** The known scope words of an app's space-separated scope parameter, each once. */
	TArray<FString> ScopeWords(const FString& Text);
	/** The scopes the owner ticked on the consent page (scope_read, scope_write, scope_destructive). */
	TArray<FString> ScopesOfForm(const TMap<FString, FString>& Form);
	/** Folders the owner typed, comma-separated: each a /Root/... of letters, digits, _ and -, trailing slash off, at most
	 *  16. Nothing typed is no folder limit (the whole project). False, with the reason in OutProblem, when any part is
	 *  not such a folder: a limit the owner typed is refused, never dropped. */
	bool ParsePaths(const FString& Typed, TArray<FString>& OutPaths, FString& OutProblem);
	/** ParsePaths' folders, or none when it refuses: empty means no limit only for blank text. */
	TArray<FString> CleanPaths(const FString& Typed);
	/** What a choice lets an app do, for the owner to read: "look and make changes, only in /Game/Levels". */
	FString InWords(const FMcpRemoteChoice& Choice);
}

#if WITH_DEV_AUTOMATION_TESTS
namespace McpRemoteStoreDetail
{
	struct FState;
}

namespace McpRemoteStore
{
	/** A store of a test's own: none of the owner's sign-ins, links or grants, and its grants file in a new folder under
	 *  the automation transient directory, removed with it. FTestScope puts it in place of the owner's. */
	class FTestStore
	{
	public:
		FTestStore();
		~FTestStore();
		/** Forgets all it holds in memory, as an editor restart does: the next call reads its grants file again. */
		void Restart();
		/** While blocked, the grants file cannot be written (a folder holds its temporary file's name) but can be deleted. */
		void BlockSaving(bool bBlocked);
		FString GrantsFile() const;
		McpRemoteStoreDetail::FState& Get() const;

	private:
		TUniquePtr<McpRemoteStoreDetail::FState> State;
		FString Folder;
	};

	/** While it lives, the store calls this thread makes use Store instead of the owner's, which is back when it ends,
	 *  however the test returns. Other threads (the remote door's) keep the owner's meanwhile. A test that spans frames
	 *  keeps one FTestStore and opens a scope for each step. */
	class FTestScope
	{
	public:
		FTestScope();
		explicit FTestScope(TSharedRef<FTestStore> InStore);
		~FTestScope();
		UE_NONCOPYABLE(FTestScope);

		FTestStore& GetStore() const { return *Store; }

	private:
		TSharedRef<FTestStore> Store;
		FTestStore* Previous = nullptr;
	};
}
#endif

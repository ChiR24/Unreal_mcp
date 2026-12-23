#include "Foundation/Authority/McpAuthorityTable.h"

#include "EngineWireLog.h"
#include "EngineWireSettings.h"
#include "Foundation/BridgeHelpers/Security/McpCapToken.h"
#include "HAL/FileManager.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeLock.h"
#include "Misc/Timespan.h"

namespace McpAuthorityTableParts // named: a unity blob merges files, and anonymous helper names collide
{
// How long before its read a stat's times must lie for a later write to show in them. A file system keeps a file's times
// to the second (or two, on FAT), so a write in the same second as the stat taken before a read could leave the stat as
// it was; one this long after the times it holds cannot.
constexpr double SettleSeconds = 2.0;

// How long an unchanged stat stands for the token file before it is read again: a file put in its place with the size and
// the times of the old one leaves the stat as it was.
constexpr double RereadSeconds = 2.0;

// Build the clean candidate table from settings. Scoped tokens are added first so
// a scoped token that collides with the legacy token wins (narrower); the legacy
// token then maps explicitly to Admin (deprecated) only if still unclaimed. A
// scoped entry with an empty token/profile, an Admin scope, or a duplicate
// profile/token is invalid and ignored with a token-free warning.
TArray<FMcpTokenCandidate> BuildCandidates(const UEngineWireSettings& Settings, const FString& StoreToken)
{
	TArray<FMcpTokenCandidate> Candidates;
	TSet<FString> SeenProfiles;
	TSet<FString> SeenTokens;

	for (const FMcpScopedCapabilityToken& Entry : Settings.ScopedCapabilityTokens)
	{
		const FString Profile = Entry.Profile.TrimStartAndEnd().ToLower();
		if (Entry.Token.IsEmpty() || Profile.IsEmpty())
		{
			UE_LOG(LogEngineWireSubsystem, Warning,
				TEXT("Ignoring scoped capability token with an empty token or profile."));
			continue;
		}
		if (Entry.Scopes.Contains(EMcpCapabilityScope::Admin))
		{
			UE_LOG(LogEngineWireSubsystem, Warning,
				TEXT("Ignoring scoped capability token '%s': scoped tokens may not grant admin."), *Profile);
			continue;
		}
		if (SeenProfiles.Contains(Profile) || SeenTokens.Contains(Entry.Token))
		{
			UE_LOG(LogEngineWireSubsystem, Warning,
				TEXT("Ignoring scoped capability token '%s': duplicate profile or token."), *Profile);
			continue;
		}
		SeenProfiles.Add(Profile);
		SeenTokens.Add(Entry.Token);

		FMcpCapabilityPrincipal Scoped;
		Scoped.Identity = FString::Printf(TEXT("scoped:%s"), *Profile);
		Scoped.Scopes = Entry.Scopes;
		Scoped.AllowedPathPrefixes = Entry.AllowedPathPrefixes;
		Scoped.AllowedProjects = Entry.AllowedProjects;
		Scoped.MaxRequestsPerMinute = Entry.MaxRequestsPerMinute;
		Scoped.MaxToolCallsPerMinute = Entry.MaxToolCallsPerMinute;
		Scoped.bAuthenticated = true;
		Candidates.Add({ Entry.Token, MoveTemp(Scoped) });
	}

	// Both legacy tokens are admin and deprecated; only the identity differs. Each
	// is recorded in SeenTokens like a scoped one, because Resolve scans every
	// candidate without breaking (constant time) and a later duplicate would win:
	// an explicit CapabilityToken used to be re-added, and so audited, as
	// 'legacy-store'. Same scopes either way; the identity is what must be right.
	auto AddLegacy = [&Candidates, &SeenTokens](const FString& Token, const TCHAR* Identity)
	{
		if (Token.IsEmpty() || SeenTokens.Contains(Token))
		{
			return;
		}
		FMcpCapabilityPrincipal Legacy;
		Legacy.Identity = Identity;
		Legacy.Scopes = { EMcpCapabilityScope::Admin };
		Legacy.bAuthenticated = true;
		Legacy.bDeprecated = true;
		Candidates.Add({ Token, MoveTemp(Legacy) });
		SeenTokens.Add(Token);
	};
	AddLegacy(Settings.CapabilityToken, TEXT("legacy"));
	// The store's effective token (explicit, persisted, or auto-generated once) so
	// native /mcp matches the same token the bridge uses.
	AddLegacy(StoreToken, TEXT("legacy-store"));

	return Candidates;
}
} // namespace McpAuthorityTableParts

FMcpAuthorityTable& FMcpAuthorityTable::Project()
{
	static FMcpAuthorityTable Table(McpCapabilityTokenStore::TokenFilePath());
	return Table;
}

bool FMcpAuthorityTable::FStamp::operator==(const FStamp& Other) const
{
	return bThere == Other.bThere && Size == Other.Size && Written == Other.Written && Created == Other.Created;
}

FMcpAuthorityTable::FStamp FMcpAuthorityTable::StampNow() const
{
	const FFileStatData Stat = IFileManager::Get().GetStatData(*TokenFile);
	FStamp Out;
	if (Stat.bIsValid && !Stat.bIsDirectory)
	{
		Out.bThere = true;
		Out.Size = Stat.FileSize;
		Out.Written = Stat.ModificationTime;
		Out.Created = Stat.CreationTime;
	}
	return Out;
}

// Built once per change instead of once per request: rebuilding re-ran validation, and so re-logged every warning for a
// malformed entry, on every call, and allocated the whole table each time. The file is read on every call; compared
// with the copy the table was built from, the token never leaves this class. A settings edit shows in the edit
// generation, another settings object in the weak pointer, and a token file rotated on disk (GetEditGeneration counts
// editor property edits only) in the token read.
FMcpTokenCandidates FMcpAuthorityTable::Read(const UEngineWireSettings& Settings, uint32& OutRevision)
{
	const int32 Generation = UEngineWireSettings::GetEditGeneration();
	// The stat is taken before the read, so the read sees the file at least as new as the stat: a write after it shows
	// in a later stat, unless it falls in the same second as times that lie too close to this moment (settled below).
	const FDateTime ReadAt = FDateTime::UtcNow();
	const double ReadSeconds = FPlatformTime::Seconds();
	const FStamp Before = StampNow();
	const FString Token = McpCapabilityTokenStore::ResolveEffectiveToken(&Settings, true, TokenFile);

	FScopeLock Lock(&Mutex);
	++Reads;
	if (!Cached.IsValid() || CachedGeneration != Generation || CachedSettings.Get() != &Settings ||
		!CachedToken.Equals(Token, ESearchCase::CaseSensitive))
	{
		Cached = MakeShared<const TArray<FMcpTokenCandidate>, ESPMode::ThreadSafe>(McpAuthorityTableParts::BuildCandidates(Settings, Token));
		CachedGeneration = Generation;
		CachedSettings = &Settings;
		CachedToken = Token;
		++Rebuilds;
	}
	// The stat of the read the table now holds, even a slower older read that takes the lock last: the table then holds
	// what that read saw, and its older stat sends the next look at the file to read it again.
	Stamp = Before;
	StampSeconds = ReadSeconds;
	const FDateTime Settled = ReadAt - FTimespan::FromSeconds(McpAuthorityTableParts::SettleSeconds);
	bStampSettled = !Before.bThere || (Before.Written < Settled && Before.Created < Settled);
	bCachedFromSettings = !Settings.CapabilityToken.IsEmpty();
	OutRevision = Rebuilds;
	return Cached;
}

uint32 FMcpAuthorityTable::StatRevision(const UEngineWireSettings& Settings)
{
	const int32 Generation = UEngineWireSettings::GetEditGeneration();
	// The settings' own token wins over the file (McpCapabilityTokenStore::ResolveEffectiveToken): with one, the file is
	// not looked at, and the token is compared as a read compares it.
	const bool bFromSettings = !Settings.CapabilityToken.IsEmpty();
	const FStamp Now = bFromSettings ? FStamp() : StampNow();
	{
		FScopeLock Lock(&Mutex);
		const bool bSameToken = bFromSettings ? bCachedFromSettings && CachedToken.Equals(Settings.CapabilityToken, ESearchCase::CaseSensitive)
			: !bCachedFromSettings && bStampSettled && Now == Stamp && FPlatformTime::Seconds() - StampSeconds < McpAuthorityTableParts::RereadSeconds;
		if (Cached.IsValid() && CachedGeneration == Generation && CachedSettings.Get() == &Settings && bSameToken)
		{
			return Rebuilds;
		}
	}
	uint32 Revision = 0;
	Read(Settings, Revision);
	return Revision;
}

int32 FMcpAuthorityTable::ReadsSoFar()
{
	FScopeLock Lock(&Mutex);
	return Reads;
}

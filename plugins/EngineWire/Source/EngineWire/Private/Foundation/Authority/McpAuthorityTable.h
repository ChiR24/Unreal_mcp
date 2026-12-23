#pragma once

#include "CoreMinimal.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/CriticalSection.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UEngineWireSettings;

// A token a caller may present and the principal it resolves to.
struct FMcpTokenCandidate
{
	FString Token;
	FMcpCapabilityPrincipal Principal;
};
using FMcpTokenCandidates = TSharedPtr<const TArray<FMcpTokenCandidate>, ESPMode::ThreadSafe>;

// The tokens callers may present, built from the settings and the token file, and the revision that counts each rebuild:
// a principal resolved under an older revision may carry authority its token no longer has (a settings edit, a token
// file replaced to revoke a leaked one). A shared immutable snapshot is handed out, so a rebuild never changes a table
// another thread is scanning. Any thread.
class FMcpAuthorityTable
{
public:
	// The project's, whose token file is McpCapabilityTokenStore::TokenFilePath().
	static FMcpAuthorityTable& Project();

	// One whose token file is TokenFile (a test replaces a file of its own, never the project's).
	explicit FMcpAuthorityTable(const FString& InTokenFile) : TokenFile(InTokenFile) {}

	// The table as the settings and the token file are now, read from the file, and its revision. A request asks this,
	// so it is judged by the file as it is when it comes.
	FMcpTokenCandidates Read(const UEngineWireSettings& Settings, uint32& OutRevision);

	// The revision Read would give now, for a path too hot to read the token file each time (the live log, once per
	// line). The file is looked at by a stat (whether it is there, its size, when it was written and created) and read
	// only when that differs from the stat taken before the last read, or when that stat was too close to its read to
	// tell a later write from it: a file system keeps whole seconds, or two. So a file written over, renamed over or
	// removed is seen at the next call, with no window, and a settings edit or another settings object at once. One put
	// there with the size and times of the old is seen within two seconds, as the file is then read whatever its stat.
	uint32 StatRevision(const UEngineWireSettings& Settings);

	// How many times the token file was read (tests: an unchanged file is not read again).
	int32 ReadsSoFar();

private:
	// The token file as a stat sees it.
	struct FStamp
	{
		bool bThere = false;
		int64 Size = -1;
		FDateTime Written;
		FDateTime Created;
		bool operator==(const FStamp& Other) const;
	};
	FStamp StampNow() const;

	const FString TokenFile;
	FCriticalSection Mutex;
	FMcpTokenCandidates Cached;
	int32 CachedGeneration = -1;
	// Weak: a raw address can be reused by the next settings object, which a weak pointer tells apart.
	TWeakObjectPtr<const UEngineWireSettings> CachedSettings;
	FString CachedToken;
	bool bCachedFromSettings = false; // the settings' own token, which wins over the file, made CachedToken
	uint32 Rebuilds = 0;
	// The stat taken before the read the table now holds, and whether its times are far enough before that read that a
	// later write cannot share them.
	FStamp Stamp;
	double StampSeconds = 0.0; // when that stat was taken
	bool bStampSettled = false;
	int32 Reads = 0;
};

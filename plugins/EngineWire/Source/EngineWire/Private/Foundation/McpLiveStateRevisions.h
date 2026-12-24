#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// Live editor-state revisions.
//
// Monotonic counters for the mutable editor state a client can pin a precondition
// against: the active selection, the open level/map, the asset registry, and the
// dirty-package set. Unlike the catalog revision - a static build hash the
// gateway thread can safely compare - these change DURING a session, so the
// authoritative read and comparison must happen on the GAME THREAD immediately
// before the mutation. A transport-thread cache would be stale by dispatch time,
// which is exactly the race this exists to close.
//
// The registry is a plain counter store: editor/asset delegates call Advance()
// when state changes (wired separately, on the game thread), and the pre-dispatch
// gate calls CheckPreconditions() with the client's expected values. It holds no
// editor references and reads no editor state itself, so the comparison logic is
// unit-testable without a live world.
enum class EMcpStateKind : uint8
{
	Selection,
	Level,
	AssetRegistry,
	Package
};

using FMcpExpectedRevisions = TMap<EMcpStateKind, int64>;

/** The editor's selection: each package with something selected in it, and a print of what, by name in any order. */
using FMcpSelectedPackages = TMap<FString, uint32>;

struct FMcpLiveStateRevisionSnapshot
{
	int64 Selection = 1;
	int64 Level = 1;
	int64 AssetRegistry = 1;
	int64 Package = 1;

	int64 Max() const;
	TSharedRef<FJsonObject> ToJson() const;
};

struct FMcpExpectedRevisionsParseResult
{
	bool bSuccess = true;
	FMcpExpectedRevisions Revisions;
	FString ErrorCode;
	FString Field;
	FString Pointer;
	FString Message;
};

class FMcpLiveStateRevisions
{
public:
	/** Process-wide registry; the counters outlive any one session or reconnect. */
	static FMcpLiveStateRevisions& Get();

	/** Bump one state's revision, the whole editor's and every reach's (a change every caller sees). Called from
	 *  editor/asset delegates on the game thread. */
	void Advance(EMcpStateKind Kind);

	/** Bump one state's revision for the whole editor, and for each reach whose prefixes Sees accepts (a change inside
	 *  them). A caller held to content paths is told and pinned against its reach's revisions only, so another
	 *  team's edits neither move what it reads nor refuse its pinned calls. */
	void AdvanceWithin(EMcpStateKind Kind, TFunctionRef<bool(const TArray<FString>& Prefixes)> Sees);

	/** The selection changed to Selected: the whole editor's revision moves, and a reach's only when what of it lies inside
	 *  its prefixes, its share, is not what it was. */
	void AdvanceSelection(FMcpSelectedPackages Selected);

	/** What is selected as the tracker starts: no revision moves. The selection is kept, so a reach first read on any
	 *  thread starts from its share of it, and the next change after counts for it. */
	void SetSelection(FMcpSelectedPackages Selected);

	/** The revisions a caller held to Prefixes reads and pins: its reach's, counted from the first time a caller holding
	 *  them read or pinned, up from a number of the reach's own: a pin read under other prefixes is stale, never equal by
	 *  chance. Empty Prefixes: the whole editor's, as Snapshot. */
	FMcpLiveStateRevisionSnapshot SnapshotFor(const TArray<FString>& Prefixes);

	/** CheckPreconditions against the revisions SnapshotFor gives Prefixes. */
	bool CheckPreconditionsFor(
		const TArray<FString>& Prefixes,
		const TMap<EMcpStateKind, int64>& Expected,
		EMcpStateKind& OutKind,
		int64& OutExpected,
		int64& OutCurrent);

	/** Current revision for one state. Starts at McpInitialStateRevision. */
	int64 Current(EMcpStateKind Kind) const;

	FMcpLiveStateRevisionSnapshot Snapshot() const;

	/**
	 * Compare a client's expected revisions against the live values. Returns true
	 * when every expected key matches (an absent key is not pinned, so it never
	 * refuses); on a mismatch returns false and fills OutKind/OutExpected/OutCurrent
	 * with the FIRST stale state, so the refusal names a concrete current reference.
	 * Pure and side-effect free: it never mutates and never touches the editor.
	 */
	bool CheckPreconditions(
		const TMap<EMcpStateKind, int64>& Expected,
		EMcpStateKind& OutKind,
		int64& OutExpected,
		int64& OutCurrent) const;

	/** Reset all counters. Automation-test isolation only. */
	void Reset();

	/** The wire/URI token for a state, so receipts and options share one spelling. */
	static const TCHAR* KeyFor(EMcpStateKind Kind);

	/** Parse a wire token back to its state kind; false for an unknown key. */
	static bool KindFor(const FString& Key, EMcpStateKind& OutKind);

	static FMcpExpectedRevisionsParseResult ParseExpectedRevisions(
		const TSharedPtr<FJsonValue>& Field);

	/** Every wire token, so a refusal can name exactly what is pinnable. */
	static const TArray<FString>& AllKeys();

	static constexpr const TCHAR* StaleStateErrorCode = TEXT("STALE_STATE");

	static constexpr int64 McpInitialStateRevision = 1;

private:
	// One set of path prefixes' own counters (McpLiveStateReach.cpp).
	struct FReach
	{
		TArray<FString> Prefixes;
		TMap<EMcpStateKind, int64> Revisions;
		uint32 SelectionShare = 0;
	};

	/** The reach for Prefixes, made on first use. Mutex held. */
	FReach& ReachFor(const TArray<FString>& Prefixes);

	/** A print of what is selected inside Prefixes. Mutex held. */
	uint32 SelectionShareOf(const TArray<FString>& Prefixes) const;

	static int64 Read(const TMap<EMcpStateKind, int64>& From, EMcpStateKind Kind);
	static FMcpLiveStateRevisionSnapshot SnapshotOf(const TMap<EMcpStateKind, int64>& From);
	static bool FirstStale(
		const TMap<EMcpStateKind, int64>& Live,
		const TMap<EMcpStateKind, int64>& Expected,
		EMcpStateKind& OutKind,
		int64& OutExpected,
		int64& OutCurrent);

	mutable FCriticalSection Mutex;
	TMap<EMcpStateKind, int64> Revisions;
	TMap<FString, FReach> Reaches;
	FMcpSelectedPackages Selection;
};

#pragma once

#include "CoreMinimal.h"
#include "Foundation/McpCapabilityPrincipal.h"

// Who may read a line of the editor's log. A line belongs to the caller whose request logged it: the request the game
// thread served when it was logged (CallerNow), none for a line logged outside every request (the engine's own ticks, a
// Play session, another thread). A caller held to paths reads only its own lines, and of those only one that names no
// content outside its paths: the log records every caller's work, so read whole it told Team A what Team B opened,
// compiled and saved, by path and by bare name. A caller that is not held to paths reads every line. read_log, the live
// log a subscriber is sent, the warnings a reply carries and the count a `logged` expectation reads all ask here; the
// records of the whole editor no request owns (RefuseWholeEditorRecord) are refused a caller held to paths.
namespace McpLogReaders
{
// Whose a line Principal logs is: its caller (McpCapabilityPrincipal::CallOwner) and, held to paths, those paths. What a
// line names by a bare name was judged against its writer's paths when it was logged (NamedNow), so the same caller
// with its paths changed (a profile narrowed) owns none of its earlier lines.
FString OwnerOf(const FMcpCapabilityPrincipal& Principal);

// The owner a line logged now has (OwnerOf the request being served), "" outside every request. Any thread: off the game
// thread no request is served.
FString CallerNow();

// Whether Viewer may read a line Caller logged, before the line is shown: cheap, so a reader asks it under its lock.
bool Owns(const FMcpCapabilityPrincipal& Viewer, const FString& Caller);

// The packages Line names by a bare name, for the request being served when it is held to paths (a line it logs, a line
// it reads), "" otherwise: the judge reads rooted paths, and the engine names a world, an asset, a class or an actor by
// its short name ("UWorld::CleanupWorld for L_TeamB", logged in Team A's own request when its level replaced Team B's).
// Each word that names an object in memory (McpLogWords::ForEachName) adds its outermost package (an actor's or a
// sub-object's too), space-separated, unless the request supplied that word itself or an object of that name lies within
// its reach (inside its paths, or the engine's own): whether its own echo or its own same-named content was shown told it
// what another team had loaded. NamesUnread when the names cannot be looked up (a package save or garbage collection
// running, or an engine with no lookup by short name), so no caller held to paths is shown the line. Game thread: the
// names must be in memory to be looked up, so it is asked while the line is logged.
FString NamedNow(const FString& Line);
extern const TCHAR* const NamesUnread;

// The packages each word of Text names by a bare name, for no caller in particular, whatever request is served or none
// (a Blueprint runtime error is raised in Play, outside every request): one entry per word that names an object in memory,
// every such object's package as NamedNow counts it, space-separated. A record kept for later readers keeps these while
// the objects are in memory, and each reader is judged by them (ActiveNamedOf): a name looked up again at the reading
// found nothing once its object was collected, and was told. {NamesUnread} when the names cannot be looked up now (a
// package save or garbage collection running, or an engine with no lookup by short name). Game thread.
TArray<FString> NamedEach(const FString& Text);

// What NamedNow would have found for the request being served in the text NamedEach read: the packages of each word no
// object of which lay within its reach, "" when it is not held to paths, NamesUnread when they could not be looked up.
// The words its own request supplies are not passed over: such a record is no request's echo.
FString ActiveNamedOf(const TArray<FString>& Named);

// Whether Viewer may read Shown, a line it owns as a reply shows it (redacted), with Named, the packages it names by a
// bare name (NamedNow when it was logged): no content outside its paths is named in either. Game thread.
bool MayShow(const FMcpCapabilityPrincipal& Viewer, const FString& Shown, const FString& Named = FString());

// Owns and MayShow both: whether Viewer is sent a line Caller logged, shown as Shown, naming Named (the live log, a
// capture a reply quotes). Game thread.
bool MayRead(const FMcpCapabilityPrincipal& Viewer, const FString& Caller, const FString& Shown, const FString& Named);

// Both for the request being served; with none (a ticker's work), every line is read.
bool ActiveOwns(const FString& Caller);
bool ActiveMayShow(const FString& Shown, const FString& Named = FString());

// Text the request being served printed itself (a console command's output device), as it may read it: for a caller held
// to paths only the lines that name no content outside them, judged as a line it logged is (ActiveMayShow, with what
// NamedNow finds), since a console variable's value or history can name another team's asset by a bare name; the whole
// text for any other caller. Game thread, inside the call, while what the text names is in memory.
FString ActiveShownText(const FString& Text);

// The log read as RequestId's caller by work that answers it outside its brackets (a ticker stepping the game): its
// warnings and counts are held to that caller as the request's own reply is. Keeps the request being served when
// RequestId has no caller on record.
struct FReadAs
{
	explicit FReadAs(const FString& RequestId);
	FMcpCapabilityPrincipal Caller;
	bool bKnown;
	McpCapabilityPrincipal::FActiveRequestScope Scope;
};

// The text filter read_log takes: "LoadMap|Bringing World" holds alternatives, and a line matches when any one does
// (case ignored).
TArray<FString> SplitAlternatives(const FString& Contains);
bool ContainsAny(const FString& Text, const TArray<FString>& Alternatives);

// The candidates (newest first, matched raw) as a reply shows them to the request being served: redacted, a diagnostic's
// file name kept; oldest first, at most MaxLines. Callers holds the caller that logged each candidate (empty for a file's
// lines, which only a caller not held to paths reads), and Named what each names by a bare name (its NamedNow). A line
// the request may not read is neither shown nor counted, and
// a filtered one counts only when the filter is in what is shown: a guess that hit only text the reply hides (a host
// path) still counted, so the count told it apart. Called outside the history's lock: the redactor asks the engine for
// its content mounts.
TArray<FString> ShowMatches(const TArray<FString>& Candidates, const TArray<FString>& Callers, const TArray<FString>& Named,
                            const TArray<FString>& Alternatives, int32 MaxLines, int32& OutMatched);

// True, with OutWhy, when the request being served is held to paths: What, a subject and its verb ("UnrealBuildTool's log
// records", "Crash reports record"), is a record of the whole editor, every caller's work and every path's, so none of
// it lies under the caller's paths.
bool RefuseWholeEditorRecord(const FString& What, FString& OutWhy);
} // namespace McpLogReaders

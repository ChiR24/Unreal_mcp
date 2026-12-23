/**
 * Source contracts for the editor log as a path-restricted caller reads it: a line belongs to the caller whose request
 * logged it, and a caller held to paths reads only its own lines that name nothing outside its paths, wherever the log
 * reaches it; the records of the whole editor no request owns are refused it.
 *
 * EngineWire.PathGate.LogLines, .LogReach, .ScriptErrors and .Console prove the rule; these fail if a piece stops being
 * wired: the caller kept on each line where it is logged with the packages it names by a bare name (never by a word its
 * request supplied, nor by a name within its reach), every reader of the history asking the rule, each live-log
 * subscriber sent only what it may read on both routes and one with no principal on record nothing, nor one whose
 * authority changed by a revision a stat of the token file tells instead of a read per line, the lines a call quotes from
 * its own run and what a console command prints held the same way and the Blueprint errors a playtest quotes held to the
 * hits and objects within the caller's paths and to what those hits' own text named when they were recorded,
 * each level's hits counted from times of its own, the last editor's end told to a caller held to paths only when the call was its
 * own and to each caller once, the replies answered from a ticker reading the log as their caller, and the whole-editor
 * records refused.
 */

import { readdirSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { isTestSource, sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    .replace(/\r\n?/gu, '\n')
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '');

describe('a path-restricted caller reads only its own lines of the editor log', () => {
  const history = code('Domains/Log/McpLogHistory.cpp');
  const device = code('Domains/Log/McpLogHandlers.cpp');

  it('keeps on each line the caller whose request logged it, on the thread that logged it', () => {
    const serialize = sliceBetween(history, 'void FMcpLogHistory::Serialize(', '\n}\n');
    expect(serialize).toContain('Line.Caller = McpLogReaders::CallerNow();');
    expect(serialize).toContain('Recent.Caller == Line.Caller && Recent.Named == Line.Named');
    // A line's owner is its caller with the paths it held, which its bare names were judged against: the same caller
    // with its paths changed owns none of its earlier lines.
    const readers = code('Domains/Log/McpLogReaders.cpp');
    expect(sliceBetween(readers, 'FString OwnerOf(', '\n}\n')).toContain('return Principal.IsPathRestricted() ? Owner + TEXT("\\n") + FString::Join(Principal.AllowedPathPrefixes, TEXT("\\n")) : Owner;');
    expect(sliceBetween(readers, 'FString CallerNow(', '\n}\n')).toContain('return Active ? OwnerOf(*Active) : FString();');
    expect(sliceBetween(readers, 'bool Owns(', '\n}\n')).toContain('Caller == OwnerOf(Viewer)');
    expect(readers).not.toMatch(/McpCapabilityPrincipal::CallOwner\(\*?Viewer\)/u);
    // What it names by a bare name is looked up while its objects are in memory, before the history's lock.
    expect(serialize.indexOf('Line.Named = McpLogReaders::NamedNow(Line.Message);')).toBeGreaterThan(-1);
    expect(serialize.indexOf('Line.Named = McpLogReaders::NamedNow(Line.Message);')).toBeLessThan(serialize.indexOf('FScopeLock Lock(&Mutex);'));
    expect(code('Domains/Log/McpLogHistory.h')).toMatch(/CanBeUsedOnMultipleThreads\(\) const override \{ return true; \}/u);
    expect(device).toMatch(/CanBeUsedOnMultipleThreads\(\) const override \{ return true; \}/u);
    // The live device takes on the logging thread only a copy, the caller and the bare names; the text filters and the
    // sanitizer run in its game-thread task, so a worker logging thousands of lines does not redact each one.
    const inline = sliceBetween(device, 'virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override', 'AsyncTask(ENamedThreads::GameThread,');
    expect(inline).toContain('FString NamedThere = McpLogReaders::NamedNow(Logged);');
    expect(inline).not.toContain('SanitizeEngineErrorForResponse');
    expect(inline).not.toContain('.Contains(');
    expect(device).toContain('Caller = McpLogReaders::CallerNow(), Named = MoveTemp(NamedThere)]()');
    const task = sliceBetween(device, 'AsyncTask(ENamedThreads::GameThread,', 'BroadcastAutomationEvent(');
    expect(task).toContain('IsNoise(Raw, Verbosity, Category)');
    expect(task).toContain('EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(Raw, false).Left(2048)');
  });

  it('judges the bare names a line holds by the packages they name, and withholds a line it cannot judge', () => {
    const readers = code('Domains/Log/McpLogReaders.cpp');
    const named = sliceBetween(readers, 'FString NamedNow(const FString& Line)', '\n}\n');
    expect(named).toMatch(/if \(!McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\)\s*\{\s*return FString\(\);/u);
    expect(named).toMatch(/if \(UE::IsSavingPackage\(\) \|\| IsGarbageCollecting\(\)\)\s*\{\s*return NamesUnread;/u);
    expect(named).toContain('StaticFindAllObjectsFast(Found, UObject::StaticClass(), Word);');
    // A word the request supplied is never judged (its echo told it what another team had loaded), and a name counts as
    // outside only when no object of that name lies within the caller's reach, each judged by the package it counts as.
    expect(named.indexOf('if (McpLogWords::Supplied(Word))')).toBeGreaterThan(-1);
    expect(named.indexOf('if (McpLogWords::Supplied(Word))')).toBeLessThan(named.indexOf('StaticFindAllObjectsFast('));
    expect(named).toContain('const FString Package = McpCapabilityPrincipal::PackageCountedFor(Object);');
    expect(named).toMatch(/if \(McpCapabilityPrincipal::ActiveRequestPermitsReference\(Package\)\)\s*\{\s*return;/u);
    expect(named).toMatch(/#else\s*return Line\.IsEmpty\(\) \? FString\(\) : FString\(NamesUnread\);/u);
    expect(code('Foundation/McpCapabilityPrincipal.cpp')).toContain('ActiveRequestPermitsPath(PackageCountedFor(Object))');
    // Words are split where no object name continues, so a name holding '-' is looked up whole, and found, never added.
    const words = code('Domains/Log/McpLogWords.cpp');
    expect(words).toContain('FCString::Strchr(INVALID_OBJECTNAME_CHARACTERS, Char) != nullptr');
    expect(words).toContain('FName(Length, Chars + Start, FNAME_Find)');
    // What a held caller's request supplied is kept at its dispatch and read there and in its latent reply.
    const process = code('Core/Requests/McpProcessRequest.cpp');
    expect(process).toMatch(/if \(bKnownCaller && Caller\.IsPathRestricted\(\)\)\s*\{\s*McpReplyScope::Remember\(RequestId, Payload\);\s*\}/u);
    // Every word a call supplies or none: a call supplying more than may be kept is refused before it runs.
    expect(process).toMatch(/Caller\.IsPathRestricted\(\) && !McpLogWords::Remember\(RequestId, Payload\)\)\s*\{[^}]*return SendAutomationError\([^;]*McpLogWords::Refusal\(\), TEXT\("INVALID_ARGUMENT"\)\);/u);
    expect(process.indexOf('!McpLogWords::Remember(')).toBeLessThan(process.indexOf('const McpLogWords::FScope SuppliedWords(RequestId);'));
    expect(sliceBetween(words, 'bool Remember(', '\n}\n')).toMatch(/if \(!Kept::AddWords\([^;]*\)\)\s*\{\s*return false;/u);
    // A request's words are kept with the request the gate holds open, and read only while it is: never pushed out by
    // newer calls, and a step reads its script's only through the link the server made.
    expect(sliceBetween(words, 'bool Remember(', '\n}\n')).toMatch(/McpPrequeueGate::RequestSerial\s*\(\s*RequestId\s*\)/u);
    const scope = sliceBetween(words, 'FScope::FScope(const FString& RequestId)', '\n}\n');
    expect(scope).toMatch(/McpPrequeueGate::IsStepRequest\s*\(\s*RequestId\s*,/u);
    expect(scope).toMatch(/\bIsOpen\s*\(/u);
    expect(sliceBetween(words, 'bool IsOpen(', '\n}\n')).toMatch(/McpPrequeueGate::RequestSerial\s*\(\s*\w+\s*\)\s*==\s*\w+/u);
    expect(words).toMatch(/if \(Depth > MaxSuppliedDepth\)\s*\{\s*return false;/u);
    expect(words).not.toMatch(/\bMaxWords\b/u);
    expect(process).toContain('const McpLogWords::FScope SuppliedWords(RequestId);');
    expect(code('Core/Requests/McpRunOutsideTicker.cpp')).toContain('const McpLogWords::FScope SuppliedWords(RequestId);');
    const may = sliceBetween(readers, 'bool MayShow(const FMcpCapabilityPrincipal& Viewer, const FString& Shown, const FString& Named)', '\n}\n');
    // A record read after its objects may be gone (a Blueprint runtime error) keeps what each of its words named when it
    // was recorded, for no caller in particular, and each reader is judged by those packages, not by a look-up then.
    const each = sliceBetween(readers, 'TArray<FString> NamedEach(const FString& Text)', '\n}\n');
    expect(each).toMatch(/if \(UE::IsSavingPackage\(\) \|\| IsGarbageCollecting\(\)\)\s*\{\s*return \{FString\(NamesUnread\)\};/u);
    expect(each).toContain('StaticFindAllObjectsFast(Found, UObject::StaticClass(), Word);');
    expect(each).toContain('McpCapabilityPrincipal::PackageCountedFor(Object)');
    expect(each).not.toMatch(/ActiveRequest|Supplied\(/u);
    expect(each).toMatch(/#else\s*return Text\.IsEmpty\(\) \? TArray<FString>\(\) : TArray<FString>\{FString\(NamesUnread\)\};/u);
    const of = sliceBetween(readers, 'FString ActiveNamedOf(const TArray<FString>& Named)', '\n}\n');
    expect(of).toMatch(/if \(!McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\)\s*\{\s*return FString\(\);/u);
    expect(of).toMatch(/if \(\w+ == NamesUnread\)\s*\{\s*return NamesUnread;/u);
    expect(of).toMatch(/if \(!\w+\.ContainsByPredicate\(\[\]\(const FString& (\w+)\) \{ return McpCapabilityPrincipal::ActiveRequestPermitsReference\(\1\); \}\)\)/u);
    expect(may).toMatch(/if \(Named == NamesUnread\)\s*\{\s*return false;/u);
    expect(may).toContain('Judge.Text(Shown, Reach, Replaced);');
    expect(may).toContain('Judge.Text(Named, Reach, Replaced);');
    const table = JSON.parse(readFileSync(resolve(privateRoot, '../FeatureDetection.json'), 'utf8')) as { features: { name: string; define?: boolean }[] };
    expect(table.features.find((row) => row.name === 'FIND_ALL_OBJECTS_FAST')?.define).toBe(true);
    // The map loader names the world it closes by its package path.
    const load = code('Safety/McpSafeOperationsMapLoad.h');
    expect(load).not.toMatch(/\*CurrentWorld->GetName\(\)/u);
    expect(load).toContain('*CurrentWorld->GetOutermost()->GetName(), *MapPath);');
  });

  it('asks the rule in every reader of the history', () => {
    expect(sliceBetween(history, 'TArray<FString> FMcpLogHistory::Read(', '\n}\n')).toContain('McpLogReaders::ShowMatches(Candidates, Callers, Named,');
    const count = sliceBetween(history, 'int32 FMcpLogHistory::CountSince(', '\n}\n');
    expect(count).toContain('McpLogReaders::ActiveOwns(Line.Caller)');
    expect(count).toContain('McpLogReaders::ActiveMayShow(Shown, Each.Get<2>())');
    const warnings = sliceBetween(history, 'TArray<FString> FMcpLogHistory::WarningsSince(', '\n}\n');
    expect(warnings).toContain('McpLogReaders::ActiveOwns(Line.Caller)');
    expect(warnings).toContain('FMcpScriptErrors::Get().LinesSince(SinceSeconds, ScriptMessages)');
    expect(warnings).not.toContain('NamedNow(');
    expect(warnings).toContain('McpLogReaders::ActiveMayShow(Text, Raw.Get<2>())');
    // The Blueprint errors a warning list, a playtest, explore_level and runtime_report quote are held at the store, by
    // the Blueprint and the package each hit and each named object recorded, and by the bare names its message and cause
    // give: a caller held to paths is told of an error one of its own objects raised, with only its own hits and objects.
    const errors = code('Domains/Log/McpScriptErrors.cpp');
    const record = sliceBetween(errors, 'void FMcpScriptErrors::Record(', '\n}\n');
    expect(record).toMatch(/AddHit\(\w+, McpCapabilityPrincipal::PackageCountedFor\((\w+)\), ObjectLabel\(\1\),/u);
    // Every hit is recorded through Record, which reads what the hit said (its text, its object's variables, the cause)
    // with the bare names each gives looked up then, for no caller in particular.
    const raised = sliceBetween(errors, 'void FMcpScriptErrors::OnScriptException(', '\n}\n');
    expect(raised.match(/\bRecord\(/gu)).toHaveLength(2);
    expect(raised).not.toMatch(/NamedEach\(|Diagnose\(/u);
    expect(record).toMatch(/MakeSaid\([^;]*BlueprintValues\([^;]*McpScriptErrorCause::Diagnose\(/u);
    const said = sliceBetween(errors, 'FMcpScriptErrors::FSaid FMcpScriptErrors::MakeSaid(', '\n}\n');
    expect(said.match(/McpLogReaders::NamedEach\(/gu)).toHaveLength(2);
    expect(said).toContain('GetStringField(TEXT("detail"))');
    // Each source keeps its own hit times, within a bound (which source drops what past it, EngineWire.PathGate.ScriptErrors
    // proves: another level's flood never pushes out a level's few hits).
    const hit = sliceBetween(errors, 'void FMcpScriptErrors::AddHit(', '\n}\n');
    expect(hit).toMatch(/\w+\.Recent\.Add\(FMcpLogHistory::Now\(\)\);/u);
    expect(hit).toMatch(/if \(\+\+\w+\.HitsKept > MaxHitsKept\)/u);
    expect(hit).toMatch(/\.Objects\.Add\(\{\w+, \w+\}\);/u);
    expect(hit).toMatch(/< MaxObjectsNamed/u);
    // A source's text is read at its first hit, and again only while the names it gave could not be looked up.
    expect(hit).toMatch(/\|\|\s*IsUnread\s*\(\s*\w+\s*\.\s*Said\s*\)/u);
    expect(code('Domains/Log/McpScriptErrors.h')).not.toMatch(/TArray<FHit>|\bHits;/u);
    const views = code('Domains/Log/McpScriptErrorViews.cpp');
    for (const reader of ['TArray<FString> FMcpScriptErrors::LinesSince(', 'TArray<TSharedPtr<FJsonValue>> FMcpScriptErrors::ToJson(']) {
      expect(sliceBetween(views, reader, '\n}\n'), reader).toMatch(/if \(!ActiveView\(\w+, \w+\)\)\s*\{\s*continue;/u);
    }
    const since = sliceBetween(views, 'int32 FMcpScriptErrors::HitsSince(', '\n}\n');
    expect(since).toMatch(/if \(!\w+\.Sources\[\w+\]\)\s*\{\s*continue;/u);
    expect(since).toMatch(/(\w+)\.Recent\[(\w+)\] >= \w+; --\2\)/u);
    expect(since).toMatch(/\w+ \|= \w+\.Dropped >= \w+;/u);
    const lines = sliceBetween(views, 'TArray<FString> FMcpScriptErrors::LinesSince(', '\n}\n');
    // A window that lost some of its hits is told as "at least" that many, never left out.
    expect(lines).toMatch(/const int32 (\w+) = HitsSince\(\w+, \w+, \w+, (\w+)\);\s*if \(\1 == 0 && !\2\)\s*\{\s*continue;/u);
    expect(lines).toMatch(/\w+ \? FString::Printf\(TEXT\(" \(at least %dx[^"]*"\), FMath::Max\(\w+, 1\)\)/u);
    expect(lines).toMatch(/FString::Join\(\w+\.Objects, TEXT\(", "\)\)/u);
    // The text and cause told are those of the source the view chose, one of the reader's own.
    expect(lines).toMatch(/\.\s*Sources\s*\[\s*\w+\s*\.\s*Told\s*\]\s*\.\s*Said\s*;/u);
    const json = sliceBetween(views, 'TArray<TSharedPtr<FJsonValue>> FMcpScriptErrors::ToJson(', '\n}\n');
    expect(json).toMatch(/SetNumberField\(TEXT\("count"\), \w+\.Count\)/u);
    expect(json).toMatch(/SetNumberField\(TEXT\("firstGameSeconds"\), \w+\.GameSeconds\)/u);
    expect(json).toMatch(/\.\s*Sources\s*\[\s*\w+\s*\.\s*Told\s*\]\s*\.\s*Said\s*;/u);
    expect(json).toMatch(/SetObjectField\s*\(\s*TEXT\s*\(\s*"values"\s*\)\s*,\s*\w+\s*\.\s*Values\s*\)/u);
    const view = sliceBetween(views, 'bool FMcpScriptErrors::ActiveView(', '\n}\n');
    expect(view).toMatch(/if \(!McpCapabilityPrincipal::ActiveRequestPermitsReference\(\w+\.BlueprintPath\)\)\s*\{\s*return false;/u);
    expect(view).toMatch(/McpCapabilityPrincipal::ActiveRequestPermitsReference\(\w+\.Package\)/u);
    expect(view).toMatch(/if \(\w+\.Count == 0\)\s*\{\s*return false;/u);
    // Only a source the reader reads may give the text, judged by the packages its names gave when it was recorded, and
    // each of that hit's variables by its own; nothing is looked up again.
    expect(view).toMatch(/\w+\s*\.\s*Sources\s*\[\s*\w+\s*\]\s*&&\s*McpLogReaders::ActiveMayShow\s*\(\s*\w+\s*,\s*McpLogReaders::ActiveNamedOf\s*\(\s*\w+\s*\.\s*TextNamed\s*\)\s*\)/u);
    expect(view).toMatch(/ValuesNamed\s*\.\s*Find\s*\([^;]*\)\s*;\s*if\s*\(\s*\w+\s*&&\s*McpLogReaders::ActiveMayShow\s*\(\s*FString\s*\(\s*\)\s*,\s*McpLogReaders::ActiveNamedOf\s*\(\s*\*\s*\w+\s*\)\s*\)/u);
    expect(views).not.toContain('NamedNow(');
    expect(errors + views).not.toContain('Algo::AllOf(');
    const show = sliceBetween(code('Domains/Log/McpLogReaders.cpp'), 'TArray<FString> ShowMatches(', '\n}\n');
    expect(show).toMatch(/if \(bHeld && !Owns\(\*Active,/u);
    expect(show).toContain('(!bHeld || MayShow(*Active, Shown, Named.IsValidIndex(Index) ? Named[Index] : FString()))');
  });

  it('sends each live-log subscriber only what its principal may read, on both routes', () => {
    expect(device).toMatch(/BroadcastAutomationEvent\(Event, \[&Caller, &Message, &Named\]\(const FMcpCapabilityPrincipal& Viewer\)\s*\{\s*return McpLogReaders::MayRead\(Viewer, Caller, Message, Named\);/u);
    expect(sliceBetween(code('Domains/Log/McpLogReaders.cpp'), 'bool MayRead(', '\n}\n')).toContain('return Owns(Viewer, Caller) && MayShow(Viewer, Shown, Named);');
    const funnel = sliceBetween(code('Core/Subsystem/EngineWireSubsystemResponses.cpp'), 'void UEngineWireSubsystem::BroadcastAutomationEvent(', '\n}\n');
    expect(funnel).toContain('SendRawMessageToLogSubscribers(SerializedEvent, MayRead)');
    expect(funnel).toContain('BroadcastLogEventNotification(Event, MayRead)');
    // A subscriber with no principal on record is sent nothing: none read as one held to no path. One whose authority
    // changed since it authenticated is sent nothing and unsubscribed, as the refusal of its next request does.
    const responses = code('Transport/Connection/McpConnectionManagerResponses.cpp');
    const sockets = sliceBetween(responses, 'FMcpConnectionManager::LogRecipients(', '\n}\n');
    expect(sockets).toMatch(/if \(!FindLiveSocketPrincipal\(Sock\.Get\(\), (\w+)\)\)\s*\{\s*return true;\s*\}\s*if \(\1\.AuthorityRevision != (\w+)\)\s*\{\s*\w+\.Add\(Sock\.Get\(\)\);\s*return true;\s*\}\s*return !MayRead\(\1\);/u);
    expect(sockets).toMatch(/const uint32 (\w+) = McpCapabilityPrincipal::StatAuthorityRevision\(\*GetDefault<UEngineWireSettings>\(\)\);/u);
    expect(sockets).toMatch(/FScopeLock Lock\(&LogSubscribersMutex\);\s*for \(FMcpBridgeWebSocket \*(\w+) : \w+\)\s*\{\s*LogSubscriberSockets\.Remove\(\1\);/u);
    // The revision is asked for only when a socket is subscribed: an idle log asks for none.
    expect(sockets.indexOf('if (Subscribers.IsEmpty())')).toBeGreaterThan(-1);
    expect(sockets.indexOf('if (Subscribers.IsEmpty())')).toBeLessThan(sockets.indexOf('StatAuthorityRevision('));
    expect(sliceBetween(responses, 'bool FMcpConnectionManager::SendRawMessageToLogSubscribers(', '\n}\n')).toContain('for (const TSharedPtr<FMcpBridgeWebSocket> &Sock : LogRecipients(MayRead))');
    const authority = code('Transport/Connection/McpConnectionManagerAuthority.cpp');
    expect(sliceBetween(authority, 'bool FMcpConnectionManager::FindLiveSocketPrincipal(', '\n}\n')).toMatch(/if \(!Found \|\| !AuthenticatedSockets\.Contains\(SocketPtr\)\)\s*\{\s*return false;/u);
    // Forgetting a socket's principal (told to authenticate again, a bad hello, teardown) drops its log subscription too.
    const forget = sliceBetween(authority, 'void FMcpConnectionManager::ForgetSocketPrincipal(', '\n}\n');
    expect(forget).toContain('SocketPrincipals.Remove(SocketPtr);');
    expect(forget).toContain('LogSubscriberSockets.Remove(SocketPtr);');
    expect(sliceBetween(authority, 'bool FMcpConnectionManager::AuthorizeAutomationRequest(', 'REAUTHENTICATION_REQUIRED')).toContain('ForgetSocketPrincipal(Socket.Get());');
    const notifications = code('MCP/Transport/Methods/McpNativeTransportNotifications.cpp');
    const sessions = sliceBetween(notifications, 'TSet<FString> FMcpNativeTransport::LogEventRecipients(', '\n}\n');
    expect(sessions).toContain('const FMcpCapabilityPrincipal Principal = GetSessionPrincipal(*It, &bOnRecord);');
    // A session whose authority changed since its last request is skipped, not unsubscribed: its next request takes
    // that authority as it is now (VerifySessionPrincipal) and the subscription resumes.
    expect(sessions).toMatch(/const uint32 (\w+) = McpCapabilityPrincipal::StatAuthorityRevision\(\*GetDefault<UEngineWireSettings>\(\)\);[\s\S]*if \(!bOnRecord \|\| Principal\.AuthorityRevision != \1 \|\| !MayRead\(Principal\)\)/u);
    expect(sessions.indexOf('if (SubscribedSessions.IsEmpty())')).toBeGreaterThan(-1);
    expect(sessions.indexOf('if (SubscribedSessions.IsEmpty())')).toBeLessThan(sessions.indexOf('StatAuthorityRevision('));
    expect(sessions).not.toMatch(/LogEventSubscribedSessions\.Remove\(/u);
    expect(code('MCP/Transport/McpNativeTransportSessionPrincipals.cpp')).toMatch(/if \(McpIsNativePrincipalSwap\(\*Bound, Presented\)\)\s*\{\s*return false;\s*\}[\s\S]*\*Bound = Presented;/u);
    const native = sliceBetween(notifications, 'int32 FMcpNativeTransport::BroadcastLogEventNotification(', '\n}\n');
    expect(native.indexOf('LogEventRecipients(MayRead)')).toBeGreaterThan(-1);
    expect(native.indexOf('LogEventRecipients(MayRead)')).toBeLessThan(native.indexOf('NotificationStreams'));
    expect(code('MCP/Transport/McpNativeTransportSessionPrincipals.cpp')).toContain('*bOutOnRecord = Found != nullptr;');
  });

  it('stats the token file for the live log and reads it only once it changed, and reads it for a request on every call', () => {
    // Both routes ask for the revision once per log line. The stat revision hands the table back only while the settings
    // are unchanged and the token file's stat is the one taken before the last read, with times far enough before that
    // read for a later write to show in them, and that read is recent; anything else reads the file, so a replaced file
    // is seen at the next line.
    const table = code('Foundation/Authority/McpAuthorityTable.cpp');
    const stat = sliceBetween(table, 'uint32 FMcpAuthorityTable::StatRevision(', '\n}\n');
    expect(stat).toMatch(/\bStampNow\s*\(\s*\)/u);
    expect(stat).not.toMatch(/ResolveEffectiveToken|ReadTokenFile/u);
    // A file with the size and times of the one it replaced shows in no stat, so an unchanged one stands only so long.
    expect(stat).toMatch(/StampSeconds\s*<\s*McpAuthorityTableParts::RereadSeconds/u);
    expect(stat).toMatch(/\bRead\s*\(\s*Settings\s*,/u);
    const stamp = sliceBetween(table, 'FMcpAuthorityTable::FStamp FMcpAuthorityTable::StampNow(', '\n}\n');
    expect(stamp).toMatch(/IFileManager::Get\s*\(\s*\)\s*\.\s*GetStatData\s*\(\s*\*\s*TokenFile\s*\)/u);
    for (const field of ['FileSize', 'ModificationTime', 'CreationTime']) {
      expect(stamp, field).toMatch(new RegExp(String.raw`\.\s*${field}\b`, 'u'));
    }
    // A read takes the stat before it reads the file, so what it read is at least as new as the stat it keeps
    // (EngineWire.Foundation.CapabilityPrincipal.TokenFileRevision proves a replaced file is seen at the next line).
    const read = sliceBetween(table, 'FMcpTokenCandidates FMcpAuthorityTable::Read(', '\n}\n');
    const stampAt = read.search(/\bStampNow\s*\(/u);
    expect(stampAt).toBeGreaterThan(-1);
    expect(stampAt).toBeLessThan(read.search(/McpCapabilityTokenStore::ResolveEffectiveToken\s*\(\s*&\s*Settings\s*,\s*true\s*,\s*TokenFile\s*\)/u));
    // A request's revision and Resolve read the file every time; only what is sent outside a request takes the stat
    // revision: a log line and an update of ue://changes, on each route.
    const principal = code('Foundation/McpCapabilityPrincipal.cpp');
    const projectRead = /FMcpAuthorityTable::Project\s*\(\s*\)\s*\.\s*Read\s*\(\s*Settings\s*,/u;
    expect(sliceBetween(principal, 'uint32 AuthorityRevision(', '\n}\n')).toMatch(projectRead);
    expect(sliceBetween(principal, 'FMcpCapabilityPrincipal Resolve(', '\n}\n')).toMatch(projectRead);
    expect(sliceBetween(principal, 'uint32 StatAuthorityRevision(', '\n}\n')).toMatch(/FMcpAuthorityTable::Project\s*\(\s*\)\s*\.\s*StatRevision\s*\(\s*Settings\s*\)/u);
    expect(code('Foundation/McpCapabilityPrincipal.h')).not.toMatch(/WindowSeconds/u);
    const askers = readdirSync(privateRoot, { recursive: true, encoding: 'utf8' })
      .map((file) => file.replaceAll('\\', '/'))
      .filter((file) => /\.(cpp|h)$/u.test(file) && !isTestSource(file) && !/^Foundation\/(McpCapabilityPrincipal\.|Authority\/)/u.test(file))
      .filter((file) => /StatAuthorityRevision\(|\.StatRevision\(/u.test(code(file)));
    expect(askers.sort()).toEqual([
      'MCP/Transport/Methods/McpNativeTransportChangeUpdates.cpp',
      'MCP/Transport/Methods/McpNativeTransportNotifications.cpp',
      'Transport/Connection/McpConnectionManagerChanges.cpp',
      'Transport/Connection/McpConnectionManagerResponses.cpp',
    ]);
    // Every bridge client an update goes to, held to paths or not, is current; one that signs in again hears anew.
    const updates = code('Transport/Connection/McpConnectionManagerChanges.cpp');
    expect(updates).toMatch(/if \(bEveryDue && IsCurrent\(\*Principal\)\)\s*\{\s*Targets\.Add\(Sock\);/u);
    expect(updates).toMatch(/if \(IsCurrent\(\*Principal\)\)\s*\{\s*Heard\.Moves = Moves;\s*HeldTargets\.Emplace\(/u);
    expect(sliceBetween(code('Transport/Connection/McpConnectionManagerAuthority.cpp'), 'SocketPrincipals.Add(SocketPtr, Principal);', '}'))
      .toContain('HeldChangesHeard.Remove(SocketPtr);');
    const authorize = sliceBetween(code('Transport/Connection/McpConnectionManagerAuthority.cpp'), 'bool FMcpConnectionManager::AuthorizeAutomationRequest(', 'REAUTHENTICATION_REQUIRED');
    expect(authorize).toContain('!= McpCapabilityPrincipal::AuthorityRevision(*GetDefault<UEngineWireSettings>())');
  });

  it('quotes a call its own log, an import or a level save its reason, only as its caller may read them', () => {
    const capture = code('Core/Requests/McpLogCapture.cpp');
    const serialize = sliceBetween(capture, 'void FMcpLogCapture::Serialize(', '\n}\n');
    expect(serialize).toContain('(Held && !McpLogReaders::Owns(*Held, McpLogReaders::CallerNow()))');
    expect(serialize).toContain('Each.Named = Held ? McpLogReaders::NamedNow(Each.Line.Text) : FString();');
    expect(serialize.indexOf('NamedNow(')).toBeLessThan(serialize.indexOf('FScopeLock Lock(&Guard);'));
    expect(code('Core/Requests/McpLogCapture.h')).toMatch(/CanBeUsedOnAnyThread\(\) const override \{ return true; \}/u);
    // The capture asks whose request logged a line on the thread that hands it the line. GLog hands a device that may be
    // used on several threads each line on the thread that logged it, before the log call returns. Any other device gets
    // its lines later, on GLog's own logging thread, where no request is served and a line's caller can no longer be told.
    expect(code('Core/Requests/McpLogCapture.h')).toMatch(/CanBeUsedOnMultipleThreads\(\) const override \{ return true; \}/u);
    const take = sliceBetween(capture, 'TArray<FMcpLogCapture::FLine> FMcpLogCapture::TakeShown()', '\n}\n');
    expect(take).toContain('McpLogReaders::MayShow(*Held, EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(Each.Line.Text), Named)');
    const console = code('Domains/ConsoleCommand/McpConsoleHandlers.cpp');
    expect(console).toContain('TUniquePtr<FMcpLogCapture> LogCapture = MakeUnique<FMcpLogCapture>();');
    expect(console).toContain('LogCapture->TakeShown()');
    expect(console).not.toContain('FMcpOutputCapture LogCapture');
    expect(console).not.toContain('FlushThreadedLogs');
    expect(code('Domains/AssetWorkflow/Operations/McpImportLogCapture.h')).toContain('class FMcpImportLogCapture : public FMcpLogCapture');
    expect(code('Safety/McpSafeOperationsLevelSave.h')).toContain('class FMcpLevelSaveReasonCapture : public FMcpLogCapture');
    // EngineWire's own lines are left out only of an import's and a level save's reason, which they repeat; console_command's
    // log keeps them for every caller, as it always quoted them (a held caller's judged like any other line).
    expect(serialize).toMatch(/if \(bLeavesOutOwnLines\)\s*\{\s*const FString Name = Category\.ToString\(\);\s*if \(Name\.StartsWith\(TEXT\("LogEngineWire"\)\) \|\| Name\.StartsWith\(TEXT\("LogMcp"\)\)\)/u);
    expect(code('Core/Requests/McpLogCapture.h')).toMatch(/explicit FMcpLogCapture\([^)]*bool bInLeavesOutOwnLines = false\);/u);
    expect(code('Domains/AssetWorkflow/Operations/McpImportLogCapture.h')).toContain('FMcpImportLogCapture() : FMcpLogCapture(ELogVerbosity::Warning, 20, true) {}');
    expect(code('Safety/McpSafeOperationsLevelSave.h')).toContain('FMcpLevelSaveReasonCapture() : FMcpLogCapture(ELogVerbosity::Warning, MAX_int32, true) {}');
    // What the command printed itself (a console variable's value can name another team's asset by a bare name) is judged
    // for a held caller as its log lines are, line by line, before it is cut and filtered.
    expect(console).toMatch(/LeanConsoleText\(McpLogReaders::ActiveShownText\(OutputCapture\.TrimStartAndEnd\(\)\), Filter\)/u);
    const shown = sliceBetween(code('Domains/Log/McpLogReaders.cpp'), 'FString ActiveShownText(const FString& Text)', '\n}\n');
    expect(shown).toMatch(/if \(!McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\)\s*\{\s*return Text;/u);
    expect(shown).toContain('return !ActiveMayShow(EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(Line), NamedNow(Line));');
    for (const file of ['Domains/AssetWorkflow/Operations/McpImportLogCapture.h', 'Safety/McpSafeOperationsLevelSave.h']) {
      expect(code(file), file).not.toContain('AddOutputDevice(this)');
    }
  });

  it('tells a caller held to paths how the last editor ended only when its own call was running, and each caller once', () => {
    const ledger = code('Core/Requests/McpInflightLedger.cpp');
    expect(ledger).toContain('Row->SetStringField(TEXT("owner"), Entry.Owner);');
    expect(ledger).toMatch(/EndedIn\.FindOrAdd\(\w+\)\.Owners\.Add\(\w+\);/u);
    // Each caller is told once, a held one of its own call only, and telling one uses up no other's notice.
    const warn = sliceBetween(ledger, 'void FMcpInflightLedger::WarnIfEndedIn(', '\n}\n');
    expect(warn).toMatch(/(\w+) \? McpCapabilityPrincipal::CallOwner\(\*\1\) : FString\(\);/u);
    expect(warn).toMatch(/(\w+) && \1->IsPathRestricted\(\) && !\w+->Owners\.Contains\(\w+\)/u);
    expect(warn).toMatch(/\w+->Told\.Contains\(\w+\)/u);
    expect(warn).toMatch(/\w+->Told\.Add\(\w+\);/u);
    expect(warn).not.toMatch(/EndedIn\.Remove\(|Owners->Remove\(/u);
    const process = code('Core/Requests/McpProcessRequest.cpp');
    expect(process).toContain('FMcpInflightLedger::Get().Dispatch(RequestId, Capability, bKnownCaller ? McpCapabilityPrincipal::CallOwner(Caller) : FString());');
    const warned = process.indexOf('FMcpInflightLedger::Get().WarnIfEndedIn(Capability, bKnownCaller ? &Caller : nullptr);');
    expect(warned).toBeGreaterThan(process.indexOf('const McpCapabilityPrincipal::FActiveRequestScope CallerScope('));
  });

  it('reads the log as the caller in the replies a ticker answers', () => {
    // sample_motion's ticker reads the log itself, so as its caller.
    const motion = code('Domains/ControlActor/McpActorMotionSample.cpp');
    const reader = motion.indexOf('const McpLogReaders::FReadAs Reader(');
    expect(reader).toBeGreaterThan(-1);
    expect(motion.slice(reader).search(/WarningsSince\(/u)).toBeGreaterThan(-1);
    expect(motion.slice(reader).search(/WarningsSince\(/u)).toBeLessThan(400);
    // step_frame and playtest read it inside RunLatentReply, which opens the caller's scope again.
    expect(code('Domains/ControlEditor/McpEditorPlay.cpp')).toMatch(/RunLatentReply\(RequestId, TEXT\("control_editor step_frame"\),[\s\S]{0,200}SendStepped\(Self,/u);
    expect(code('Domains/Play/McpPlaytest.cpp')).toMatch(/RunLatentReply\(RequestId, TEXT\("control_editor playtest"\), \[Self, Run, RequestId, Socket, Ended\]\(\) \{[\s\S]{0,200}= Judge\(\*Run,/u);
    expect(code('Core/Requests/McpRunOutsideTicker.cpp')).toContain('const McpCapabilityPrincipal::FActiveRequestScope CallerScope(bKnownCaller ? &Caller : nullptr);');
    // explore_level reads the Blueprint errors of its round there too, so the store judges them as its caller.
    expect(code('Domains/Play/McpExplore.cpp')).toMatch(/RunLatentReply\(RequestId, TEXT\("control_editor explore_level"\), \[[^\]]*\]\(\) \{[\s\S]{0,300}FMcpScriptErrors::Get\(\)\.LinesSince\(Since, Messages\)/u);
    expect(code('Domains/Debug/Contracts/McpContractsLogged.cpp')).toMatch(/if \(bGame && McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\)\s*\{\s*return Unknown\(/u);
  });

  it('refuses a caller held to paths the records of the whole editor', () => {
    expect(sliceBetween(device, 'if (SubAction == TEXT("read_log"))', 'FMcpLogHistory::Get().Read(')).toMatch(/if \(Record && McpLogReaders::RefuseWholeEditorRecord\(Record, Refusal\)\)/u);
    const insights = code('Domains/Insights/McpInsightsHandlers.cpp');
    expect(insights.indexOf('McpLogReaders::RefuseWholeEditorRecord(')).toBeGreaterThan(-1);
    expect(insights.indexOf('McpLogReaders::RefuseWholeEditorRecord(')).toBeLessThan(insights.indexOf('if (SubAction == TEXT("start_session"))'));
    const outputs = code('Domains/SystemControl/McpSystemOutputFiles.cpp');
    for (const handler of ['bool HandleListOutputFiles(', 'bool HandleDeleteOutputFile(']) {
      expect(sliceBetween(outputs, handler, '\n}\n').slice(0, 600), handler).toContain('McpLogReaders::RefuseWholeEditorRecord(');
    }
    expect(code('Domains/SystemControl/McpSystemOutputFileRead.cpp')).toContain('ActiveRequestIsPathRestricted()');
  });
});

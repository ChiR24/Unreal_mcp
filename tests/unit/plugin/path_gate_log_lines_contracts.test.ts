/**
 * Source contracts for the editor log as a path-restricted caller reads it: a line belongs to the caller whose request
 * logged it, and a caller held to paths reads only its own lines that name nothing outside its paths, wherever the log
 * reaches it; the records of the whole editor no request owns are refused it.
 *
 * EngineWire.PathGate.LogLines proves the rule; these fail if a piece stops being wired: the caller kept on each line
 * where it is logged with the packages it names by a bare name, every reader of the history asking the rule, each live-log subscriber sent only what it may read
 * on both routes, the replies answered from a ticker reading the log as their caller, and the whole-editor records
 * refused.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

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
    // What it names by a bare name is looked up while its objects are in memory, before the history's lock.
    expect(serialize.indexOf('Line.Named = McpLogReaders::NamedNow(Line.Message);')).toBeGreaterThan(-1);
    expect(serialize.indexOf('Line.Named = McpLogReaders::NamedNow(Line.Message);')).toBeLessThan(serialize.indexOf('FScopeLock Lock(&Mutex);'));
    expect(code('Domains/Log/McpLogHistory.h')).toMatch(/CanBeUsedOnMultipleThreads\(\) const override \{ return true; \}/u);
    expect(device).toMatch(/CanBeUsedOnMultipleThreads\(\) const override \{ return true; \}/u);
    expect(device).toMatch(/Caller = McpLogReaders::CallerNow\(\),\s*Named = McpLogReaders::NamedNow\(FString\(V\)\)\]/u);
  });

  it('judges the bare names a line holds by the packages they name, and withholds a line it cannot judge', () => {
    const readers = code('Domains/Log/McpLogReaders.cpp');
    const named = sliceBetween(readers, 'FString NamedPackages(const FString& Line)', '\n}\n');
    expect(named).toMatch(/if \(!IsInGameThread\(\) \|\| UE::IsSavingPackage\(\) \|\| IsGarbageCollecting\(\)\)\s*\{\s*return NamesUnread;/u);
    expect(named).toContain('StaticFindAllObjectsFast(Found, UObject::StaticClass(), Word);');
    expect(named).toMatch(/#else\s*return Line\.IsEmpty\(\) \? FString\(\) : FString\(NamesUnread\);/u);
    const may = sliceBetween(readers, 'bool MayShow(const FMcpCapabilityPrincipal& Viewer, const FString& Shown, const FString& Named)', '\n}\n');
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
    expect(warnings).toContain('McpLogReaders::ActiveMayShow(Line, McpLogReaders::NamedNow(Line))');
    expect(warnings).toContain('McpLogReaders::ActiveMayShow(Text, Raw.Get<2>())');
    const show = sliceBetween(code('Domains/Log/McpLogReaders.cpp'), 'TArray<FString> ShowMatches(', '\n}\n');
    expect(show).toMatch(/if \(bHeld && !Owns\(\*Active,/u);
    expect(show).toContain('(!bHeld || MayShow(*Active, Shown, Named.IsValidIndex(Index) ? Named[Index] : FString()))');
  });

  it('sends each live-log subscriber only what its principal may read, on both routes', () => {
    expect(device).toMatch(/BroadcastAutomationEvent\(Event, \[&Caller, &Message, &Named\]\(const FMcpCapabilityPrincipal& Viewer\)\s*\{\s*return McpLogReaders::Owns\(Viewer, Caller\) && McpLogReaders::MayShow\(Viewer, Message, Named\);/u);
    const funnel = sliceBetween(code('Core/Subsystem/EngineWireSubsystemResponses.cpp'), 'void UEngineWireSubsystem::BroadcastAutomationEvent(', '\n}\n');
    expect(funnel).toContain('SendRawMessageToLogSubscribers(SerializedEvent, MayRead)');
    expect(funnel).toContain('BroadcastLogEventNotification(Event, MayRead)');
    const bridge = sliceBetween(code('Transport/Connection/McpConnectionManagerResponses.cpp'), 'bool FMcpConnectionManager::SendRawMessageToLogSubscribers(', '\n}\n');
    expect(bridge).toContain('if (MayRead(GetSocketPrincipal(Sock.Get())) && Sock->Send(Message))');
    const native = sliceBetween(code('MCP/Transport/Methods/McpNativeTransportNotifications.cpp'), 'int32 FMcpNativeTransport::BroadcastLogEventNotification(', '\n}\n');
    expect(native.indexOf('if (!MayRead(GetSessionPrincipal(*It)))')).toBeGreaterThan(-1);
    expect(native.indexOf('if (!MayRead(GetSessionPrincipal(*It)))')).toBeLessThan(native.indexOf('NotificationStreams'));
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

/**
 * Source contracts for reply confinement: what a path-restricted caller is told stays inside its paths, whatever the
 * handler or the reply funnel's enrichment put in it.
 *
 * EngineWire.PathGate.ReplyScope proves the judgment and EngineWire.PathGate.HeldReply the reply as its caller; these
 * fail if a piece stops being wired: the caller kept past the point the funnel forgets it, the reply built as that caller
 * from the hold to the send, confined after every addition and before either route sends it, the native receipt
 * confined last, a captured step's reply confined before a script reads it, a reply that arrives off the game thread
 * moved onto it first, and what the request (or a script step) named remembered before it runs.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    .replace(/\r\n/gu, '\n') // a Windows checkout holds the sources with CRLF line endings
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '');

describe('a path-restricted caller is told only what lies inside its paths', () => {
  const funnel = code('Core/Subsystem/EngineWireSubsystemResponses.cpp');
  const send = sliceBetween(funnel, 'void UEngineWireSubsystem::SendAutomationResponse(', '\n}\n');

  it('keeps the caller from the gate past the point the funnel forgets it', () => {
    expect(send).not.toBe('');
    const held = send.indexOf('\n    const McpReplyScope::FHeldReply HeldReply(RequestId);');
    expect(held).toBeGreaterThan(-1);
    expect(send).toContain('const FMcpCapabilityPrincipal* const HeldCaller = HeldReply.Caller();');
    expect(held).toBeLessThan(send.indexOf('McpPrequeueGate::ForgetRequestPrincipal(RequestId);\n\n'));
    const scope = code('Core/Security/McpReplyScope.cpp');
    expect(scope).toMatch(/FindRequestPrincipal\(RequestId, Caller\) && Caller\.IsPathRestricted\(\)/u);
  });

  it('builds a held reply as its caller from the hold to the send, on every way it ends', () => {
    // At the function's own level: in force until the reply has gone, whichever route sends it.
    const held = send.indexOf('\n    const McpReplyScope::FHeldReply HeldReply(RequestId);');
    expect(held).toBeGreaterThan(send.indexOf('McpUndoLedger::Hold(RequestId,'));
    for (const step of [
      'McpWriteBarrier::Rollback(RequestId,',
      'McpWriteContracts::SettleReply(RequestId,',
      'McpHandlerUtils::GetPlayOrEditorWorld()',
      'McpBuildEnrichedResponseResult(',
      'McpChangeJournal::AddUserChangeWarning(RequestId, EffectiveResult)',
      'McpContracts::AddExpectations(RequestId, EffectiveResult)',
      'NativeTransport->CompletePendingRequest(',
      'ConnectionManager->SendAutomationResponse(',
    ]) {
      expect(send.indexOf(step), step).toBeGreaterThan(held);
    }
    const scope = code('Core/Security/McpReplyScope.cpp');
    const made = sliceBetween(scope, 'FHeldReply::FHeldReply(', '\n}\n');
    expect(made).toMatch(/Held\(HeldCaller\(InRequestId\)\)[\s\S]*if \(Held\)\s*\{\s*AsCaller\.Emplace\(&Held\.GetValue\(\)\);/u);
    expect(sliceBetween(scope, 'FHeldReply::~FHeldReply()', '\n}\n')).toMatch(/if \(Held\)\s*\{\s*Forget\(RequestId\);/u);
    // What the request named is said back by every confinement of its reply, not only the first.
    expect(sliceBetween(scope, 'bool Confine(', '\n}\n')).not.toMatch(/GNamed\.Remove/u);
  });

  it("names a world only when the caller is given it, and that world's pause only then", () => {
    expect(send).not.toMatch(/GetPIEWorldContext\(|GEditor->PlayWorld|GetEditorWorldContext\(/u);
    expect(send).toContain('UWorld* const ContextWorld = McpHandlerUtils::GetPlayOrEditorWorld();');
    expect(send).toMatch(/if \(ContextWorld && ContextWorld->IsPlayInEditor\(\) && ContextWorld->IsPaused\(\)\)/u);
  });

  it("confines the native receipt last, after the route's own additions and before anything keeps it", () => {
    const pending = code('MCP/Transport/Methods/McpNativeTransportPendingRequests.cpp');
    const complete = sliceBetween(pending, 'bool FMcpNativeTransport::CompletePendingRequest(', '\n}\n');
    const confine = complete.indexOf('McpReplyScope::Confine(*Caller, RequestId, ReportedMessage, ReportedResult)');
    expect(confine).toBeGreaterThan(-1);
    expect(complete).toMatch(/Caller = McpCapabilityPrincipal::ActiveRequestPrincipal\(\);\s*if \(Caller && Caller->IsPathRestricted\(\)\)/u);
    for (const before of ['McpActorNotFoundGuidance::Add(', 'McpAssetNotFoundGuidance::Add(', 'AddHandlerNextCall(', 'ReportedMessage = McpReceiptMessage(']) {
      expect(confine, before).toBeGreaterThan(complete.indexOf(before));
    }
    for (const after of ['McpLedgerRecord(', 'McpSettleIdempotency(Conn->IdempotencySlot, bReportedSuccess', 'McpRecipeInduce::Note(', 'FMcpJsonRpc::BuildToolResult(', 'TaskResults.NoteDone(']) {
      expect(confine, after).toBeLessThan(complete.indexOf(after));
    }
  });

  it("confines a captured step's reply before its script reads it, with what the step named", () => {
    // The caller's scope is open from the Hold early-out on, so the step is confined as the caller it ran for.
    const held = send.indexOf('const McpReplyScope::FHeldReply HeldReply(RequestId);');
    expect(held).toBeGreaterThan(send.indexOf('McpUndoLedger::Hold(RequestId,'));
    expect(held).toBeLessThan(send.indexOf('if (Capture.IsCapturing(RequestId))'));
    const capture = sliceBetween(send, 'if (Capture.IsCapturing(RequestId))', 'ClearAutomationRequestCancellation(RequestId);');
    const confine = capture.indexOf('if (HeldCaller) { McpReplyScope::Confine(*HeldCaller, RequestId, StepMessage, StepResult); }');
    expect(confine).toBeGreaterThan(-1);
    expect(confine).toBeLessThan(capture.indexOf('Capture.TryCapture(RequestId, bSuccess, StepMessage, StepResult,'));
    const dispatch = code('Core/Requests/McpProcessRequest.cpp');
    const step = sliceBetween(dispatch, 'bool UEngineWireSubsystem::RunHandlerInProcess(', '\n}\n');
    const remember = step.indexOf('if (McpReplyScope::HeldCaller(RequestId)) { McpReplyScope::Remember(RequestId, Payload); }');
    expect(remember).toBeGreaterThan(-1);
    expect(remember).toBeLessThan(step.indexOf('McpResolvedPaths::Refusal(Payload)'));
  });

  it('confines the reply after every addition and before either route sends it', () => {
    const confine = send.indexOf('McpReplyScope::Confine(*HeldCaller, RequestId, EffectiveMessage, EffectiveResult)');
    expect(confine).toBeGreaterThan(send.indexOf('McpBuildEnrichedResponseResult('));
    expect(confine).toBeGreaterThan(send.indexOf('McpContracts::AddExpectations('));
    expect(confine).toBeGreaterThan(send.indexOf('SanitizeEngineErrorForResponse(EffectiveMessage)'));
    expect(confine).toBeLessThan(send.indexOf('NativeTransport->CompletePendingRequest('));
    expect(confine).toBeLessThan(send.indexOf('ConnectionManager->SendAutomationResponse('));
  });

  it('reads a restricted reply that arrives off the game thread on the game thread', () => {
    const hop = send.indexOf('McpReplyScope::MovedToGameThread(RequestId,');
    expect(hop).toBeGreaterThan(-1);
    expect(hop).toBeLessThan(send.indexOf('FMcpResponseCaptureRegistry::Get()'));
    const scope = code('Core/Security/McpReplyScope.cpp');
    expect(scope).toMatch(/if \(IsInGameThread\(\) \|\| !HeldCaller\(RequestId\)\)\s*\{\s*return false;\s*\}\s*AsyncTask\(ENamedThreads::GameThread/u);
  });

  it('remembers what the request named once its caller is known, before any refusal or handler', () => {
    const dispatch = code('Core/Requests/McpProcessRequest.cpp');
    const remember = dispatch.indexOf('McpReplyScope::Remember(RequestId, Payload)');
    expect(remember).toBeGreaterThan(dispatch.indexOf('CallerScope('));
    expect(remember).toBeLessThan(dispatch.indexOf('McpResolvedPaths::Refusal(Payload)'));
    expect(remember).toBeLessThan(dispatch.indexOf('AutomationHandlers.Find(Action)'));
  });

  it('judges values by what they are: every rooted path, its package and the map it answers to', () => {
    const judge = code('Core/Security/McpReplyJudge.cpp');
    expect(code('Core/Security/McpReplyWords.cpp')).toContain('McpContentReference::RootedPathSpans(In)');
    expect(judge).toContain('UWorld::RemovePIEPrefix(Package)');
    expect(judge).toContain('McpCapabilityPrincipal::ActiveRequestPermitsPath(Owner)');
    expect(judge).toMatch(/const bool bOutside = Identity == EIdentity::Outside \|\| \(Identity == EIdentity::None && \(Entry\.Reach & ReachOutside\)\);\s*if \(bOutside[^{]*\{\s*\+\+Out\.Omitted;/u);
    const scope = code('Core/Security/McpReplyScope.cpp');
    expect(scope).toContain('const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal)');
  });
});

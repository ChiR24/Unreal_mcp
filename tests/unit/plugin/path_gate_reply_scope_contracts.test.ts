/**
 * Source contracts for reply confinement: what a path-restricted caller is told stays inside its paths, whatever the
 * handler or the reply funnel's enrichment put in it.
 *
 * EngineWire.PathGate.ReplyScope proves the judgment; these fail if a piece stops being wired: the caller kept past the
 * point the funnel forgets it, the reply confined after every addition and before either route sends it, a reply that
 * arrives off the game thread moved onto it first, and what the request named remembered in the dispatch.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '');

describe('a path-restricted caller is told only what lies inside its paths', () => {
  const funnel = code('Core/Subsystem/EngineWireSubsystemResponses.cpp');
  const send = sliceBetween(funnel, 'void UEngineWireSubsystem::SendAutomationResponse(', '\n}\n');

  it('keeps the caller from the gate past the point the funnel forgets it', () => {
    expect(send).not.toBe('');
    const held = send.indexOf('HeldCaller = McpReplyScope::HeldCaller(RequestId)');
    expect(held).toBeGreaterThan(-1);
    expect(held).toBeLessThan(send.indexOf('McpPrequeueGate::ForgetRequestPrincipal(RequestId);\n\n'));
    const scope = code('Core/Security/McpReplyScope.cpp');
    expect(scope).toMatch(/FindRequestPrincipal\(RequestId, Caller\) && Caller\.IsPathRestricted\(\)/u);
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
    expect(judge).toContain('McpContentReference::RootedPathSpans(In)');
    expect(judge).toContain('UWorld::RemovePIEPrefix(Package)');
    expect(judge).toContain('McpCapabilityPrincipal::ActiveRequestPermitsPath(Owner)');
    expect(judge).toMatch(/if \(Entry\.Reach & ReachOutside\)\s*\{\s*\+\+Out\.Omitted;/u);
    const scope = code('Core/Security/McpReplyScope.cpp');
    expect(scope).toContain('const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal)');
  });
});

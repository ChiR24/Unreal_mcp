/**
 * Source contracts for the write barrier: what a path-restricted caller's request changed is judged whole before its
 * reply goes, whatever named it.
 *
 * EngineWire.PathGate.WriteBarrier proves the barrier works; these fail if a piece stops being wired: the barrier opened
 * inside each request bracket after the caller's scope, the reply held until the handler returns, and the reply funnel
 * undoing a breach before anything is sent.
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
const BARRIER = 'McpWriteBarrier::FScope WriteBarrier(RequestId)';

describe('the write barrier judges what a restricted call changed', () => {
  it('opens in a dispatch after the caller is known and before any handler runs', () => {
    const dispatch = code('Core/Requests/McpProcessRequest.cpp');
    const barrier = dispatch.indexOf(BARRIER);
    expect(barrier).toBeGreaterThan(dispatch.indexOf('McpUndoLedger::Begin(RequestId)'));
    expect(barrier).toBeGreaterThan(dispatch.indexOf('CallerScope('));
    expect(barrier).toBeLessThan(dispatch.indexOf('McpResolvedPaths::Refusal(Payload)'));
    expect(barrier).toBeLessThan(dispatch.indexOf('AutomationHandlers.Find(Action)'));
  });

  it('opens around latent work inside its brackets, after its caller', () => {
    const latent = code('Core/Requests/McpRunOutsideTicker.cpp');
    const barrier = latent.indexOf(BARRIER);
    expect(barrier).toBeGreaterThan(latent.indexOf('CallerScope('));
    expect(barrier).toBeGreaterThan(latent.indexOf('McpUndoLedger::Begin(RequestId)'));
    expect(barrier).toBeLessThan(latent.lastIndexOf('Work();'));
  });

  it('holds every reply of a watched request until its handler returns', () => {
    const barrier = code('Core/Security/McpWriteBarrier.cpp');
    expect(barrier).toContain('McpUndoLedger::HoldUntilReturn()');
    expect(barrier).toContain('UPackage::PackageMarkedDirtyEvent.AddStatic');
    expect(barrier).toContain('McpCapabilityPrincipal::ActiveRequestPermitsPath(Path)');
    const ledger = code('Core/Requests/McpUndoLedger.cpp');
    expect(ledger).toMatch(/!Trans->IsActive\(\) && !GHoldAll/u);
  });

  it('undoes a breach in the reply funnel before a reply is sent', () => {
    const funnel = code('Core/Subsystem/EngineWireSubsystemResponses.cpp');
    const send = sliceBetween(funnel, 'void UEngineWireSubsystem::SendAutomationResponse(', '\n}\n');
    expect(send).not.toBe('');
    const rollback = send.indexOf('McpWriteBarrier::Rollback(RequestId');
    expect(rollback).toBeGreaterThan(send.indexOf('McpUndoLedger::Hold(RequestId'));
    expect(rollback).toBeLessThan(send.indexOf('ClearAutomationRequestCancellation(RequestId)'));
  });
});

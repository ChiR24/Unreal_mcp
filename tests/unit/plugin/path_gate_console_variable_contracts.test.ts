/**
 * Source contracts for console variables and a caller held to some paths: such a caller reads any variable, but sets
 * none it names, through console_command or configure_display's set_cvar (Domains/ConsoleCommand/McpConsoleRefusal.h),
 * since a variable is every caller's setting and some name the files, programs or hosts the editor then uses. The
 * display settings an action names itself (configure_display's quality, resolution and fullscreen, control_editor's
 * set_viewport_resolution) stay its own, word for word the command that action runs (McpConsoleNamedSetting.h).
 *
 * Nor does it set one through a Level Sequence, whose console variable track sets what its sections name while it plays:
 * the reference guard around both property writers and add_track ask one rule (McpPropConsoleVariables.h).
 *
 * EngineWire.PathGate.ConsoleVariables and EngineWire.PathGate.SequenceConsoleVariables prove the behaviour; these fail if
 * the refusal stops judging an assignment as the console does, the exemption reaches a command the caller wrote, or a
 * sequence's route stops asking the rule.
 */

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { productSources, sliceBetween } from './plugin-contract-fixtures.js';

const PRIVATE = 'EngineWire/Source/EngineWire/Private/';
const strip = (source: string): string =>
  source.replace(/\r\n?/gu, '\n').replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');

// Every C++ source of every plugin, comments stripped, by its path under plugins/ (tests left out).
const everySource = new Map(productSources().map((file) => [file, strip(readFileSync(join('plugins', file), 'utf8'))]));

const code = (file: string): string => everySource.get(`${PRIVATE}${file}`) ?? '';
const extras = code('Domains/Ui/McpUiSystemExtras.cpp');
// The body of configure_display's variant Sub in HandleSystemExtrasAction.
const variant = (sub: string): string => sliceBetween(extras, `if (LowerSub == TEXT("${sub}"))`, '\n  if (LowerSub ==');

describe('a caller held to some paths reads console variables but sets only the display settings an action names', () => {
  it('refuses a held caller a variable it gives a value, unless a running action named that very command', () => {
    const refusal = sliceBetween(code('Domains/ConsoleCommand/McpConsoleRefusal.h'), 'inline FString McpPathLimitedConsoleRefusal(', '\n}\n');
    const found = refusal.search(/FindConsoleVariable\s*\(/u);
    expect(found).toBeGreaterThan(-1);
    const branch = refusal.slice(found);
    const allowedAt = branch.search(/if\s*\(\s*!\s*McpConsoleAssignedVariable\s*\([^)]*\)\s*\|\|\s*FMcpConsoleNamedSetting::Names\s*\(/u);
    expect(allowedAt).toBeGreaterThan(-1);
    // Within that branch, the one way out besides that test is the refusal.
    const afterAllowed = branch.slice(allowedAt);
    expect(afterAllowed).toMatch(/return\s+FString\s*\(\s*\)\s*;\s*\}\s*return\s+FString::Printf\s*\(/u);
  });

  it('judges an assignment as the console does: text after the name sets the variable unless it is ? alone', () => {
    const assigned = sliceBetween(code('Domains/ConsoleCommand/McpConsoleReadOnly.h'), 'inline IConsoleVariable* McpConsoleAssignedVariable(', '\n}\n');
    expect(assigned).toMatch(/Value\s*==\s*TEXT\s*\(\s*"\?"\s*\)/u);
    expect(assigned).not.toMatch(/StartsWith\s*\(/u);
    // The quotes and the leading = an ini line has are dropped first, as the console drops them.
    expect(assigned.search(/TEXT\s*\(\s*'"'\s*\)/u)).toBeLessThan(assigned.search(/Value\s*==\s*TEXT\s*\(\s*"\?"\s*\)/u));
    expect(assigned).toMatch(/TEXT\s*\(\s*'='\s*\)/u);
    const readOnly = sliceBetween(code('Domains/ConsoleCommand/McpConsoleReadOnly.h'), 'inline FString McpReadOnlyCvarRefusal(', '\n}\n');
    expect(readOnly).toMatch(/McpConsoleAssignedVariable\s*\(/u);
  });

  it("names only the command an action composes itself, never the caller's set_cvar or console_command", () => {
    const named = sliceBetween(extras, 'bool RunNamedSetting(', '\n}\n');
    expect(named).toMatch(/FMcpConsoleNamedSetting\s+\w+\s*\(\s*Command\s*\)\s*;\s*return\s+RunConsole\s*\(\s*Bridge\s*,\s*RequestId\s*,\s*Command\s*,/u);
    expect(variant('set_cvar')).toMatch(/RunConsole\s*\(/u);
    expect(variant('set_cvar')).not.toMatch(/RunNamedSetting\s*\(|FMcpConsoleNamedSetting/u);
    for (const sub of ['set_quality', 'set_resolution', 'set_fullscreen']) {
      expect(variant(sub), sub).toMatch(/RunNamedSetting\s*\(/u);
      expect(variant(sub), sub).not.toMatch(/\bRunConsole\s*\(/u);
    }
    const viewport = sliceBetween(code('Domains/ControlEditor/McpEditorHandlers.cpp'), 'if (LowerSub == TEXT("set_viewport_resolution"))', '\n  }\n');
    const command = /SetStringField\s*\(\s*TEXT\s*\(\s*"command"\s*\)\s*,\s*(\w+)\s*\)/u.exec(viewport)?.[1];
    expect(command).toBeDefined();
    const scopeAt = viewport.search(new RegExp(String.raw`FMcpConsoleNamedSetting\s+\w+\s*\(\s*${command}\s*\)`, 'u'));
    expect(scopeAt).toBeGreaterThan(-1);
    expect(scopeAt).toBeLessThan(viewport.search(/HandleConsoleCommandAction\s*\(/u));
    // Nowhere else is a command named.
    const namers = [...everySource]
      .filter(([file, source]) => !file.endsWith('McpConsoleNamedSetting.h') && /FMcpConsoleNamedSetting\s+\w+\s*\(/u.test(source))
      .map(([file]) => file)
      .sort();
    expect(namers).toEqual([`${PRIVATE}Domains/ControlEditor/McpEditorHandlers.cpp`, `${PRIVATE}Domains/Ui/McpUiSystemExtras.cpp`]);
  });

  it('adds it no console variable track, and puts back a write that gives a section of one its variables', () => {
    const add = sliceBetween(code('Domains/Sequence/McpSeqTrackCreation.cpp'), 'bool HandleAddTrack(', '\n}\n');
    const refusedAt = add.search(/if\s*\(\s*McpPropConsoleVariables::IsTrackType\s*\(\s*TrackClass\s*\)\s*&&\s*McpCapabilityPrincipal::ActiveRequestIsPathRestricted\s*\(\s*\)\s*\)/u);
    expect(refusedAt).toBeGreaterThan(-1);
    expect(refusedAt).toBeLessThan(add.search(/->\s*AddTrack\s*\(/u));
    expect(sliceBetween(add.slice(refusedAt), '{', '\n  }\n')).toMatch(/McpAuthorizationCodes::PathNotPermitted\s*\)\s*;\s*return true;/u);
    // Asked of the property before what it references, and of each object the write added.
    const guard = code('Foundation/BridgeHelpers/Properties/McpPropRefGuard.h');
    const held = sliceBetween(guard, 'bool Held(', '\n\t}\n');
    const setsAt = held.search(/if\s*\(\s*McpPropConsoleVariables::Sets\s*\(\s*Property\s*\)\s*\)\s*\{\s*return\s+RefuseConsoleVariables\s*\(/u);
    expect(setsAt).toBeGreaterThan(-1);
    expect(setsAt).toBeLessThan(held.search(/\bCollect\s*\(/u));
    const holdsAt = held.search(/if\s*\(\s*McpPropConsoleVariables::Holds\s*\(\s*Object\s*\)\s*\)\s*\{\s*return\s+RefuseConsoleVariables\s*\(/u);
    expect(holdsAt).toBeGreaterThan(held.search(/Had->Slots\s*>=/u));
    expect(sliceBetween(guard, 'bool RefuseConsoleVariables(', '\n\t}\n')).toMatch(/PutBack\s*\(\s*\)\s*;[\s\S]*return false;/u);
    // A Blueprint cannot name them for it either.
    expect(code('Core/Security/McpCodeRunningCalls.cpp')).toMatch(/TEXT\s*\(\s*"MovieSceneCVarSection"\s*\)\s*,\s*TEXT\s*\(\s*"SetFromString"\s*\)/u);
  });
});

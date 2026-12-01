// An opt-in integration's capabilities name its switch (availability.switches). While the switch is off they are not in
// the catalog: search, describe's listings, completions and the catalog resource leave them out, and execute refuses
// them SWITCHED_OFF (EngineWire.Gateway.SwitchGate runs that in the editor). Epic's Unreal MCP is the first such
// integration, off unless the user turns on Use Epic's Unreal MCP or starts the editor with ENGINEWIRE_EPIC_MCP=1.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';

import { describe, expect, it } from 'vitest';

import { sourceShape } from '../../../src/tools/catalog/capabilities/record-fields.js';
import { capabilityIndex } from '../support/capability-index.js';

const PRIVATE = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private');
const read = (...segments: readonly string[]): string => readFileSync(join(PRIVATE, ...segments), 'utf8');

describe('availability.switches', () => {
  it('puts every action that lists or runs an Epic toolset behind EpicMcp, and leaves the status report out', () => {
    const index = capabilityIndex();
    const switches = (id: string): readonly string[] | undefined => index.byId.get(id)?.availability.switches;
    expect(switches('control_editor.list_editor_toolsets')).toEqual(['EpicMcp']);
    expect(switches('control_editor.call_editor_tool')).toEqual(['EpicMcp']);
    expect(switches('control_editor.call_editor_tool_destructive')).toEqual(['EpicMcp']);
    expect(switches('control_editor.epic_mcp_status')).toBeUndefined();
    const toolsetRecords = index.records.filter((record) => record.availability.requiredPlugins.includes('ToolsetRegistry'));
    expect(toolsetRecords.filter((record) => !(record.availability.switches ?? []).includes('EpicMcp'))).toEqual([]);
  });

  it('names only switches the plugin knows', () => {
    const table = read('MCP', 'Gateway', 'Availability', 'McpCapabilitySwitches.cpp');
    const known = new Set([...table.matchAll(/\{TEXT\("([A-Za-z0-9]+)"\), &/gu)].map((match) => match[1]));
    expect(known.has('EpicMcp')).toBe(true);
    const named = capabilityIndex().records.flatMap((record) => record.availability.switches ?? []);
    expect(named.filter((name) => !known.has(name))).toEqual([]);
  });

  it('takes switch names, not an empty list', () => {
    const withSwitches = (switches: unknown): boolean =>
      sourceShape.availability.safeParse({ requiredPlugins: [], editorStates: ['edit'], switches }).success;
    expect(withSwitches(['EpicMcp'])).toBe(true);
    expect(withSwitches([])).toBe(false);
    expect(withSwitches(['epic mcp'])).toBe(false);
  });

  it('is judged by every surface that lists, describes or runs a capability', () => {
    const catalog = read('MCP', 'Gateway', 'McpNativeGatewayCatalog.cpp');
    expect(catalog).toContain('OutCode = TEXT("SWITCHED_OFF");');
    expect(catalog).toContain('Reasons.Add(TEXT("switched_off"));');
    expect(catalog).toContain('if (!McpSwitchedOff(Record).IsEmpty()) return false;');
    expect(read('MCP', 'Gateway', 'McpNativeGatewaySearch.cpp')).toContain('!McpIsListed(Record)');
    expect(read('MCP', 'Gateway', 'McpNativeGatewayDescribeOverview.cpp')).toContain('McpIsListed(Record)');
    expect(read('MCP', 'Gateway', 'Describe', 'McpNativeGatewayDescribeIntent.cpp')).toContain('McpIsListed(Record)');
    expect(read('MCP', 'Primitives', 'McpCompletions.cpp')).toContain('McpIsListed(Record)');
    expect(read('MCP', 'Resources', 'McpResourceReadContent.cpp')).toContain('McpIsListed(Record)');
  });

  it('keeps Epic MCP off by default in both directions', () => {
    const settings = readFileSync(join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Public', 'EngineWireSettings.h'), 'utf8');
    expect(settings).toMatch(/DisplayName = "Use Epic's Unreal MCP"\)\)\s*bool bEnableEpicMcp = false;/u);
    const adapter = readFileSync(join('plugins', 'EngineWireEpicMcp', 'Source', 'EngineWireEpicMcp', 'Private', 'EngineWireEpicMcpModule.cpp'), 'utf8');
    expect(adapter).toContain('const bool bWanted = bOn && Registry');
    const handlers = read('Domains', 'ControlEditor', 'Toolsets', 'McpEditorToolsets.cpp') + read('Domains', 'ControlEditor', 'Toolsets', 'McpEditorToolsetsCall.cpp');
    expect(handlers.match(/if \(RefuseWhileOff\(Self, RequestId, Socket\)\)/gu)?.length).toBe(2);
  });
});

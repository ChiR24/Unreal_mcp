// The first search after an editor start took 2 to 5 s, later ones half a second: it built the word index and the typo
// vocabulary while the caller waited, though the encoder beside them was already prepared in the background. The
// server's start now runs one search on that thread, and the module's shutdown waits for it as it does for the encoder.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const read = (file: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/MCP/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('the search a server prepares at its start', () => {
  it('is run once in the background when the server has started', () => {
    const start = read('Transport/McpNativeTransportLifecycle.cpp');
    expect(start.indexOf('McpWarmSearch();')).toBeGreaterThan(start.indexOf('Native MCP server started on'));
    const gateway = read('Gateway/McpNativeGatewaySearch.cpp');
    const warm = gateway.slice(gateway.indexOf('void McpWarmSearch()'));
    expect(warm).toMatch(/McpDenseSearch::Warm\(FMcpCapabilityStore::Get\(\), \[\]\(\)\s*\{[\s\S]*?McpGatewaySearchCapabilities\(First, FMcpCapabilityStore::Get\(\)/u);
  });

  it('runs on the encoder\'s own job, which the shutdown waits for, and not once that has begun', () => {
    const dense = read('Gateway/Search/Dense/McpDenseSearch.cpp');
    expect(dense).toMatch(/Build\(MoveTemp\(Docs\)\);\s*if \(Then && !State\(\)\.bStop\) Then\(\);/u);
    expect(dense.slice(dense.indexOf('void Shutdown()'))).toMatch(/S\.bStop = true;[\s\S]*?if \(Job\.IsValid\(\)\) Job\.Wait\(\);/u);
  });
});

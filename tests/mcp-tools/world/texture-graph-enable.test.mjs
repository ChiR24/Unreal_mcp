#!/usr/bin/env node
// Texture Graph: TextureGraph and its EngineWire bridge turned on through enable_plugin, before the texture
// graph suite runs (the bridge builds once the project lists it).
// (tests/mcp-tools/world/texture-graph-enable.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const testCases = [
  { scenario: 'enable TextureGraph and its bridge', toolName: 'system_control', arguments: { action: 'enable_plugin', pluginName: 'TextureGraph' }, expected: 'success', timeoutMs: 60000 },
];

await runToolTests('texture-graph-enable', testCases);

#!/usr/bin/env node
// MetaHuman rig performance: RigLogic and its EngineWire bridge, and MetaHuman Animator, turned on through enable_plugin, before the
// metahuman-rig suite runs (the bridge builds once the project lists it).
// (tests/mcp-tools/gameplay/metahuman-rig-enable.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const testCases = [
  { scenario: 'enable RigLogic and its bridge', toolName: 'system_control', arguments: { action: 'enable_plugin', pluginName: 'RigLogic' }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.bridgesLeftOff', exists: false, label: 'the bridge is not left off: the plugins it needs are installed' },
  ] },
  { scenario: 'enable MetaHuman Animator (performances from audio)', toolName: 'system_control', arguments: { action: 'enable_plugin', pluginName: 'MetaHuman' }, expected: 'success', timeoutMs: 60000 },
];

await runToolTests('metahuman-rig-enable', testCases);

#!/usr/bin/env node
// PBR texture graph compilation: a node DAG, given out of order with a duplicate subexpression and a dead
// branch, compiled into a Texture Graph (Kahn order, reverse-reachability pruning, hash-consing) and proved against
// what the engine holds; a cycle named as its loop; pin types refused by the engine's own rules.
// Needs TextureGraph on (texture-graph-enable.test.mjs).
// (tests/mcp-tools/world/texture-graph.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/TexGraph_${ts}`;
const R = 'structuredContent.result';

// Rock: a noise height levelled into Height, its normal, a tinted base colour and an inverted roughness. noise2 equals
// noise (merged), and lv2 then equals lv (merged once its input is); blur feeds nothing (dead).
const ROCK = [
  { id: 'base', type: 'Output', name: 'BaseColor', inputs: { Source: 'tinted' }, settings: { width: 512, height: 512, srgb: true } },
  { id: 'tinted', type: 'Blend', params: { BlendMode: 'Multiply', Opacity: 0.8 }, inputs: { Background: 'lv', Foreground: 'tint' } },
  { id: 'tint', type: 'Color', params: { Color: { r: 0.45, g: 0.38, b: 0.3, a: 1 } } },
  { id: 'noise', type: 'Noise', params: { Frequency: 8, Octaves: 5, Seed: 12 } },
  { id: 'noise2', type: 'Noise', params: { Frequency: 8, Octaves: 5, Seed: 12 } },
  { id: 'lv', type: 'Levels', params: { LowValue: 0.2, HighValue: 0.9 }, inputs: { Input: 'noise' } },
  { id: 'lv2', type: 'Levels', params: { LowValue: 0.2, HighValue: 0.9 }, inputs: { Input: 'noise2' } },
  { id: 'height', type: 'Output', name: 'Height', inputs: { Source: 'lv2' }, settings: { width: 512, height: 512, srgb: false } },
  { id: 'nrm', type: 'NormalFromHeightMap', params: { Strength: 2 }, inputs: { Input: 'lv' } },
  { id: 'normal', type: 'Output', name: 'Normal', inputs: { Source: 'nrm' }, settings: { width: 512, height: 512 } },
  { id: 'rough', type: 'Invert', inputs: { Input: 'lv' } },
  { id: 'roughness', type: 'Output', name: 'Roughness', inputs: { Source: 'rough' } },
  { id: 'blur', type: 'Blur', inputs: { Input: 'noise' } },
];

const testCases = [
  { scenario: 'unit: order, cycles, pruning and merging', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.Character.TextureGraph', maxTests: 5, timeoutSeconds: 60 }, expected: 'success', timeoutMs: 100000, assertions: [{ path: `${R}.allPassed`, equals: true, label: 'every check passed' }] },

  { scenario: 'COMPILE: a PBR rock graph, out of order, with a duplicate and a dead branch', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', nodes: ROCK, outputPath: `${DIR}/TG_Rock` }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.rules.nodes.failed`, equals: 0, label: 'one engine node per compiled node' },
    { path: `${R}.rules.edges.failed`, equals: 0, label: 'exactly the compiled edges' },
    { path: `${R}.rules.order.failed`, equals: 0, label: 'the engine evaluates sources first' },
    { path: `${R}.rules.outputs.failed`, equals: 0, label: 'the four outputs are the graph\'s output parameters' },
    { path: `${R}.rules.params.failed`, equals: 0, label: 'every literal reads back' },
    { path: `${R}.nodesBuilt`, equals: 10, label: 'noise2 and lv2 merged, blur dropped' },
    { path: `${R}.merged.noise2`, equals: 'noise', label: 'noise2 is noise' },
    { path: `${R}.merged.lv2`, equals: 'lv', label: 'lv2 is lv once its input is' },
    { path: `${R}.dead`, includes: 'blur', label: 'blur feeds no output' },
    { path: `${R}.waveCount`, equals: 4, label: 'noise, levels, filters, outputs' },
  ] },

  { scenario: 'COMPILE again: the graph at the path is replaced', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', nodes: ROCK.slice(0, 6), outputPath: `${DIR}/TG_Rock`, exportFolder: `${DIR}/Textures` }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.exportFolder`, equals: `${DIR}/Textures`, label: 'outputs export to the folder given' },
    { path: `${R}.replaced`, equals: true, label: 'replaced in place' },
    { path: `${R}.nodesBuilt`, equals: 5, label: 'only the new graph\'s nodes' },
  ] },

  { scenario: 'export without a rendering device is refused before anything is written', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', nodes: ROCK, outputPath: `${DIR}/TG_Export`, export: true }, expected: 'error|EXPORT_UNAVAILABLE' },
  { scenario: 'a cycle is named', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', outputPath: `${DIR}/TG_Cycle`, nodes: [
    { id: 'n', type: 'Noise' }, { id: 'a', type: 'Blend', inputs: { Background: 'n', Foreground: 'c' } }, { id: 'b', type: 'Levels', inputs: { Input: 'a' } }, { id: 'c', type: 'Invert', inputs: { Input: 'b' } }, { id: 'o', type: 'Output', inputs: { Source: 'c' } }] }, expected: 'error|GRAPH_CYCLE' },
  { scenario: 'unknown node type', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', outputPath: `${DIR}/TG_Bad`, nodes: [{ id: 'n', type: 'Nosie' }, { id: 'o', type: 'Output', inputs: { Source: 'n' } }] }, expected: 'error|UNKNOWN_TYPE' },
  { scenario: 'unknown pin', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', outputPath: `${DIR}/TG_Bad`, nodes: [{ id: 'n', type: 'Noise', params: { Wobble: 3 } }, { id: 'o', type: 'Output', inputs: { Source: 'n' } }] }, expected: 'error|UNKNOWN_PIN' },
  { scenario: 'enum value not in the enum', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', outputPath: `${DIR}/TG_Bad`, nodes: [{ id: 'n', type: 'Noise' }, { id: 'm', type: 'Blend', params: { BlendMode: 'Sparkle' }, inputs: { Background: 'n' } }, { id: 'o', type: 'Output', inputs: { Source: 'm' } }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'output size not a power of two', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', outputPath: `${DIR}/TG_Bad`, nodes: [{ id: 'n', type: 'Noise' }, { id: 'o', type: 'Output', inputs: { Source: 'n' }, settings: { width: 300 } }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'unknown source node', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', nodes: [{ id: 'o', type: 'Output', inputs: { Source: 'ghost' } }] }, expected: 'error|UNKNOWN_NODE' },
  { scenario: 'no output', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', nodes: [{ id: 'n', type: 'Noise' }] }, expected: 'error|NO_OUTPUT' },
  { scenario: 'path outside /Game', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', outputPath: '/Engine/TG_X', nodes: [{ id: 'n', type: 'Noise' }, { id: 'o', type: 'Output', inputs: { Source: 'n' } }] }, expected: 'error|INVALID_PATH' },
  { scenario: 'cleanup', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success' },
];

await runToolTests('texture-graph', testCases);

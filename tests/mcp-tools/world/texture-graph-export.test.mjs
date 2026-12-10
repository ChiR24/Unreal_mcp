#!/usr/bin/env node
// PBR texture graph export: a compiled graph rendered by the Texture Graph engine and its outputs saved as
// textures, read back with their size and mean colour. Needs an editor with a rendering device (not -nullrhi) and
// TextureGraph on (texture-graph-enable.test.mjs).
// (tests/mcp-tools/world/texture-graph-export.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/TexGraphExport_${ts}`;
const R = 'structuredContent.result';

// A colour blended over itself into a texture (its mean known exactly), stored as half floats, and a noise levelled
// into a height, both 64 x 64.
const NODES = [
  { id: 'tint', type: 'Color', params: { Color: { r: 0.5, g: 0.25, b: 0.125, a: 1 } } },
  { id: 'flat', type: 'Blend', inputs: { Background: 'tint', Foreground: 'tint' } },
  { id: 'base', type: 'Output', name: 'BaseColor', inputs: { Source: 'flat' }, settings: { width: 64, height: 64, srgb: false, format: 'RGBA16F' } },
  { id: 'noise', type: 'Noise', params: { Frequency: 4, Seed: 3 } },
  { id: 'lv', type: 'Levels', params: { LowValue: 0.1, HighValue: 0.9 }, inputs: { Input: 'noise' } },
  { id: 'height', type: 'Output', name: 'Height', inputs: { Source: 'lv' }, settings: { width: 64, height: 64, srgb: false } },
];

const testCases = [
  { scenario: 'EXPORT: a two-output graph rendered and saved as textures', toolName: 'manage_geometry', arguments: { action: 'compile_texture_graph', nodes: NODES, outputPath: `${DIR}/TG_Flat`, export: true }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.rules.exports.failed`, equals: 0, label: 'both outputs saved' },
    { path: `${R}.exports.0.width`, equals: 64, label: 'at the size asked for' },
    { path: `${R}.exports.0.asSet`, equals: true, label: 'at the size, colour space and format set' },
    { path: `${R}.exports.0.format`, equals: 'TSF_RGBA16F', label: 'stored as half floats' },
    { path: `${R}.exports.1.asSet`, equals: true, label: 'the height as set too' },
    { path: `${R}.exports.0.mean.r`, approximately: 0.5, tolerance: 0.01, label: 'the flat colour renders as given (red)' },
    { path: `${R}.exports.0.mean.g`, approximately: 0.25, tolerance: 0.01, label: 'green' },
    { path: `${R}.exports.0.mean.b`, approximately: 0.125, tolerance: 0.01, label: 'blue' },
  ] },
  { scenario: 'cleanup', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success' },
];

await runToolTests('texture-graph-export', testCases);

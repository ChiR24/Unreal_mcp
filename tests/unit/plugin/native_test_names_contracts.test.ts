// Unreal takes an automation test whose name is the start of another's (EngineWire.A.B beside EngineWire.A.B.C) for the
// folder the other one stands in: it never runs, and no report says so. Seventeen native tests had gone silent that way.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';

import { describe, expect, it } from 'vitest';
import { pluginSources } from './plugin-contract-fixtures.js';

const names = pluginSources().flatMap((file) =>
  [...readFileSync(join('plugins', file), 'utf8').matchAll(/IMPLEMENT_\w*AUTOMATION_TEST\w*\([^"]*?"(EngineWire[^"]+)"/gu)].map((match) => match[1] ?? ''));

describe('every native test can run', () => {
  it('finds the tests', () => {
    expect(names.length).toBeGreaterThan(800);
  });

  it('has a name that is no other test\'s folder', () => {
    expect(names.filter((name) => names.some((other) => other.startsWith(`${name}.`)))).toEqual([]);
  });
});

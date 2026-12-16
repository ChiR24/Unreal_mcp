import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';

import { describe, expect, it } from 'vitest';
import { z } from 'zod';

import {
  bridgeBuildPlan,
  bridgePlugins,
  buildManifest,
  serializeManifest,
} from '../../scripts/package-plugin.mjs';

const pluginDescriptorSchema = z.object({ VersionName: z.string() });
// package.json is the canonical version source (see
// tests/unit/version-consistency.test.ts); comparing against a literal
// here just meant every release bump broke this test.
const CANONICAL_VERSION = JSON.parse(
  readFileSync(resolve(process.cwd(), 'package.json'), 'utf8'),
).version as string;

describe('plugin package manifest', () => {
  it('builds a stable sorted manifest with the descriptor version', () => {
    // Given
    const pluginDescriptor = pluginDescriptorSchema.parse(
      JSON.parse(
        readFileSync(
          resolve(process.cwd(), 'plugins/EngineWire/EngineWire.uplugin'),
          'utf8',
        ),
      ),
    );

    // When
    const manifest = buildManifest({
      archives: [
        {
          filename: 'EngineWire-v0.5.30-UE5.7-Linux.zip',
          sha256: 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad',
        },
      ],
      engineTarget: 'UE5.7-Linux',
      generatedAt: '2026-07-14T12:34:56.000Z',
      pluginName: 'EngineWire',
      ueRoot: '/opt/UnrealEngine/UE_5.7',
      version: pluginDescriptor.VersionName,
    });

    // Then
    expect(pluginDescriptor.VersionName).toBe(CANONICAL_VERSION);
    expect(Object.keys(manifest)).toEqual([...Object.keys(manifest)].sort());
    expect(Object.keys(manifest.archives[0] ?? {})).toEqual(['filename', 'sha256']);
    expect(manifest.archives).toEqual([
      {
        filename: 'EngineWire-v0.5.30-UE5.7-Linux.zip',
        sha256: 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad',
      },
    ]);
    expect(manifest.version).toBe(CANONICAL_VERSION);
    expect(manifest.generatedAt).toMatch(/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z$/);
    expect(serializeManifest(manifest)).toBe(`${JSON.stringify(manifest, null, 2)}\n`);
  });
});

describe('bridge plugin build order', () => {
  const pluginsDir = resolve(process.cwd(), 'plugins');

  it('builds every bridge once, after the bridges its descriptor requires', () => {
    const bridges = bridgePlugins(pluginsDir);
    const plan = bridgeBuildPlan(pluginsDir);
    expect(plan.map((step) => step.name).sort()).toEqual([...bridges].sort());
    const position = new Map(plan.map((step, index) => [step.name, index]));
    for (const step of plan) {
      const descriptor = JSON.parse(readFileSync(join(pluginsDir, step.name, `${step.name}.uplugin`), 'utf8')) as { Plugins?: { Name: string }[] };
      const required = (descriptor.Plugins ?? []).map((dependency) => dependency.Name).filter((name) => name !== step.name && bridges.includes(name));
      // What it requires is handed to its build, and was built before it.
      for (const name of required) {
        expect(step.needs, `${step.name} is handed ${name}`).toContain(name);
        expect(position.get(name), `${name} is built before ${step.name}`).toBeLessThan(position.get(step.name) ?? -1);
      }
      for (const name of step.needs) expect(bridges).toContain(name);
    }
  });

  it('hands the USD stage bridge the USD bridge it requires', () => {
    const plan = bridgeBuildPlan(pluginsDir);
    const stage = plan.find((step) => step.name === 'EngineWireUSDStage');
    expect(stage?.needs).toEqual(['EngineWireUSD']);
  });

  it('orders a chain, hands on what a required bridge requires, and refuses a circle', () => {
    const root = mkdtempSync(join(tmpdir(), 'bridge-plan-'));
    const write = (name: string, requires: string[]): void => {
      mkdirSync(join(root, name), { recursive: true });
      writeFileSync(join(root, name, `${name}.uplugin`), JSON.stringify({ Plugins: ['EngineWire', ...requires].map((Name) => ({ Name, Enabled: true })) }));
    };
    try {
      write('EngineWireA', ['EngineWireB']);
      write('EngineWireB', ['EngineWireC']);
      write('EngineWireC', []);
      write('EngineWireD', []);
      expect(bridgeBuildPlan(root)).toEqual([
        { name: 'EngineWireC', needs: [] },
        { name: 'EngineWireD', needs: [] },
        { name: 'EngineWireB', needs: ['EngineWireC'] },
        { name: 'EngineWireA', needs: ['EngineWireC', 'EngineWireB'] },
      ]);
      write('EngineWireC', ['EngineWireA']);
      expect(() => bridgeBuildPlan(root)).toThrow(/circle: EngineWireA, EngineWireB, EngineWireC/u);
    } finally {
      rmSync(root, { recursive: true, force: true });
    }
  });
});

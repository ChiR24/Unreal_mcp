import { spawnSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';

import { describe, expect, it } from 'vitest';
import { z } from 'zod';

import {
  bridgeBuildPlan,
  bridgePlugins,
  buildManifest,
  finishBridge,
  macArchitecture,
  macBridgeDescriptor,
  macBridgePlan,
  macRpathPlan,
  macRpaths,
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

describe('Mac plugin packaging', () => {
  const plugins = resolve('plugins');
  const path = '@loader_path/../../../../../Users/Shared/Epic Games/UE_5.8/Engine/Plugins/Light Cards/Binaries/Mac';
  const cmd = '@executable_path/../../Plugins/Light Cards/Binaries/Mac';
  const app = '@executable_path/../../../../../Plugins/Light Cards/Binaries/Mac';
  const rpath = (value: string) => `Load command 2\n          cmd LC_RPATH\n      cmdsize 128\n         path ${value} (offset 12)\n`;
  const slice = (arch: string, paths: string[]) => `/Engine Wire/lib.dylib (architecture ${arch}):\n    cmd LC_UUID\n${paths.map(rpath).join('')}`;

  it('selects the core architectures exactly, regardless of host or slice order', () => {
    expect(macArchitecture('arm64\n')).toBe('arm64');
    expect(macArchitecture('x86_64')).toBe('x64');
    const both = macArchitecture('x86_64  arm64\n');
    expect(both).toBe('arm64+x64');
    expect(macArchitecture('arm64 x86_64', both)).toBe(both);
    for (const value of ['', 'arm64e', 'x86_64h arm64', 'arm64 arm64']) expect(() => macArchitecture(value)).toThrow(/unsupported/);
    expect(() => macArchitecture('arm64', both)).toThrow(/mismatch/);
    expect(() => macArchitecture('x86_64 arm64', 'x64')).toThrow(/mismatch/);
    expect(() => macArchitecture('x86_64', 'arm64')).toThrow(/mismatch/);
  });

  it('reads only full LC_RPATH values and checks all slices both before and after editing', () => {
    const other = '/Library/An SDK (offset 99)/lib';
    const thin = `lib.dylib:\n    cmd LC_LOAD_DYLIB\n   path not-an-rpath (offset 12)\n${rpath(path)}${rpath(other)}`;
    expect(macRpaths(thin, 'x64')).toEqual([path, other]);
    expect(macRpaths('lib.dylib:\n    cmd LC_UUID\n', 'arm64')).toEqual([]);
    const all = (paths: string[]) => slice('arm64', paths) + slice('x86_64', paths);
    const { targets } = macRpathPlan(macRpaths(all([path, other]), 'arm64+x64'));
    const done = [cmd, other, app];
    expect(macRpaths(all(done), 'arm64+x64', targets)).toEqual(done);
    for (const output of [thin, slice('arm64', done), slice('arm64', done) + slice('arm64', done),
      slice('arm64', done) + slice('x86_64', []), slice('arm64', done) + slice('x86_64', [path]),
      all([cmd, app]), all([cmd, cmd, app]), all([cmd, other, app, app]), all([path, other, app])]) {
      expect(() => macRpaths(output, 'arm64+x64', targets)).toThrow();
    }
    expect(() => macRpaths(slice('arm64', [path]) + slice('x86_64', [cmd]), 'arm64+x64')).toThrow(/differ/);
    expect(() => macRpaths('   cmd LC_RPATH\n   path incomplete', 'x64')).toThrow(/LC_RPATH/);
  });

  it('deletes duplicates before rewrites and gives the editor and commandlet one path each', () => {
    const old = '@executable_path/../../../../../../Engine/Plugins/Light Cards/Binaries/Mac';
    const sibling = '@executable_path/../../../../../../Engine/Plugins/Marketplace/EngineWireUSD/Binaries/Mac';
    const local = '@loader_path/../../../EngineWireUSD/Binaries/Mac';
    const { commands, targets } = macRpathPlan([path, path, path, old, cmd, sibling]);
    expect(commands).toEqual([
      ['-delete_rpath', path, '-delete_rpath', old, '-delete_rpath', cmd], ['-delete_rpath', path],
      ['-rpath', path, cmd, '-rpath', sibling, local], ['-add_rpath', app],
    ]);
    expect(targets).toEqual(new Set([cmd, app, local]));
    expect(macRpathPlan([...targets]).commands).toEqual([]);
  });

  it('keeps required secondary dependencies and excludes unsupported bridges and their dependants', () => {
    const root = mkdtempSync(join(tmpdir(), 'mac-plugins-'));
    const write = (name: string, descriptor: object = {}) => writeFileSync(join(root, `${name}.uplugin`), JSON.stringify(descriptor));
    try {
      for (const name of ['GameFeatures', 'RigLogic', 'DNACalib', 'MetaHumanSDK', 'DMXEngine', 'USDImporter', 'ChaosClothAsset', 'ChaosCloth']) write(name);
      write('nDisplay', { SupportedTargetPlatforms: ['Win64', 'Linux'] });
      write('TextureGraph', { HasExplicitPlatforms: true, SupportedTargetPlatforms: [] });
      writeFileSync(join(root, 'USDCore.uplugin'),
        '{"SupportedTargetPlatforms":["Mac", ],"Modules":[{"Name":"USDUtilities",},],}');
      const plan = macBridgePlan(plugins, root);
      expect([...plan.keys()].sort()).toEqual(['EngineWireCloth', 'EngineWireGameFeatures', 'EngineWireUSD', 'EngineWireUSDStage']);
      const usd = JSON.parse(readFileSync(join(plugins, 'EngineWireUSD/EngineWireUSD.uplugin'), 'utf8'));
      const load = '     cmd LC_LOAD_DYLIB\n cmdsize 64\n    name @rpath/UnrealEditor-USDUtilities.dylib (offset 24)\n';
      const modules = plan.get('EngineWireUSD');
      expect(macBridgeDescriptor(usd, modules, load).Plugins).toEqual([
        { Name: 'EngineWire', Enabled: true }, { Name: 'USDCore', Enabled: true, Optional: false },
      ]);
      expect(macBridgeDescriptor(usd, modules, load.replace('LOAD_DYLIB', 'LOAD_WEAK_DYLIB')).Plugins[1].Optional).toBe(true);
      write('DMXProtocol');
      write('MetaHumanCoreTech');
      write('GameFeatures', { Modules: [{ Name: 'GameFeatures', PlatformAllowList: ['Win64'] }] });
      write('ChaosCloth', { Modules: [{ Name: 'ChaosCloth', PlatformDenyList: ['Mac'] }] });
      write('USDCore', { SupportedTargetPlatforms: ['Linux'] });
      write('nDisplay', { SupportedTargetPlatforms: [] });
      const supported = macBridgePlan(plugins, root);
      expect([...supported.keys()]).toEqual(expect.arrayContaining(['EngineWireDMX', 'EngineWireRigLogic', 'EngineWireNDisplay']));
      expect(supported.has('EngineWireGameFeatures')).toBe(false);
      expect(supported.has('EngineWireCloth')).toBe(false);
      expect(supported.has('EngineWireUSD')).toBe(false);
      expect(supported.has('EngineWireUSDStage')).toBe(false);
    } finally {
      rmSync(root, { recursive: true, force: true });
    }
  });
});

describe('plugin upgrades', () => {
  it.each([
    ['project', 'EngineWireGroom', 'EngineWireGroom'],
    ['engine', 'Marketplace/Optional/OldCut', 'EngineWirePlanarCut'],
    ['project', 'Optional/OldHair', 'EngineWireGroom'],
  ])('refuses the retired bridge in %s/%s before cleaning either destination', (location, folder, name) => {
    const root = mkdtempSync(join(tmpdir(), 'enginewire-sync-'));
    try {
      const engine = join(root, 'engine');
      const project = join(root, 'project');
      mkdirSync(join(engine, 'EngineWire'), { recursive: true });
      mkdirSync(project);
      const copy = join(engine, 'EngineWire/EngineWire.uplugin');
      writeFileSync(copy, readFileSync('plugins/EngineWire/EngineWire.uplugin'));
      const before = join(engine, 'EngineWire/do-not-remove');
      writeFileSync(before, 'existing install');
      const args = ['scripts/sync-mcp-plugin.js', '--engine', engine, '--clean-engine', '--project', project, '--clean-project'];
      // A descriptor inside another plugin is not discoverable by Unreal.
      const hidden = join(engine, 'EngineWire/Resources/Example');
      mkdirSync(hidden, { recursive: true });
      writeFileSync(join(hidden, 'EngineWireGroom.uplugin'), '');
      expect(spawnSync(process.execPath, [...args, '--dry-run']).status).toBe(0);
      const old = join(location === 'engine' ? engine : project, folder);
      mkdirSync(old, { recursive: true });
      const descriptor = join(old, `${name}.uplugin`);
      writeFileSync(descriptor, ''); // Only presence matters; do not try to load or remove an old plugin.
      const blocked = spawnSync(process.execPath, args, { encoding: 'utf8' });
      expect(blocked.status).toBe(1);
      expect(blocked.stderr).toContain(name);
      expect(readFileSync(before, 'utf8')).toBe('existing install');
      expect(existsSync(descriptor)).toBe(true);
      expect(existsSync(join(project, 'EngineWire'))).toBe(false);
    } finally {
      rmSync(root, { recursive: true, force: true });
    }
  });
});

// The editor of a project that was built without a bridge skips the bridge's optional plugins, so a finished copy whose
// DLL was linked to one stopped that editor's start with a message box.
describe('a finished bridge', () => {
  /** A minimal 64-bit Windows image: one section with an import table naming these DLLs. */
  const image = (dlls: string[]): Buffer => {
    const file = Buffer.alloc(0x600);
    file.writeUInt32LE(0x80, 0x3c);
    file.writeUInt16LE(1, 0x80 + 6); // sections
    file.writeUInt16LE(240, 0x80 + 20); // the optional header's size
    file.writeUInt32LE(0x1000, 0x80 + 24 + 120); // the import table's address
    const section = 0x80 + 24 + 240;
    file.writeUInt32LE(0x1000, section + 12);
    file.writeUInt32LE(0x400, section + 16);
    file.writeUInt32LE(0x200, section + 20);
    dlls.forEach((dll, row) => {
      file.writeUInt32LE(0x1100 + 0x40 * row, 0x200 + 20 * row + 12);
      file.write(dll, 0x300 + 0x40 * row, 'latin1');
    });
    return file;
  };

  it('needs the optional plugins its DLL is linked to, and no other', () => {
    const root = mkdtempSync(join(tmpdir(), 'bridge-finished-'));
    try {
      const engine = new Map([['USDCore', 'USDUtilities'], ['MassAI', 'MassZoneGraphNavigation'], ['MassCrowd', 'MassCrowd']].map(([plugin, module]) => {
        writeFileSync(join(root, `${plugin}.uplugin`), JSON.stringify({ Modules: [{ Name: module }] }));
        return [plugin, join(root, `${plugin}.uplugin`)];
      }));
      const optional = (name: string, dlls: string[]): string[] => {
        mkdirSync(join(root, name, 'Binaries', 'Win64'), { recursive: true });
        writeFileSync(join(root, name, `${name}.uplugin`), readFileSync(resolve(process.cwd(), 'plugins', name, `${name}.uplugin`)));
        writeFileSync(join(root, name, 'Binaries', 'Win64', `UnrealEditor-${name}.dll`), image(dlls));
        const finished = finishBridge(join(root, name), name, engine) as { Installed: boolean; Plugins: { Name: string; Optional?: boolean }[] };
        expect(finished.Installed).toBe(true);
        return finished.Plugins.filter((ref) => ref.Optional).map((ref) => ref.Name);
      };
      expect(optional('EngineWireUSD', ['UnrealEditor-Core.dll', 'UnrealEditor-USDUtilities.dll', 'KERNEL32.dll'])).toEqual([]);
      expect(optional('EngineWireZoneGraph', ['UnrealEditor-MassZoneGraphNavigation.dll'])).toEqual(['StateTree', 'MassGameplay', 'MassCrowd']);
      expect(optional('EngineWireZoneGraph', ['UnrealEditor-ZoneGraph.dll'])).toEqual(['StateTree', 'MassGameplay', 'MassAI', 'MassCrowd']);
      // A library readelf cannot read, or a machine without it: what the engine has of them is needed.
      writeFileSync(join(root, 'EngineWireZoneGraph', 'Binaries', 'Win64', 'libUnrealEditor-EngineWireZoneGraph.so'), 'no library');
      expect(optional('EngineWireZoneGraph', [])).toEqual(['StateTree', 'MassGameplay']);
    } finally {
      rmSync(root, { recursive: true, force: true });
    }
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

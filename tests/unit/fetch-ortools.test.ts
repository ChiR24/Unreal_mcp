// OR-Tools CP-SAT ships with every packaged and released plugin: scripts/fetch-ortools.mjs fetches the pinned wheels
// into the plugin's ThirdParty folder, scripts/package-plugin.mjs runs it before BuildPlugin and checks the built
// plugin holds the libraries, and the workflows run and check it too. Nothing here downloads.
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';

import { afterEach, describe, expect, it } from 'vitest';

import { FOLDER, TARGETS_FOR, missingOrTools, resolveTargets } from '../../scripts/fetch-ortools.mjs';

const repo = process.cwd();
const read = (path: string): string => readFileSync(resolve(repo, path), 'utf8');

let folder = '';
afterEach(() => { if (folder) rmSync(folder, { recursive: true, force: true }); folder = ''; });

describe('OR-Tools in the plugin', () => {
  it('names a platform missing until its library is at the path the plugin loads it from', () => {
    folder = mkdtempSync(join(tmpdir(), 'ew-ortools-'));
    expect(missingOrTools(folder, ['win64-x64', 'linux-x64'])).toHaveLength(2);
    const libs = join(folder, 'Source', 'ThirdParty', 'ortools', 'Win64-x64', 'ortools', '.libs');
    mkdirSync(libs, { recursive: true });
    writeFileSync(join(libs, 'ortools.dll'), '');
    const missing = missingOrTools(folder, ['win64-x64', 'linux-x64']);
    expect(missing).toHaveLength(1);
    expect(missing[0]).toMatch(/^linux-x64: .*Linux-x64.*libortools\.so\.9$/u);
  });

  it('resolves all to every pinned platform and refuses an unknown one', () => {
    expect(resolveTargets(['all']).sort()).toEqual(Object.keys(FOLDER).sort());
    expect(() => resolveTargets(['win32-x86'])).toThrow(/unknown platform/u);
  });

  it('fetches the folders EngineWire.Build.cs stages, with the names McpCpSatLibrary.cpp loads', () => {
    const build = read('plugins/EngineWire/Source/EngineWire/EngineWire.Build.cs');
    expect(build).toContain('UnrealTargetPlatform.Win64 ? new string[] { "Win64-x64" }');
    expect(build).toContain('UnrealTargetPlatform.Mac ? new string[] { "Mac-arm64", "Mac-x64" }');
    expect(build).toContain('new string[] { "Linux-arm64" } : new string[] { "Linux-x64" }');
    expect(TARGETS_FOR.Win64.map((target: string) => FOLDER[target])).toEqual(['Win64-x64']);
    expect(TARGETS_FOR.Mac.map((target: string) => FOLDER[target])).toEqual(['Mac-arm64', 'Mac-x64']);
    expect(TARGETS_FOR.Linux.map((target: string) => FOLDER[target])).toEqual(['Linux-x64']);
    const loader = read('plugins/EngineWire/Source/EngineWire/Private/Foundation/Solvers/CpSat/McpCpSatLibrary.cpp');
    for (const name of ['ortools.dll', 'libortools.9.dylib', 'libortools.so.9']) expect(loader).toContain(`TEXT("${name}")`);
    for (const name of Object.values(FOLDER) as string[]) expect(loader).toContain(`TEXT("${name}")`);
  });

  it('is fetched before packaging stages the source, and the built plugin is checked for it', () => {
    const packaging = read('scripts/package-plugin.mjs');
    const fetched = packaging.indexOf('await fetchOrTools(orTools)');
    expect(fetched).toBeGreaterThan(-1);
    expect(fetched).toBeLessThan(packaging.indexOf("cpSync(join(repoRoot, 'plugins', PLUGIN), sourceDir"));
    const built = packaging.indexOf('const pluginDir = buildOne(PLUGIN, sourcePlugin, []);');
    const checked = packaging.indexOf('missingOrTools(pluginDir, orTools)');
    expect(checked).toBeGreaterThan(built);
    expect(checked).toBeLessThan(packaging.indexOf("spawnSync('zip'"));
  });

  it('is fetched and checked for every platform before the release archives the plugin', () => {
    const release = read('.github/workflows/release.yml');
    const fetched = release.indexOf('node scripts/fetch-ortools.mjs all');
    expect(fetched).toBeGreaterThan(-1);
    expect(release.indexOf('node scripts/fetch-ortools.mjs --check all')).toBeGreaterThan(fetched);
    expect(fetched).toBeLessThan(release.indexOf('- name: Create Plugin archive'));
    for (const name of Object.values(FOLDER) as string[]) expect(release).toContain(`${name}/ortools/.libs/`);
    expect(read('.github/workflows/ci.yml')).toContain('node scripts/fetch-ortools.mjs --check all');
  });
});

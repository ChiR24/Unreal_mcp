import { readdirSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';

import { describe, expect, it } from 'vitest';

const readText = (rel: string): string => readFileSync(resolve(process.cwd(), rel), 'utf8');

// package.json is canonical. Every other source is compared against it, so a
// bump-version run (which rewrites package.json via `npm version`) resyncs this
// gate with no literal for the workflow to rewrite.
const CANONICAL = (JSON.parse(readText('package.json')) as { version: string }).version;

const UPLUGIN = 'plugins/EngineWire/EngineWire.uplugin';

// The plugins released beside EngineWire (the bridge plugins and EngineWireRuntime): plugins/EngineWire<Name>/
// EngineWire<Name>.uplugin. Bridges ship with EngineWire; EngineWireRuntime has its own archive.
// All carry the same version. bump-version.yml rewrites them through the same glob.
const PLUGIN_GLOB = 'plugins/EngineWire*/EngineWire*.uplugin';
const SIBLING_UPLUGINS = readdirSync(resolve(process.cwd(), 'plugins'), { withFileTypes: true })
  .filter((entry) => entry.isDirectory() && entry.name.startsWith('EngineWire') && entry.name !== 'EngineWire')
  .map((entry) => `plugins/${entry.name}/${entry.name}.uplugin`)
  .sort();

// The four sources bump-version.yml rewrites. The TS server reads package.json
// and the native server reads the .uplugin VersionName at runtime, so there are
// no hardcoded fallbacks left to track.
const SOURCES: ReadonlyArray<{ file: string; extract: (text: string) => string[] }> = [
  { file: 'package.json', extract: (text) => [(JSON.parse(text) as { version: string }).version] },
  {
    file: 'package-lock.json',
    extract: (text) => {
      const json = JSON.parse(text) as { version: string; packages: Record<string, { version: string }> };
      return [json.version, json.packages['']?.version ?? ''];
    },
  },
  {
    file: 'server.json',
    extract: (text) => {
      const json = JSON.parse(text) as { version: string; packages: Array<{ version: string }> };
      return [json.version, ...json.packages.map((entry) => entry.version)];
    },
  },
  { file: UPLUGIN, extract: (text) => [(JSON.parse(text) as { VersionName: string }).VersionName] },
  ...SIBLING_UPLUGINS.map((file) => ({
    file,
    extract: (text: string) => [(JSON.parse(text) as { VersionName: string }).VersionName],
  })),
];

const numericVersion = (version: string): number => {
  const [major = '0', minor = '0', patch = '0'] = version.split('-')[0]?.split('.') ?? [];
  return Number(major) * 10000 + Number(minor) * 100 + Number(patch);
};

describe('version source consistency', () => {
  it('treats package.json as the canonical semver source', () => {
    expect(CANONICAL).toMatch(/^[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?$/);
  });

  for (const source of SOURCES) {
    it(`keeps ${source.file} in sync with ${CANONICAL}`, () => {
      const versions = source.extract(readText(source.file));
      expect(versions.length, `no version extracted from ${source.file}`).toBeGreaterThan(0);
      for (const found of versions) {
        expect(found, `${source.file} reports ${found}, expected ${CANONICAL}`).toBe(CANONICAL);
      }
    });
  }

  it('identifies the npm proxy without overriding project discovery or embedding a token', () => {
    const pkg = JSON.parse(readText('package.json'));
    const server = JSON.parse(readText('server.json'));
    expect(server.name).toBe(pkg.mcpName);
    expect(server.engines.node).toBe(pkg.engines.node);
    const entry = server.packages.find((p: { registryType: string }) => p.registryType === 'npm');
    expect(entry.identifier).toBe(pkg.name);
    expect(entry.transport.type).toBe('stdio');
    const env = Object.fromEntries(entry.environmentVariables.map((v: { name: string }) => [v.name, v]));
    expect(env.MCP_AUTOMATION_CAPABILITY_TOKEN.isSecret).toBe(true);
    for (const name of ['UNREAL_MCP_URL', 'MCP_AUTOMATION_CAPABILITY_TOKEN']) {
      expect(env[name].isRequired, name).toBe(false);
      expect(env[name].default, name).toBeUndefined();
      expect(env[name].value, name).toBeUndefined();
    }
  });

  it('keeps the .uplugin numeric Version in step with its VersionName', () => {
    // Unreal compares the integer Version; VersionName is display only.
    for (const file of [UPLUGIN, ...SIBLING_UPLUGINS]) {
      const { Version } = JSON.parse(readText(file)) as { Version: number };
      expect(Number.isInteger(Version), `${file} Version is not an integer`).toBe(true);
      expect(Version, `${file} Version`).toBe(numericVersion(CANONICAL));
    }
  });

  it('finds the plugins released beside EngineWire', () => {
    expect(SIBLING_UPLUGINS.length).toBeGreaterThan(0);
  });

  it('keeps the .uplugin SupportedTargetPlatforms in step with its modules', () => {
    // Without the top-level list UBT walks this editor-only plugin's dependencies when
    // building for Android and stops at the first desktop-only one (Interchange).
    const { SupportedTargetPlatforms, Modules } = JSON.parse(readText(UPLUGIN)) as {
      SupportedTargetPlatforms?: string[];
      Modules: Array<{ PlatformAllowList?: string[] }>;
    };
    expect(SupportedTargetPlatforms).toBeDefined();
    for (const { PlatformAllowList } of Modules) expect(PlatformAllowList).toEqual(SupportedTargetPlatforms);
  });

  it('bump-version.yml rewrites every source', () => {
    const workflow = readText('.github/workflows/bump-version.yml');
    for (const source of SOURCES) {
      const named = SIBLING_UPLUGINS.includes(source.file) ? PLUGIN_GLOB : source.file;
      expect(workflow.includes(named), `bump-version.yml does not reference ${named}`).toBe(true);
    }
  });
});

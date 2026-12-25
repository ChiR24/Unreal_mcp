import { existsSync, readFileSync, readdirSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';

// The module rules of EngineWire and its bridge plugins, read as text (UBT compiles them; no engine is needed here).
const pluginsRoot = resolve(process.cwd(), 'plugins');
const sourceRoots = readdirSync(pluginsRoot, { withFileTypes: true })
  .filter((entry) => entry.isDirectory() && entry.name.startsWith('EngineWire'))
  .map((entry) => join(pluginsRoot, entry.name, 'Source'))
  .filter((dir) => existsSync(dir));
const buildFiles = new Map(sourceRoots.flatMap((root) => readdirSync(root, { withFileTypes: true })
  .filter((entry) => entry.isDirectory() && existsSync(join(root, entry.name, `${entry.name}.Build.cs`)))
  .map((entry) => [entry.name, readFileSync(join(root, entry.name, `${entry.name}.Build.cs`), 'utf8')] as const)));
const core = buildFiles.get('EngineWire') ?? '';
const code = (text: string) => text.replace(/\/\*[\s\S]*?\*\//g, ' ').replace(/\/\/[^\n]*/g, '');

// Modules whose owners have not moved them to the shared reader yet; this list may only shrink.
const OWN_READER: string[] = [];

describe('module rules', () => {
  it('read FeatureDetection.json only through the shared EngineWireFeatures (markerCount, unreadable files)', () => {
    const shared = code(core).split('internal static class EngineWireFeatureTable')[1] ?? '';
    expect(code(core)).toMatch(/public static class EngineWireFeatures\s*\{[^}]*return EngineWireFeatureTable\.Detect\(Rules, EngineDir, Name\);/);
    expect(shared).toContain('markerCount');
    expect(shared).toMatch(/catch \(IOException\)/);
    expect(shared).toContain('ExternalDependencies.Add(Table);');
    const ownReaders = [...buildFiles].filter(([name, text]) => name !== 'EngineWire' && /JsonObject\.Read\([^)]*Table/.test(code(text)))
      .map(([name]) => name).sort();
    expect(ownReaders, 'call EngineWireFeatures.Detect(this, EngineDir, Name) instead of reading the table').toEqual(OWN_READER.filter((name) => ownReaders.includes(name)));
    expect(OWN_READER.filter((name) => !ownReaders.includes(name)), 'moved to the shared reader: remove from OWN_READER').toEqual([]);
    for (const [name, text] of buildFiles) {
      if (/\bbool Detect\(string EngineDir, string Name\)/.test(text) && !OWN_READER.includes(name)) {
        const reader = existsSync(join(pluginsRoot, 'EngineWire', 'Source', name)) ? 'EngineWireFeatureTable' : 'EngineWireFeatures';
        expect(code(text), name).toContain(`return ${reader}.Detect(this, EngineDir, Name);`);
      }
    }
  });

  it('name every FeatureDetection.json path from inside the Engine folder, where Detect looks for it', () => {
    const table = JSON.parse(readFileSync(join(pluginsRoot, 'EngineWire', 'Source', 'EngineWire', 'FeatureDetection.json'), 'utf8')) as {
      features: { name: string; paths?: string[] }[];
    };
    for (const row of table.features) {
      for (const path of row.paths ?? []) expect(path, row.name).toMatch(/^(Source|Plugins|Shaders|Config|Content)\/(?!.*\.\.)/);
    }
  });

  it('keep every warning the target asks for: no lowered shadow errors, no deprecations turned off, no opt-in switch', () => {
    const rules = code(core);
    expect(rules).not.toMatch(/ShadowVariableWarningLevel|DeprecationWarningLevel|MSVCDeprecationWarningLevel/);
    expect(rules).not.toMatch(/MCP_STRICT_(WARNINGS|DEPRECATIONS)/);
  });

  it('leave every bridge plugin\'s engine plugin out of EngineWire.uplugin, so EngineWire never links it', () => {
    const descriptor = (name: string) => JSON.parse(readFileSync(join(pluginsRoot, name, `${name}.uplugin`), 'utf8')) as {
      EnabledByDefault?: boolean; Plugins?: { Name: string }[]; Modules?: { Name: string }[];
    };
    const core = descriptor('EngineWire');
    const coreNames = new Set((core.Plugins ?? []).map((entry) => entry.Name));
    const bridges = readdirSync(pluginsRoot).filter((name) => name.startsWith('EngineWire') && name !== 'EngineWire'
      && existsSync(join(pluginsRoot, name, `${name}.uplugin`)) && (descriptor(name).Plugins ?? []).some((entry) => entry.Name === 'EngineWire'));
    expect(bridges).toEqual(expect.arrayContaining(['EngineWireUSD', 'EngineWireZoneGraph']));
    for (const name of bridges) {
      const own = descriptor(name);
      expect(own.EnabledByDefault, name).toBe(false);
      const lead = (own.Plugins ?? []).find((entry) => !entry.Name.startsWith('EngineWire'));
      if (lead) expect(coreNames.has(lead.Name), `${name}: ${lead.Name} belongs to the bridge, not EngineWire.uplugin`).toBe(false);
      expect((core.Modules ?? []).map((entry) => entry.Name), `${name} is its own plugin`).not.toContain(name);
    }
    for (const plugin of ['ZoneGraph', 'MassGameplay', 'MassAI', 'MassCrowd', 'USDCore']) expect(coreNames.has(plugin), plugin).toBe(false);
    // Linking one Mass module listed MassGameplay, whose processors then ran in the Play of every project.
    expect(code(buildFiles.get('EngineWire') ?? '')).not.toContain('|Mass');
  });
});

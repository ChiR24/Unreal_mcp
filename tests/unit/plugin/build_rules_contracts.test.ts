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

  it('requires Eigen module files, not a private implementation or the sparse umbrella', () => {
    const dir = join(pluginsRoot, 'EngineWire', 'Source', 'EngineWire');
    const table = JSON.parse(readFileSync(join(dir, 'FeatureDetection.json'), 'utf8')) as {
      features: { name: string; paths: string[]; allFiles?: boolean }[];
    };
    const modules = {
      EIGEN_DENSE: ['Core', 'Dense'],
      EIGEN_SPARSE_CORE: ['SparseCore', 'OrderingMethods'],
      EIGEN_SPARSE_LU: ['SparseLU'],
      EIGEN_SPARSE_CHOLESKY: ['SparseCholesky'],
    };
    for (const [name, required] of Object.entries(modules)) {
      const probe = table.features.find((row) => row.name === name);
      expect(probe?.allFiles, name).toBe(true);
      const headers = probe?.paths.filter((p) => !p.includes('/src/'));
      expect(headers, name).toEqual(required.map((file) => `Source/ThirdParty/Eigen/Eigen/${file}`));
      if (name !== 'EIGEN_SPARSE_CHOLESKY') expect(probe?.paths.some((p) => p.includes('SparseCholesky'))).toBe(false);
    }
    const sparse = code(readFileSync(join(dir, 'Private/Foundation/Solvers/Linear/McpSparseFactor.h'), 'utf8'));
    expect(sparse).not.toMatch(/#include\s*[<"]Eigen\/(?:Sparse|Eigen)[>"]/);
    expect(sparse).toContain('#include <Eigen/SparseCholesky>');
    expect(sparse).toContain('#include <Eigen/SparseLU>');
  });

  it('keep every warning the target asks for: no lowered shadow errors, no deprecations turned off, no opt-in switch', () => {
    const rules = code(core);
    expect(rules).not.toMatch(/ShadowVariableWarningLevel|DeprecationWarningLevel|MSVCDeprecationWarningLevel/);
    expect(rules).not.toMatch(/MCP_STRICT_(WARNINGS|DEPRECATIONS)/);
  });

  it('ships gated editor adapters without adding plugin references or automatic loading phases', () => {
    const descriptor = JSON.parse(readFileSync(join(pluginsRoot, 'EngineWire/EngineWire.uplugin'), 'utf8')) as {
      Modules: { Name: string; LoadingPhase: string; Type: string }[]; Plugins: { Name: string }[];
    };
    for (const [name, dependency] of [['EngineWireGroom', 'HairStrands'], ['EngineWirePlanarCut', 'PlanarCut']] as const) {
      expect(descriptor.Modules.filter((entry) => entry.Name === name)).toEqual([
        expect.objectContaining({ Type: 'Editor', LoadingPhase: 'None' }),
      ]);
      expect(existsSync(join(pluginsRoot, 'EngineWire/Source', name, `${name}.Build.cs`))).toBe(true);
      expect(existsSync(join(pluginsRoot, name, `${name}.uplugin`))).toBe(false);
      expect(descriptor.Plugins.map((entry) => entry.Name)).not.toContain(dependency);
    }
  });

  it('asks for engine plugins in the editor alone, the optional ones too: a game without them has to start', () => {
    const { Plugins } = JSON.parse(readFileSync(join(pluginsRoot, 'EngineWire/EngineWire.uplugin'), 'utf8')) as {
      Plugins: { Name: string; TargetAllowList?: string[] }[];
    };
    expect(Plugins.length).toBeGreaterThan(0);
    for (const entry of Plugins) expect(entry.TargetAllowList, entry.Name).toEqual(['Editor']);
  });

  it('puts EngineWireRuntime into Development and Test games and never into Shipping', () => {
    const { Modules } = JSON.parse(readFileSync(join(pluginsRoot, 'EngineWireRuntime/EngineWireRuntime.uplugin'), 'utf8')) as {
      Modules: { Type: string; TargetConfigurationDenyList?: string[] }[];
    };
    // As a DeveloperTool module it was missing from Test games too.
    expect(Modules).toEqual([expect.objectContaining({ Type: 'Runtime', TargetConfigurationDenyList: ['Shipping'] })]);
  });

  it('keeps required bridge dependencies visible to the loader and McpBridgeMissingPlugins', () => {
    for (const [bridge, required] of Object.entries({
      GameFeatures: ['GameFeatures'], RigLogic: ['RigLogic', 'DNACalib', 'MetaHumanSDK', 'MetaHumanCoreTech'],
      Cloth: ['ChaosClothAsset', 'ChaosCloth'], DMX: ['DMXEngine', 'DMXProtocol'], Flesh: ['ChaosFlesh', 'TetMeshing'],
      EpicMcp: ['ModelContextProtocol', 'ToolsetRegistry'], USDStage: ['USDImporter', 'EngineWireUSD'],
      ChaosCache: ['ChaosCaching'], LiveLink: ['LiveLink'], Mutable: ['Mutable'],
      NDisplay: ['nDisplay'], TextureGraph: ['TextureGraph'], ZoneGraph: ['ZoneGraph'],
    })) {
      const name = `EngineWire${bridge}`;
      const { Plugins } = JSON.parse(readFileSync(join(pluginsRoot, name, `${name}.uplugin`), 'utf8')) as {
        Plugins: { Name: string; Enabled: boolean; Optional?: boolean }[];
      };
      expect(Plugins.filter((p) => p.Enabled && !p.Optional).map((p) => p.Name), name).toEqual(expect.arrayContaining(['EngineWire', ...required]));
    }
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
    // The descriptor calls Mass optional, so on Windows the bridge's DLL must load without it.
    const lanes = code(readFileSync(join(pluginsRoot, 'EngineWireZoneGraph/Source/EngineWireZoneGraph/EngineWireZoneGraph.Build.cs'), 'utf8'));
    const late = /string\[\] FromMassPlugins = \{([^}]*)\}/u.exec(lanes)?.[1] ?? '';
    expect(lanes).toContain('PublicDelayLoadDLLs.AddRange(FromMassPlugins');
    for (const [, module] of lanes.matchAll(/"(Mass(?!Entity"|Core"|Crowd")\w+)"/gu)) expect(late, `${module} loads late`).toContain(`"${module}"`);
    // Linking one Mass module listed MassGameplay, whose processors then ran in the Play of every project.
    expect(code(buildFiles.get('EngineWire') ?? '')).not.toContain('|Mass');
  });
});

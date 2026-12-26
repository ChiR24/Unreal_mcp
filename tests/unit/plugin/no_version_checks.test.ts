import { existsSync, readFileSync, readdirSync } from 'node:fs';
import { join, relative, resolve, sep } from 'node:path';
import { describe, expect, it } from 'vitest';

// Detect, don't hardcode: the engine version macros are read only in Core/Compatibility/. Code elsewhere reads a
// detected feature (MCP_HAS_* from FeatureDetection.json) or a named boundary the compatibility layer defines.
const sourceRoot = resolve(process.cwd(), 'plugins/EngineWire/Source');
// EngineWire's bridge plugins beside it (plugins/EngineWire<Name>/Source), held to the same rules; their files are
// keyed relative to sourceRoot (../../EngineWireDMX/Source/...).
const pluginsRoot = resolve(process.cwd(), 'plugins');
const bridgeSourceRoots = readdirSync(pluginsRoot, { withFileTypes: true })
  .filter((entry) => entry.isDirectory() && entry.name.startsWith('EngineWire') && entry.name !== 'EngineWire')
  .map((entry) => join(pluginsRoot, entry.name, 'Source'))
  .filter((dir) => existsSync(dir));
const registryPath = resolve(process.cwd(), 'src/tools/catalog/capabilities/generated/canonical-registry.generated.json');
// Any use, not only a comparison: a version printed from the macros is read the same way (FEngineVersion::Current()).
const VERSION_TEST = /\b(ENGINE_(MAJOR|MINOR|PATCH)_VERSION|UE_VERSION_(NEWER|OLDER)_THAN)\b/;
const BUILD_CS_TEST = /Target\.Version\.(Major|Minor)Version\s*(==|!=|>=|<=|>|<)/g;

function walk(dir: string, out: string[] = []): string[] {
  for (const entry of readdirSync(dir, { withFileTypes: true })) {
    const path = join(dir, entry.name);
    if (entry.isDirectory()) walk(path, out);
    else if (/\.(h|hh|hpp|c|cc|cpp|inl|cs)$/.test(entry.name)) out.push(relative(sourceRoot, path).split(sep).join('/'));
  }
  return out;
}

/** Every source file of EngineWire and its bridge plugins, relative to sourceRoot, with its text: 4,600 files, read once. */
let sources: [string, string][] | undefined;
function allSources(): [string, string][] {
  return (sources ??= bridgeSourceRoots.reduce((out, root) => walk(root, out), walk(sourceRoot))
    .map((file) => [file, readFileSync(join(sourceRoot, file), 'utf8')]));
}

function countVersionTests(): { cpp: Record<string, number>; buildCs: Record<string, number> } {
  const cpp: Record<string, number> = {};
  const buildCs: Record<string, number> = {};
  for (const [file, text] of allSources()) {
    if (file.endsWith('.Build.cs')) {
      const n = (text.match(BUILD_CS_TEST) ?? []).length;
      if (n) buildCs[file] = n;
    } else if (/\.(h|cpp|inl)$/.test(file) && !file.includes('/Core/Compatibility/')) {
      // Comments may name a macro; code may not.
      const code = text.replace(/\/\*[\s\S]*?\*\//g, ' ').replace(/\/\/[^\n]*/g, '');
      const n = code.split(/\r?\n/).filter((line) => VERSION_TEST.test(line)).length;
      if (n) cpp[file] = n;
    }
  }
  return { cpp, buildCs };
}

describe('no engine version comparisons outside Core/Compatibility/', () => {
  const actual = countVersionTests();

  it('C++ reads no version macro outside the compatibility shims', () => {
    expect(actual.cpp, 'detect the feature with MCP_HAS_* or use a Core/Compatibility/ shim').toEqual({});
  });

  it('allows only the two Build.cs comparisons for ApplyMsvcCompatibility', () => {
    expect(actual.buildCs, 'decide features from engine files, not Target.Version').toEqual({
      'EngineWire/EngineWire.Build.cs': 2,
    });
  });

  it('every Build.cs Detect name has a FeatureDetection.json row, and every row is used', () => {
    const buildCs = readFileSync(join(sourceRoot, 'EngineWire/EngineWire.Build.cs'), 'utf8');
    const table = JSON.parse(readFileSync(join(sourceRoot, 'EngineWire/FeatureDetection.json'), 'utf8')) as {
      features: { name: string; paths: string[]; marker?: string; define?: boolean }[];
    };
    // A row marked define is used by DefineDetectedFeatures (MCP_HAS_<name>); every other row by a Detect call by name.
    expect(buildCs).toContain('DefineDetectedFeatures(EngineDir);');
    // The table is a UBT input: an edited row re-runs Build.cs instead of compiling against the cached macros.
    expect(buildCs).toContain('ExternalDependencies.Add(Table);');
    // Every module's Build.cs reads the one table (EngineWirePCG detects PCG_API from it).
    const allBuildCs = [sourceRoot, ...bridgeSourceRoots]
      .flatMap((root) => readdirSync(root, { withFileTypes: true }).filter((entry) => entry.isDirectory())
        .map((entry) => join(root, entry.name, `${entry.name}.Build.cs`)))
      .filter((file) => existsSync(file))
      .map((file) => readFileSync(file, 'utf8'))
      .join('\n');
    const called = [...allBuildCs.matchAll(/Detect\(EngineDir, "([A-Z0-9_]+)"\)/g)].map((m) => m[1])
      .concat(table.features.filter((row) => row.define).map((row) => row.name)).sort();
    const rows = table.features.map((row) => row.name).sort();
    expect(rows.filter((name, i) => rows.indexOf(name) !== i), 'duplicate rows').toEqual([]);
    expect([...new Set(called)]).toEqual(rows);
    expect(table.features.filter((row) => !Array.isArray(row.paths) || row.paths.length === 0).map((row) => row.name)).toEqual([]);
  });

  it('every MCP_HAS_* an #if reads is defined somewhere (a misspelt one is 0 and silently compiles code out)', () => {
    const table = JSON.parse(readFileSync(join(sourceRoot, 'EngineWire/FeatureDetection.json'), 'utf8')) as {
      features: { name: string; define?: boolean }[];
    };
    const defined = new Set(table.features.filter((row) => row.define).map((row) => `MCP_HAS_${row.name}`));
    const used: string[] = [];
    for (const [file, text] of allSources()) {
      for (const m of text.matchAll(/"(MCP_HAS_[A-Z0-9_]+)=|#\s*define\s+(MCP_HAS_[A-Z0-9_]+)/g)) defined.add(m[1] ?? m[2] ?? '');
      for (const line of text.split(/\r?\n/).filter((l) => /^\s*#\s*(if|elif)\b/.test(l))) {
        for (const m of line.replace(/defined\s*\(\s*\w+\s*\)/g, '').matchAll(/MCP_HAS_[A-Z0-9_]+/g)) used.push(`${file}: ${m[0]}`);
      }
    }
    expect(used.filter((entry) => !defined.has(entry.split(': ')[1]))).toEqual([]);
  });

  it('records add no minEngineVersion gate', () => {
    const registry = JSON.parse(readFileSync(registryPath, 'utf8')) as {
      records: { id: string; availability?: { minEngineVersion?: string } }[];
    };
    const gated = registry.records.filter((r) => r.availability?.minEngineVersion !== undefined).map((r) => r.id);
    expect(gated, 'gate on roles or compiled features').toEqual([]);
  });
});

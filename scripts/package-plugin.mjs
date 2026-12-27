// Package EngineWire as pre-built binaries for Blueprint-only projects.
//
//   node scripts/package-plugin.mjs <UnrealEngineDir> [OutputDir] [extra RunUAT args...]
//
// Fetches the OR-Tools CP-SAT libraries for the platform it builds (scripts/
// fetch-ortools.mjs, each wheel checked against its pinned SHA-256), stages the
// plugin source, builds it with RunUAT BuildPlugin, checks the libraries are in
// the built plugin, marks the output Installed, strips debug symbols, zips it
// and writes a SHA-256 manifest beside the archive. Mac builds the bridges in
// one editor project against the precompiled core. Other platforms use ordered
// BuildPlugin calls or ship bridge sources when -Dependencies is unavailable.
//
// Windows: BuildPlugin nests HostProject\Plugins\<plugin>\Intermediate\Build\Win64\...
// under the staging dir and UBT refuses paths over 260 characters, so the staging
// root must stay shallow. Point MCP_PACKAGE_STAGING_ROOT at one (e.g. X:\t) when
// the temp dir is itself too deep.

import { execFileSync, spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { cpSync, createReadStream, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { basename, dirname, join, relative, resolve } from 'node:path';
import { pipeline } from 'node:stream/promises';
import { fileURLToPath } from 'node:url';
import { isDeepStrictEqual } from 'node:util';

import { TARGETS_FOR, fetchOrTools, missingOrTools } from './fetch-ortools.mjs';

const PLUGIN = 'EngineWire';

/** The bridge plugins beside EngineWire: plugins/EngineWire* folders whose descriptor needs EngineWire. */
export function bridgePlugins(pluginsDir) {
  return readdirSync(pluginsDir, { withFileTypes: true })
    .filter((entry) => entry.isDirectory() && entry.name.startsWith(PLUGIN) && entry.name !== PLUGIN)
    .map((entry) => entry.name)
    .filter((name) => {
      const descriptor = join(pluginsDir, name, `${name}.uplugin`);
      return existsSync(descriptor) && (readJson(descriptor).Plugins ?? []).some((dependency) => dependency.Name === PLUGIN);
    })
    .sort();
}

/**
 * The bridges in the order to build them, each with the other bridges it needs built first. A bridge whose descriptor
 * requires another bridge (EngineWireUSDStage requires EngineWireUSD) is built after it and handed its built copy:
 * handed EngineWire alone, BuildPlugin stops with "Unable to find plugin". needs holds what the bridge requires and
 * what those require in turn. Bridges that are ready together keep their byte order. Throws on a circle.
 */
export function bridgeBuildPlan(pluginsDir, bridges = bridgePlugins(pluginsDir)) {
  const required = new Map(bridges.map((name) => [name, (readJson(join(pluginsDir, name, `${name}.uplugin`)).Plugins ?? [])
    .map((dependency) => dependency.Name)
    .filter((other) => other !== name && bridges.includes(other))]));
  const needs = new Map();
  const plan = [];
  while (plan.length < bridges.length) {
    const ready = bridges.filter((name) => !needs.has(name) && required.get(name).every((other) => needs.has(other)));
    if (ready.length === 0) {
      throw new Error(`bridge plugins require each other in a circle: ${bridges.filter((name) => !needs.has(name)).join(', ')}`);
    }
    // All of a round are looked up before any is added, so two bridges of one round never count as each other's.
    const round = ready.map((name) => ({ name, needs: [...new Set(required.get(name).flatMap((other) => [...needs.get(other), other]))] }));
    for (const step of round) {
      needs.set(step.name, step.needs);
      plan.push(step);
    }
  }
  return plan;
}

const SYMBOL_FILE = /\.(pdb|debug|sym)$/i;
// NOT "reproducible": the zip stores each entry's build-time mtime, so the same
// sources packaged twice produce different bytes and a different digest.
const REPRODUCIBILITY_NOTE =
  'SHA-256 identifies these exact archive bytes. Archives are NOT bit-reproducible: '
  + 'zip entries embed build-time modification stamps, so repackaging identical sources '
  + 'yields a different digest. generatedAt records manifest creation time.';

/**
 * Manifest with stable key and archive ordering.
 * @param {{ archives: readonly { filename: string, sha256: string }[], engineTarget: string, generatedAt: string, pluginName: string, ueRoot: string, version: string }} options
 */
export function buildManifest(options) {
  const archives = options.archives
    .map(({ filename, sha256 }) => ({ filename, sha256 }))
    .sort((left, right) => (left.filename < right.filename ? -1 : left.filename > right.filename ? 1 : 0));
  return {
    archives,
    engineTarget: options.engineTarget,
    generatedAt: new Date(options.generatedAt).toISOString(),
    pluginName: options.pluginName,
    reproducibility: REPRODUCIBILITY_NOTE,
    ueRoot: options.ueRoot,
    version: options.version,
  };
}

/** @param {string} filePath */
export async function sha256File(filePath) {
  const hash = createHash('sha256');
  await pipeline(createReadStream(filePath), hash);
  return hash.digest('hex');
}

/** @param {ReturnType<typeof buildManifest>} manifest */
export const serializeManifest = (manifest) => `${JSON.stringify(manifest, null, 2)}\n`;

const readJson = (path) => JSON.parse(readFileSync(path, 'utf8').replace(/^\uFEFF/, ''));
const writeJson = (path, value) => writeFileSync(path, `${JSON.stringify(value, null, 2)}\n`);

function fail(message) {
  console.error(`ERROR: ${message}`);
  process.exit(1);
}

function run(command, args, env) {
  // A .bat can only run through cmd; quote every argument so paths with spaces survive. Inside the quotes cmd still
  // ends the quote at " and expands %VAR% and !VAR!, so an argument holding one of them (or a line break) is refused.
  const unsafe = process.platform === 'win32' ? [command, ...args].find((a) => /["%!\r\n\0]/.test(a)) : undefined;
  if (unsafe !== undefined) fail(`argument not passed to cmd (it holds " % ! or a line break): ${unsafe}`);
  const result = process.platform === 'win32'
    ? spawnSync('cmd.exe', ['/d', '/v:off', '/s', '/c', `"${[command, ...args].map((a) => `"${a}"`).join(' ')}"`],
      { stdio: 'inherit', env, windowsVerbatimArguments: true })
    : spawnSync(command, args, { stdio: 'inherit', env });
  if (result.status !== 0) fail(`${basename(command)} exited with ${result.status ?? result.signal}`);
}

function* walk(dir) {
  for (const entry of readdirSync(dir, { withFileTypes: true })) {
    const path = join(dir, entry.name);
    yield { path, isDir: entry.isDirectory() };
    if (entry.isDirectory()) yield* walk(path);
  }
}

// Like UBT, stop descending once a directory contains a plugin. Only read descriptors the bridges reference.
export function* enginePluginFiles(dir) {
  const entries = readdirSync(dir, { withFileTypes: true });
  const descriptors = entries.filter((entry) => !entry.isDirectory() && entry.name.endsWith('.uplugin'));
  for (const { name } of descriptors) yield [basename(name, '.uplugin'), join(dir, name)];
  if (!descriptors.length) {
    for (const entry of entries) {
      if (entry.isDirectory() && entry.name.toLowerCase() !== 'content') yield* enginePluginFiles(join(dir, entry.name));
    }
  }
}

function supportsMac({ SupportedTargetPlatforms: platforms = [], HasExplicitPlatforms, Modules = [] }) {
  if ((HasExplicitPlatforms || platforms.length) && !platforms.includes('Mac')) return false;
  // Some engines restrict only the modules, not their plugin.
  return !Modules.length || Modules.some((module) => {
    const allow = module.PlatformAllowList ?? module.WhitelistPlatforms;
    const deny = module.PlatformDenyList ?? module.BlacklistPlatforms;
    return (!allow || allow.includes('Mac')) && !deny?.includes('Mac');
  });
}

// The descriptor of a plugin the engine ships, when it has one of that name.
function readEnginePlugin(path) {
  // UBT accepts trailing commas (e.g. UE 5.0 HairStrands). Leave quoted strings intact.
  return path && JSON.parse(readFileSync(path, 'utf8').replace(/^\uFEFF/, '')
    .replace(/"(?:[^"\\]|\\.)*"|,(?=\s*[}\]])/g, (match) => match === ',' ? '' : match));
}

// Omit unavailable bridges from both the host and the zip. Never weaken a required reference to make UBT pass:
// Blueprint-only projects can ignore optional references, and enable_plugin checks the required secondaries too.
export function macBridgePlan(pluginsDir, enginePluginsDir) {
  const files = new Map(enginePluginFiles(enginePluginsDir));
  const plan = new Map();
  for (const { name, needs } of bridgeBuildPlan(pluginsDir)) {
    const descriptor = readJson(join(pluginsDir, name, `${name}.uplugin`));
    const missing = needs.filter((other) => !plan.has(other));
    // As in BridgeLead, the first non-core reference names the plugin this bridge serves.
    const lead = descriptor.Plugins.find((ref) => ref.Name !== PLUGIN);
    const optional = new Map();
    for (const ref of descriptor.Plugins) {
      if (!ref.Enabled || ref.Name === PLUGIN || needs.includes(ref.Name)) continue;
      const plugin = readEnginePlugin(files.get(ref.Name));
      if (!plugin || !supportsMac(plugin)) {
        if (ref === lead || !ref.Optional) missing.push(ref.Name);
      } else if (ref.Optional) {
        for (const module of plugin.Modules ?? []) optional.set(module.Name, ref.Name);
      }
    }
    if (missing.length || !supportsMac(descriptor)) {
      console.log(`  skipping ${name} (unavailable on Mac: ${missing.join(', ') || name})`);
      continue;
    }
    plan.set(name, optional);
  }
  return plan;
}

// Even an optional feature (USDCore, Mass) becomes a required dependency of a binary that links it.
function finishedDescriptor(descriptor, optional, linked) {
  const required = new Set(linked.map((module) => optional.get(module)));
  const Plugins = descriptor.Plugins.map((ref) => required.has(ref.Name) ? { ...ref, Optional: false } : ref);
  return { ...descriptor, Plugins, Installed: true };
}

export function macBridgeDescriptor(descriptor, optional, loadCommands) {
  const strongImport = /^\s*cmd LC_(?:LOAD|REEXPORT)_DYLIB\s+cmdsize \d+\s+name (?:.*\/)?UnrealEditor-([^/\r\n]+)\.dylib \(offset \d+\)/gm;
  return finishedDescriptor(descriptor, optional, [...loadCommands.matchAll(strongImport)].map(([, module]) => module));
}

/** The DLLs a 64-bit Windows binary needs before it runs a line: its import table, which a late-loaded one is not in. */
export function dllImports(file) {
  const data = readFileSync(file);
  const header = data.readUInt32LE(0x3c);
  const sections = header + 24 + data.readUInt16LE(header + 20);
  const offsetOf = (address) => {
    for (let at = sections, end = sections + 40 * data.readUInt16LE(header + 6); at < end; at += 40) {
      const start = data.readUInt32LE(at + 12);
      if (address >= start && address < start + data.readUInt32LE(at + 16)) return address - start + data.readUInt32LE(at + 20);
    }
    throw new Error(`${file}: no section holds address ${address}`);
  };
  const names = [];
  const table = data.readUInt32LE(header + 24 + 120); // the second data directory of a PE32+ image
  // One 20-byte row for each DLL, its name at 12; an empty row ends them.
  for (let row = table && offsetOf(table); row && data.readUInt32LE(row + 12); row += 20) {
    const name = offsetOf(data.readUInt32LE(row + 12));
    names.push(data.toString('latin1', name, data.indexOf(0, name)));
  }
  return names;
}

// A bridge built on Windows or Linux, its descriptor saying what the binary needs. The editor of a project that was built
// without the bridge skips an optional plugin, and a binary linked to it then stopped that editor's start.
export function finishBridge(built, name, enginePlugins) {
  const descriptor = readJson(join(built, `${name}.uplugin`));
  const optional = new Map();
  for (const ref of descriptor.Plugins) {
    if (ref.Optional) for (const module of readEnginePlugin(enginePlugins.get(ref.Name))?.Modules ?? []) optional.set(module.Name, ref.Name);
  }
  const linked = [];
  for (const { path, isDir } of walk(join(built, 'Binaries'))) {
    if (isDir || !/\.(?:dll|so)$/.test(path)) continue;
    // Linux loads nothing late, so a build machine without readelf loses little: every optional plugin counts as linked.
    const elf = path.endsWith('.so') ? spawnSync('readelf', ['-d', path], { encoding: 'utf8' }) : undefined;
    if (elf && elf.status !== 0) linked.push(...optional.keys());
    const needed = elf ? [...String(elf.stdout ?? '').matchAll(/\(NEEDED\).*\[(.+)\]/g)].map(([, file]) => file) : dllImports(path);
    for (const file of needed) linked.push(/^(?:lib)?UnrealEditor-(.+)\.(?:dll|so)$/.exec(file)?.[1]);
  }
  return finishedDescriptor(descriptor, optional, linked);
}

function markPrecompiled(pluginDir) {
  const source = join(pluginDir, 'Source');
  const buildFiles = existsSync(source) ? [...walk(source)].filter(({ path, isDir }) => !isDir && path.endsWith('.Build.cs')) : [];
  if (buildFiles.length === 0) fail(`precompiled dependency has no Build.cs files: ${pluginDir}`);
  for (const { path } of buildFiles) {
    const contents = readFileSync(path, 'utf8');
    if (/\bbUsePrecompiled\b/.test(contents)) continue;
    const constructor = /(public\s+\w+\s*\([^)]*ReadOnlyTargetRules[^)]*\)\s*:\s*base\s*\([^)]*\)\s*\{)/;
    if (!constructor.test(contents)) fail(`cannot mark ${path} precompiled: module constructor not recognised`);
    writeFileSync(path, contents.replace(constructor, '$1\n        bUsePrecompiled = true;'), 'utf8');
  }
}

// BuildPlugin has a per-engine singleton lock, and older releases ignore -Dependencies.
// Use a single UBT graph so bridges share PCHs, rules and a precompiled sibling core.
function buildMacBridges(engineDir, staging, pluginsDir, env, ue) {
  const plan = macBridgePlan(pluginsDir, join(engineDir, 'Engine', 'Plugins'));
  const bridges = [...plan.keys()];
  if (!bridges.length) return bridges; // without -Module, UBT would build the entire target
  // Keep the project away from staging/source, which UBT sees as project Source on APFS.
  const host = join(staging, 'host', 'BridgeHost.uproject');
  const plugins = join(dirname(host), 'Plugins');
  const core = join(plugins, PLUGIN);
  markPrecompiled(core);
  for (const name of bridges) {
    cpSync(join(pluginsDir, name), join(plugins, name), {
      recursive: true, filter: (src) => !['Binaries', 'Intermediate', 'Saved'].includes(basename(src)),
    });
  }
  writeJson(host, { FileVersion: 3, Plugins: [PLUGIN, ...bridges].map((Name) => ({ Name, Enabled: true })) });
  const binaries = join(core, 'Binaries', 'Mac');
  const coreModules = readJson(join(binaries, 'UnrealEditor.modules'));
  if (!coreModules.BuildId || !coreModules.Modules?.[PLUGIN]) fail('missing Mac EngineWire module or BuildId');
  const architectures = readMacArchitecture(join(binaries, coreModules.Modules[PLUGIN]));
  // Legacy UBT passes the architecture straight to clang, which calls Intel x86_64.
  const ubtArchitectures = ue?.MajorVersion === 5 && ue.MinorVersion <= 1
    ? architectures.replace('x64', 'x86_64') : architectures;
  run(join(engineDir, 'Engine', 'Build', 'BatchFiles', 'Mac', 'Build.sh'), [
    'UnrealEditor', 'Mac', 'Development', `-Project=${host}`, '-noubtmakefiles', '-nohotreload',
    // Do not rebuild unrelated binary-only engine modules (e.g. CaptureDataUtils).
    ...bridges.map((name) => `-Module=${name}`),
    `-architecture=${ubtArchitectures}`, // including thin cores built for a different CPU than the host
  ], env);
  for (const name of bridges) {
    const built = join(plugins, name);
    const mac = join(built, 'Binaries', 'Mac');
    const manifest = join(mac, 'UnrealEditor.modules');
    // Module-only builds can omit the target-wide metadata action.
    if (!existsSync(manifest)) {
      const binary = coreModules.Modules[PLUGIN].replace(`-${PLUGIN}.dylib`, `-${name}.dylib`);
      if (!existsSync(join(mac, binary))) fail(`missing Mac binary for ${name}`);
      writeJson(manifest, { BuildId: coreModules.BuildId, Modules: { [name]: binary } });
    }
    const modules = readJson(manifest);
    const binary = modules.Modules?.[name];
    if (modules.BuildId !== coreModules.BuildId || !binary?.endsWith('.dylib') || basename(binary) !== binary || !existsSync(join(mac, binary))) {
      fail(`missing or incompatible Mac binary for ${name}`);
    }
    stripSymbols(built);
    const imports = fixMacRpaths(join(mac, binary), architectures);
    const descriptor = join(built, `${name}.uplugin`);
    writeJson(descriptor, macBridgeDescriptor(readJson(descriptor), plan.get(name), imports));
    cpSync(built, join(staging, 'zip', name), { recursive: true });
    console.log(`  built ${name}`);
  }
  return bridges;
}

function stripSymbols(pluginDir) {
  for (const { path, isDir } of [...walk(pluginDir)]) {
    if (!existsSync(path)) continue;
    if (isDir ? /\.dsym$/i.test(path) : SYMBOL_FILE.test(path)) rmSync(path, { recursive: true, force: true });
  }
  for (const dir of ['Intermediate', 'Saved', '.cache', 'DerivedDataCache']) rmSync(join(pluginDir, dir), { recursive: true, force: true });
  const left = [...walk(pluginDir)].filter(({ path, isDir }) => (isDir ? /\.dsym$/i.test(path) : SYMBOL_FILE.test(path)));
  if (left.length > 0) fail(`debug symbols survived stripping: ${left.map((entry) => entry.path).join(', ')}`);
}

// lipo names Intel x86_64; UBT calls it x64. Never fall back to the build host's CPU.
export function macArchitecture(lipoOutput, expected = '', file = 'Mach-O') {
  const slices = lipoOutput.trim().split(/\s+/).sort().join(' ');
  const arch = { arm64: 'arm64', x86_64: 'x64', 'arm64 x86_64': 'arm64+x64' }[slices];
  if (!arch || typeof arch !== 'string') throw new Error(`unsupported Mac architectures in ${file}: ${slices}`);
  if (expected && arch !== expected) throw new Error(`Mac architecture mismatch in ${file}: ${arch}, expected ${expected}`);
  return arch;
}

function readMacArchitecture(file, expected) {
  return macArchitecture(execFileSync('lipo', ['-archs', file], { encoding: 'utf8' }), expected, file);
}

// install_name_tool applies the same operations to every slice. Check that otool reported all of them,
// including slices with no LC_RPATH. A thin image has no architecture label; lipo supplies its identity.
export function macRpaths(output, architectures, targets, file = 'Mach-O') {
  const names = [];
  const slices = [];
  let pending = false;
  let newSlice = true;
  for (const line of output.split(/\r?\n/)) {
    const header = line.match(/\(architecture\s+(\S+)\):\s*$/);
    if (header) {
      if (pending || names.length > slices.length) throw new Error(`incomplete otool output for ${file}`);
      names.push(header[1]);
      newSlice = true;
    } else if (/^\s*cmd\s+/.test(line)) {
      if (pending) throw new Error(`missing LC_RPATH path in ${file}`);
      if (newSlice) slices.push([]);
      newSlice = false;
      pending = /^\s*cmd\s+LC_RPATH\s*$/.test(line);
    } else if (pending && /^\s*path\s/.test(line)) {
      const path = line.match(/^\s*path (.+) \(offset \d+\)\s*$/);
      if (!path) throw new Error(`invalid LC_RPATH in ${file}: ${line}`);
      slices.at(-1).push(path[1]);
      pending = false;
    }
  }
  if (pending || newSlice || slices.length !== architectures.split('+').length) throw new Error(`incomplete otool output for ${file}`);
  if (names.length) macArchitecture(names.join(' '), architectures, file);
  if (!slices.every((paths) => isDeepStrictEqual(paths, slices[0]))) throw new Error(`per-architecture rpaths differ in ${file}`);
  const paths = slices[0];
  if (targets && (paths.length !== targets.size || !isDeepStrictEqual(new Set(paths), targets))) throw new Error(`unexpected Mac rpaths after editing ${file}`);
  return paths;
}

function portableRpath(path) {
  // Match sibling dependencies before normalizing the engine prefix.
  const dependency = path.match(/\/Plugins\/Marketplace\/(EngineWire[^/]*)\/Binaries\/Mac\/?$/);
  if (dependency) return `@loader_path/../../../${dependency[1]}/Binaries/Mac`;
  // UE writes a deep path into the staging tree, often under /Users/Shared/Epic Games/.
  if (!/^@(?:executable_path\/(?:\.\.\/){6}|loader_path\/(?:\.\.\/){5,})/.test(path)) return path;
  const root = path.lastIndexOf('/Engine/');
  return root < 0 ? path : `@executable_path/../../${path.slice(root + '/Engine/'.length)}`;
}

export function macRpathPlan(rpaths) {
  const targets = new Set();
  const deletes = new Map();
  const rewrites = [];
  for (const path of rpaths) {
    const target = portableRpath(path);
    if (targets.has(target)) deletes.set(path, (deletes.get(path) ?? 0) + 1);
    else if (target !== path) rewrites.push('-rpath', path, target);
    targets.add(target);
  }
  // Delete collisions before rewriting. A repeated spelling can only be deleted once per invocation.
  const commands = [];
  for (const [path, count] of deletes) {
    for (let i = 0; i < count; ++i) (commands[i] ??= []).push('-delete_rpath', path);
  }
  if (rewrites.length) commands.push(rewrites);
  // UnrealEditor-Cmd is in Engine/Binaries/Mac, the editor app three directories deeper.
  const additions = [];
  for (const path of targets) {
    if (!/^@executable_path\/\.\.\/\.\.\/(?:Binaries|Plugins|Source)\//.test(path)) continue;
    const bundle = path.replace('@executable_path/', '@executable_path/../../../');
    if (!targets.has(bundle)) additions.push('-add_rpath', bundle);
    targets.add(bundle);
  }
  if (additions.length) commands.push(additions);
  return { commands, targets };
}

function fixMacRpaths(path, coreArchitectures) {
  const architectures = readMacArchitecture(path, coreArchitectures);
  const inspect = () => execFileSync('otool', ['-arch', 'all', '-l', path], { encoding: 'utf8' });
  const before = inspect();
  const { commands, targets } = macRpathPlan(macRpaths(before, architectures, undefined, path));
  if (!commands.length) return before;
  for (const args of commands) execFileSync('install_name_tool', [...args, path]);
  // arm64 needs a valid signature after any load-command edit.
  execFileSync('codesign', ['--force', '--sign', '-', path]);
  readMacArchitecture(path, architectures);
  const after = inspect();
  macRpaths(after, architectures, targets, path);
  return after;
}

async function main() {
  const [engineDir, ...rest] = process.argv.slice(2);
  if (!engineDir) fail('usage: node scripts/package-plugin.mjs <UnrealEngineDir> [OutputDir] [extra RunUAT args...]');
  const outputArgs = rest.filter((arg) => !arg.startsWith('-'));
  if (outputArgs.length > 1) fail(`unexpected extra output directory argument: ${outputArgs[1]}`);
  const extraArgs = rest.filter((arg) => arg.startsWith('-'));

  const repoRoot = resolve(dirname(fileURLToPath(import.meta.url)), '..');
  const pluginFile = join(repoRoot, 'plugins', PLUGIN, `${PLUGIN}.uplugin`);
  const outputDir = resolve(outputArgs[0] ?? join(repoRoot, 'build'));
  mkdirSync(outputDir, { recursive: true });

  const platform = { win32: 'Win64', darwin: 'Mac', linux: 'Linux' }[process.platform];
  if (!platform) fail(`unsupported platform ${process.platform}`);
  const runUat = join(engineDir, 'Engine', 'Build', 'BatchFiles', process.platform === 'win32' ? 'RunUAT.bat' : 'RunUAT.sh');
  if (!existsSync(runUat)) fail(`RunUAT not found: ${runUat} (the first argument must be the UE installation root)`);

  const versionFile = join(engineDir, 'Engine', 'Build', 'Build.version');
  const ue = existsSync(versionFile) ? readJson(versionFile) : undefined;
  const ueVer = ue ? `${ue.MajorVersion}.${ue.MinorVersion}` : 'unknown';
  const pluginVer = readJson(pluginFile).VersionName;
  const zipPath = join(outputDir, `${PLUGIN}-v${pluginVer}-UE${ueVer}-${platform}.zip`);
  const manifestPath = zipPath.replace(/\.zip$/, '.manifest.json');

  console.log(`Packaging ${PLUGIN} ${pluginVer} for UE ${ueVer} ${platform}\n  engine: ${engineDir}\n  output: ${zipPath}`);
  rmSync(zipPath, { force: true });
  rmSync(manifestPath, { force: true });

  // The layout engine's solver: EngineWire.Build.cs stages these folders with the build, and the plugin fails at run
  // time without them.
  const orTools = TARGETS_FOR[platform];
  await fetchOrTools(orTools).catch((error) => fail(`OR-Tools: ${error.message}`));

  const staging = mkdtempSync(join(process.env.MCP_PACKAGE_STAGING_ROOT ?? tmpdir(), 'mcpab-'));
  // A run that fails exits at once (fail), before the cleanup below: what it built so far stays, which is what a failed
  // build is read from. It is several gigabytes, so the run says where it is.
  process.on('exit', (code) => {
    if (code !== 0 && existsSync(staging)) console.error(`  the staging folder was kept (delete it when done): ${staging}`);
  });
  try {
    const sourceDir = join(staging, 'source', PLUGIN);
    cpSync(join(repoRoot, 'plugins', PLUGIN), sourceDir, { recursive: true });
    const sourcePlugin = join(sourceDir, `${PLUGIN}.uplugin`);
    // PCG ships as an engine plugin from 5.2 on, so the packaged descriptor requires it outright.
    if (ue && (ue.MajorVersion > 5 || (ue.MajorVersion === 5 && ue.MinorVersion >= 2))) {
      const descriptor = readJson(sourcePlugin);
      for (const dependency of descriptor.Plugins ?? []) if (dependency.Name === 'PCG') delete dependency.Optional;
      writeJson(sourcePlugin, descriptor);
    }

    // Without this every staged (writable) source is ejected from the unity blobs.
    // UBT reads UnrealBuildTool_<Category>__<Field>, scoping it to this build only.
    const uatEnv = { ...process.env, UnrealBuildTool_BuildConfiguration__bUseAdaptiveUnityBuild: 'false' };
    let enginePlugins; // read once, for the first bridge
    const buildOne = (name, descriptor, dependencies) => {
      const out = join(staging, 'build', name);
      // Mac BuildPlugin compiles the same rules into both HostProject and plugin
      // assemblies. Keep helper types local to each, not the shipped bridge API.
      const publicRules = new Map();
      if (platform === 'Mac' && name === PLUGIN) {
        for (const { path } of walk(join(sourceDir, 'Source'))) {
          if (!path.endsWith('.Build.cs')) continue;
          const text = readFileSync(path, 'utf8');
          const local = text.replace(/^public static class (EngineWire\w+)/gm, 'internal static class $1');
          if (text !== local) {
            publicRules.set(relative(sourceDir, path), text);
            writeFileSync(path, local);
          }
        }
      }
      run(runUat, ['BuildPlugin', `-Plugin=${descriptor}`, `-Package=${out}`, `-TargetPlatforms=${platform}`, '-Rocket',
        ...dependencies.map((dependency) => `-Dependencies=${dependency}`), ...extraArgs], uatEnv);
      const built = [out, join(out, 'HostProject', 'Plugins', name)].find((dir) => existsSync(join(dir, `${name}.uplugin`)));
      if (!built) fail(`packaged plugin output not found under ${out}`);
      for (const [path, text] of publicRules) writeFileSync(join(built, path), text);
      const builtPlugin = join(built, `${name}.uplugin`);
      if (name !== PLUGIN) enginePlugins ??= new Map(enginePluginFiles(join(engineDir, 'Engine', 'Plugins')));
      writeJson(builtPlugin, name === PLUGIN ? { ...readJson(builtPlugin), Installed: true } : finishBridge(built, name, enginePlugins));
      // UHT skips precompiled modules, so retain generated headers only in the bridge host.
      if (platform === 'Mac') cpSync(built, join(staging, 'host', 'Plugins', name), { recursive: true });
      stripSymbols(built);
      if (platform === 'Mac') {
        // The OR-Tools folders each contain a thin library, even in a universal build.
        for (const { path, isDir } of walk(built)) if (!isDir && path.endsWith('.dylib')) fixMacRpaths(path);
      }
      const shipped = join(staging, 'zip', name);
      cpSync(built, shipped, { recursive: true });
      return shipped;
    };
    const pluginDir = buildOne(PLUGIN, sourcePlugin, []);
    const missing = missingOrTools(pluginDir, orTools);
    if (missing.length > 0) fail(`the built plugin lacks the OR-Tools libraries:\n  ${missing.join('\n  ')}`);

    const pluginsDir = join(repoRoot, 'plugins');
    const bridges = platform === 'Mac' ? buildMacBridges(engineDir, staging, pluginsDir, uatEnv, ue) : bridgePlugins(pluginsDir);
    if (platform !== 'Mac') {
      const buildPluginScript = join(engineDir, 'Engine', 'Source', 'Programs', 'AutomationTool', 'Scripts', 'BuildPluginCommand.Automation.cs');
      const takesDependencies = !existsSync(buildPluginScript) || readFileSync(buildPluginScript, 'utf8').includes('ParseParamValues("Dependencies")');
      const sourceOnly = [];
      // Each bridge's built copy, for the bridges that require it.
      const builtBridges = new Map();
      for (const { name: bridge, needs } of bridgeBuildPlan(join(repoRoot, 'plugins'), bridges)) {
        const bridgeSource = join(staging, 'source', bridge);
        cpSync(join(repoRoot, 'plugins', bridge), bridgeSource, { recursive: true });
        if (takesDependencies) {
          const shipped = buildOne(bridge, join(bridgeSource, `${bridge}.uplugin`),
            [join(pluginDir, `${PLUGIN}.uplugin`), ...needs.map((other) => builtBridges.get(other))]);
          builtBridges.set(bridge, join(shipped, `${bridge}.uplugin`));
        } else {
          for (const dir of ['Binaries', 'Intermediate', 'Saved']) rmSync(join(bridgeSource, dir), { recursive: true, force: true });
          cpSync(bridgeSource, join(staging, 'zip', bridge), { recursive: true });
          sourceOnly.push(bridge);
        }
      }
      if (sourceOnly.length > 0) console.log(`  this engine's BuildPlugin takes no -Dependencies: ${sourceOnly.join(', ')} ship as source`);
    }

    // bsdtar (Windows 10+, macOS) writes zip from the extension; Linux GNU tar cannot. On Windows it is named by its
    // path: from Git Bash the first tar on PATH is GNU tar, which reads "X:\..." as a remote host and writes nothing.
    const tar = process.platform === 'win32' ? join(process.env.SystemRoot ?? 'C:\\Windows', 'System32', 'tar.exe') : 'tar';
    const entries = [PLUGIN, ...bridges];
    const zipResult = process.platform === 'linux'
      ? spawnSync('zip', ['-qr', zipPath, ...entries], { cwd: dirname(pluginDir), stdio: 'inherit' })
      : spawnSync(tar, ['-a', '-c', '-f', zipPath, ...entries], { cwd: dirname(pluginDir), stdio: 'inherit' });
    if (zipResult.status !== 0 || !existsSync(zipPath) || statSync(zipPath).size === 0) fail('failed to create the zip archive');

    const manifest = buildManifest({
      archives: [{ filename: basename(zipPath), sha256: await sha256File(zipPath) }],
      engineTarget: `UE${ueVer}-${platform}`,
      generatedAt: new Date().toISOString(),
      pluginName: PLUGIN,
      ueRoot: engineDir,
      version: pluginVer,
    });
    writeFileSync(manifestPath, serializeManifest(manifest), 'utf8');
  } catch (error) {
    fail(error.message); // keep the staging folder on an inspection or tool failure too
  }
  rmSync(staging, { recursive: true, force: true });
  console.log(`Done.\n  archive:  ${zipPath}\n  manifest: ${manifestPath}\nTo install: unzip into YourProject/Plugins/`);
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) await main();

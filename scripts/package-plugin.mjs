// Package EngineWire as pre-built binaries for Blueprint-only projects.
//
//   node scripts/package-plugin.mjs <UnrealEngineDir> [OutputDir] [extra RunUAT args...]
//
// Fetches the OR-Tools CP-SAT libraries for the platform it builds (scripts/
// fetch-ortools.mjs, each wheel checked against its pinned SHA-256), stages the
// plugin source, builds it with RunUAT BuildPlugin, checks the libraries are in
// the built plugin, marks the output Installed, strips debug symbols, zips it
// and writes a SHA-256 manifest beside the archive. EngineWire's bridge plugins (plugins/EngineWire<Name>, each the
// actions that link one engine plugin) are built the same way against the built
// EngineWire and go in the same archive beside it (one that requires another
// bridge is built after it, against both); an engine whose BuildPlugin
// takes no -Dependencies cannot build them alone, so they go in as source, which
// a C++ project compiles when it enables one.
//
// Windows: BuildPlugin nests HostProject\Plugins\<plugin>\Intermediate\Build\Win64\...
// under the staging dir and UBT refuses paths over 260 characters, so the staging
// root must stay shallow. Point MCP_PACKAGE_STAGING_ROOT at one (e.g. X:\t) when
// the temp dir is itself too deep.

import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { cpSync, createReadStream, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { basename, dirname, join, resolve } from 'node:path';
import { pipeline } from 'node:stream/promises';
import { fileURLToPath } from 'node:url';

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

const readJson = (path) => JSON.parse(readFileSync(path, 'utf8'));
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

function stripSymbols(pluginDir) {
  for (const { path, isDir } of [...walk(pluginDir)]) {
    if (!existsSync(path)) continue;
    if (isDir ? /\.dsym$/i.test(path) : SYMBOL_FILE.test(path)) rmSync(path, { recursive: true, force: true });
  }
  for (const dir of ['Intermediate', 'Saved', '.cache', 'DerivedDataCache']) rmSync(join(pluginDir, dir), { recursive: true, force: true });
  const left = [...walk(pluginDir)].filter(({ path, isDir }) => (isDir ? /\.dsym$/i.test(path) : SYMBOL_FILE.test(path)));
  if (left.length > 0) fail(`debug symbols survived stripping: ${left.map((entry) => entry.path).join(', ')}`);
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
    const buildOne = (name, descriptor, dependencies) => {
      const out = join(staging, 'build', name);
      run(runUat, ['BuildPlugin', `-Plugin=${descriptor}`, `-Package=${out}`, `-TargetPlatforms=${platform}`, '-Rocket',
        ...dependencies.map((dependency) => `-Dependencies=${dependency}`), ...extraArgs], uatEnv);
      const built = [out, join(out, 'HostProject', 'Plugins', name)].find((dir) => existsSync(join(dir, `${name}.uplugin`)));
      if (!built) fail(`packaged plugin output not found under ${out}`);
      const builtPlugin = join(built, `${name}.uplugin`);
      writeJson(builtPlugin, { ...readJson(builtPlugin), Installed: true });
      stripSymbols(built);
      const shipped = join(staging, 'zip', name);
      cpSync(built, shipped, { recursive: true });
      return shipped;
    };
    const pluginDir = buildOne(PLUGIN, sourcePlugin, []);
    const missing = missingOrTools(pluginDir, orTools);
    if (missing.length > 0) fail(`the built plugin lacks the OR-Tools libraries:\n  ${missing.join('\n  ')}`);

    const bridges = bridgePlugins(join(repoRoot, 'plugins'));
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
  } finally {
    rmSync(staging, { recursive: true, force: true });
  }
  console.log(`Done.\n  archive:  ${zipPath}\n  manifest: ${manifestPath}\nTo install: unzip into YourProject/Plugins/`);
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) await main();

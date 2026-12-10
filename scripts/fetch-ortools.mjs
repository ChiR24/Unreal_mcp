// Fetch Google OR-Tools (Apache-2.0), whose CP-SAT solver EngineWire's layout engine calls through its C API.
//
//   node scripts/fetch-ortools.mjs [platform ...]           (npm run ortools:fetch -- [platform ...])
//   node scripts/fetch-ortools.mjs --check [platform ...]   (fails when a platform's library is not in place)
//
// Platforms: linux-x64, linux-arm64, win64-x64, mac-x64, mac-arm64, or "all"; the default is this machine's.
// Each comes from Google's official PyPI wheel of the pinned release, checked against its SHA-256 here, and only the
// native libraries in it are kept, at their wheel paths (ortools/.libs, and on Linux ortools.libs, which some of the
// libraries' RPATHs name), under plugins/EngineWire/Source/ThirdParty/ortools/<Platform>/, with the licence. The
// plugin loads them on first use (Foundation/Solvers/CpSat/McpCpSatLibrary.cpp), and EngineWire.Build.cs stages the
// folders of the platform it builds for. scripts/package-plugin.mjs and the release workflow run this first.

import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, renameSync, rmSync, writeFileSync } from 'node:fs';
import { arch, platform } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { inflateRawSync } from 'node:zlib';

const VERSION = '9.12.4544';
const BASE = 'https://files.pythonhosted.org/packages';
const WHEELS = {
  'linux-x64': ['6a/ae/44031d5cf13d82e9025ff8125705daf6ea9b84fd260f14487a76289e4bd4', 'cp312-cp312-manylinux_2_27_x86_64.manylinux_2_28_x86_64',
    '922121d6f48f8eeb1eb88a8c645ff00b61f60856319314ce2b8f220fab896083'],
  'linux-arm64': ['35/af/59a1d23e038034db124f45948ad4ad4a8ab611fb5fdbb91e6055ede67882', 'cp312-cp312-manylinux_2_27_aarch64.manylinux_2_28_aarch64',
    '5550fe9ee552b7b8ed01cad91d58a68ec0e48cd40dd2779c10b1991429a77058'],
  'win64-x64': ['2b/80/c3bd82d246d7c32176b13504743ce8e8e5e3f0b17fa79bc0747fc4e090bf', 'cp312-cp312-win_amd64',
    '4faee45703acf4d12efbb2d8b6b3da09bfadecf1404ccbe4ea5fad687ed350b2'],
  'mac-x64': ['1e/be/1c441fd1a28380388a6a79269f718ab48d139166eda635df471bd2f17f25', 'cp312-cp312-macosx_10_15_x86_64',
    '16768b19fcb3053f44bd84c460cb978f2a29d74e3a5d9ba06123589feb10af12'],
  'mac-arm64': ['89/77/ba188f8e796d4480e57f58b55cfdb52a7e8e60c85650a5e7819c2d7a3c31', 'cp312-cp312-macosx_11_0_arm64',
    '67fe1b865327745678a24066d826db25a1019aa207ea9017ca01af2cf2145652'],
};
// The folder each lands in, and the library the plugin loads from it, as McpCpSatLibrary.cpp names them.
export const FOLDER = { 'linux-x64': 'Linux-x64', 'linux-arm64': 'Linux-arm64', 'win64-x64': 'Win64-x64', 'mac-x64': 'Mac-x64', 'mac-arm64': 'Mac-arm64' };
const LIBRARY = { 'linux-x64': 'libortools.so.9', 'linux-arm64': 'libortools.so.9', 'win64-x64': 'ortools.dll', 'mac-x64': 'libortools.9.dylib', 'mac-arm64': 'libortools.9.dylib' };
// The platforms whose folders EngineWire.Build.cs stages for each Unreal target platform.
export const TARGETS_FOR = { Win64: ['win64-x64'], Mac: ['mac-arm64', 'mac-x64'], Linux: ['linux-x64'] };

const PLUGIN = resolve(dirname(fileURLToPath(import.meta.url)), '..', 'plugins', 'EngineWire');
const ORTOOLS = join('Source', 'ThirdParty', 'ortools');
const ROOT = join(PLUGIN, ORTOOLS);

/** Each of these platforms whose library is not in pluginDir (the plugin's folder, source or packaged), as "<platform>: <path>". */
export function missingOrTools(pluginDir, targets) {
  return targets.filter((target) => !existsSync(join(pluginDir, ORTOOLS, FOLDER[target], 'ortools', '.libs', LIBRARY[target])))
    .map((target) => `${target}: ${join(pluginDir, ORTOOLS, FOLDER[target], 'ortools', '.libs', LIBRARY[target])}`);
}

function host() {
  const os = { linux: 'linux', win32: 'win64', darwin: 'mac' }[platform()];
  const cpu = { x64: 'x64', arm64: 'arm64' }[arch()];
  if (!os || !cpu) throw new Error(`no OR-Tools build for ${platform()} ${arch()}`);
  return `${os}-${cpu}`;
}

// The entries of a zip archive (stored or deflated, no ZIP64: a wheel is far below 4 GB), read from its central directory.
export function* zipEntries(zip) {
  let eocd = zip.length - 22;
  while (eocd >= 0 && zip.readUInt32LE(eocd) !== 0x06054b50) eocd -= 1;
  if (eocd < 0) throw new Error('not a zip archive');
  const count = zip.readUInt16LE(eocd + 10);
  let at = zip.readUInt32LE(eocd + 16);
  for (let i = 0; i < count; i += 1) {
    if (zip.readUInt32LE(at) !== 0x02014b50) throw new Error('bad zip central directory');
    const method = zip.readUInt16LE(at + 10);
    const packed = zip.readUInt32LE(at + 20);
    const size = zip.readUInt32LE(at + 24);
    const nameLength = zip.readUInt16LE(at + 28);
    const skip = nameLength + zip.readUInt16LE(at + 30) + zip.readUInt16LE(at + 32);
    const local = zip.readUInt32LE(at + 42);
    const name = zip.toString('utf8', at + 46, at + 46 + nameLength);
    at += 46 + skip;
    yield {
      name,
      read() {
        const start = local + 30 + zip.readUInt16LE(local + 26) + zip.readUInt16LE(local + 28);
        const body = zip.subarray(start, start + packed);
        const data = method === 0 ? body : method === 8 ? inflateRawSync(body) : null;
        if (!data || data.length !== size) throw new Error(`cannot unpack ${name} (method ${method})`);
        return data;
      },
    };
  }
}

/**
 * The whole body at url, fetched up to `attempts` times. A connection that fails or is closed part way through the
 * body (fetch's "terminated"), a 5xx or a 429 is tried again after a pause that grows with each attempt; any other
 * HTTP status is final. The caller checks what arrives against its pinned SHA-256.
 */
export async function download(url, file, { attempts = 4, pauseMs = 3000 } = {}) {
  for (let attempt = 1; ; attempt += 1) {
    let retry = true;
    try {
      const response = await fetch(url);
      if (!response.ok) {
        retry = response.status >= 500 || response.status === 429;
        throw new Error(`HTTP ${response.status}`);
      }
      return Buffer.from(await response.arrayBuffer());
    } catch (error) {
      if (!retry || attempt >= attempts) {
        throw new Error(`${file}: ${error.message}${attempt > 1 ? ` (attempt ${attempt} of ${attempts})` : ''}`);
      }
      console.warn(`${file}: ${error.message}; trying again (attempt ${attempt + 1} of ${attempts})`);
      await new Promise((resolveAfter) => setTimeout(resolveAfter, pauseMs * attempt));
    }
  }
}

async function fetchOne(target) {
  const [path, tag, sha256] = WHEELS[target];
  const file = `ortools-${VERSION}-${tag}.whl`;
  const zip = await download(`${BASE}/${path}/${file}`, file);
  const digest = createHash('sha256').update(zip).digest('hex');
  if (digest !== sha256) throw new Error(`${file}: SHA-256 ${digest}, expected ${sha256}`);
  const out = join(ROOT, FOLDER[target]);
  // Unpacked beside the folder and swapped in only when complete: a failure part way left no library at all.
  const staging = `${out}.partial`;
  rmSync(staging, { recursive: true, force: true });
  mkdirSync(staging, { recursive: true });
  let libraries = 0;
  for (const entry of zipEntries(zip)) {
    const library = /^(ortools\/\.libs|ortools\.libs)\/([^/]+)$/.exec(entry.name);
    const licence = /^ortools-[^/]+\.dist-info\/(?:licenses\/)?(LICENSE[^/]*)$/.exec(entry.name);
    const [folder, name] = library ? [library[1], library[2]] : licence ? ['.', licence[1]] : [];
    if (!name) continue;
    // Names come from the archive: only a plain file name is written into a known folder, never a path.
    if (name.startsWith('.') || /[\\/:]/.test(name)) throw new Error(`${file}: refusing entry ${entry.name}`);
    mkdirSync(join(staging, folder), { recursive: true });
    writeFileSync(join(staging, folder, name), entry.read(), { mode: 0o755 });
    libraries += library ? 1 : 0;
  }
  if (libraries === 0) {
    rmSync(staging, { recursive: true, force: true });
    throw new Error(`${file}: no ${LIBRARY[target]} under ortools/.libs`);
  }
  writeFileSync(join(staging, 'VERSION'), `${VERSION} ${file} ${sha256}\n`);
  rmSync(out, { recursive: true, force: true });
  renameSync(staging, out);
  if (missingOrTools(PLUGIN, [target]).length > 0) throw new Error(`${file}: no ${LIBRARY[target]} under ortools/.libs`);
  console.log(`${target}: ${libraries} libraries in ${out}`);
}

/** The platforms named (or "all"), checked; none named is this machine's. */
export function resolveTargets(args) {
  const targets = args.length === 0 ? [host()] : args.includes('all') ? Object.keys(WHEELS) : args;
  for (const target of targets) {
    if (!WHEELS[target]) throw new Error(`unknown platform ${target} (one of ${Object.keys(WHEELS).join(', ')}, all)`);
  }
  return targets;
}

/** Fetches and checks each platform's pinned wheel into the plugin's ThirdParty folder. */
export async function fetchOrTools(targets) {
  for (const target of targets) await fetchOne(target);
}

async function main(args) {
  const check = args.includes('--check');
  const targets = resolveTargets(args.filter((arg) => arg !== '--check'));
  if (!check) {
    await fetchOrTools(targets);
    return;
  }
  const missing = missingOrTools(PLUGIN, targets);
  if (missing.length > 0) throw new Error(`OR-Tools is not in place (run node scripts/fetch-ortools.mjs):\n  ${missing.join('\n  ')}`);
  console.log(`OR-Tools in place for ${targets.join(', ')}`);
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main(process.argv.slice(2)).catch((error) => {
    console.error(`ERROR: ${error.message}`);
    process.exit(1);
  });
}

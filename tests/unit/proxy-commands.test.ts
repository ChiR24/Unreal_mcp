// The proxy's one-shot commands: `init` writes a client's MCP config, `doctor` checks what the proxy needs; and how the
// proxy finds the editor from Saved/MCP/endpoint.json. Real files in a temp folder; the doctor's editor check is only
// run against a port nothing listens on (a live editor is checked by hand).
import { spawnSync } from 'node:child_process';
import { chmodSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, symlinkSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { PassThrough } from 'node:stream';
import { join } from 'node:path';

import { afterEach, beforeEach, describe, expect, it } from 'vitest';

import { PACKAGE } from '../../src/constants.js';
import { doctorLines, nodeLine } from '../../src/proxy/doctor.js';
import { chooseEndpoint, DEFAULT_UPSTREAM, editorState, notConnectedText, orderInflight, probePid, reportBehind, startedBeforeBoot,
  type EndpointFile } from '../../src/proxy/endpoint.js';
import { type InitResult, launch, mergeJson, runInit, tomlBlock } from '../../src/proxy/init.js';
import { sendsTokenTo, startNativeProxy } from '../../src/proxy/native-proxy.js';

let folder = '';
beforeEach(() => { folder = mkdtempSync(join(tmpdir(), 'ew-init-')); });
afterEach(() => { rmSync(folder, { recursive: true, force: true }); });

const env = {};
const read = (file: string): Record<string, Record<string, unknown>> => JSON.parse(readFileSync(file, 'utf8'));

describe('init', () => {
  it('shows the entry and writes nothing without --write', () => {
    const result = runInit(['claude', '--project', '/games/demo'], { cwd: folder, env, platform: 'linux' });
    expect(result.ok).toBe(true);
    expect(result.written).toBe(false);
    expect(JSON.parse(result.content).mcpServers['unreal-engine']).toEqual({ command: 'npx', args: ['-y', PACKAGE.name],
      env: { UE_PROJECT_PATH: '/games/demo' } });
    expect(() => readFileSync(join(folder, '.mcp.json'))).toThrow();
  });

  it('keeps the other servers and replaces its own entry', () => {
    const file = join(folder, '.vscode', 'mcp.json');
    mkdirSync(join(folder, '.vscode'));
    // longer than what is written over it, so nothing of it may be left at the end
    writeFileSync(file, `\uFEFF{"inputs": [],${' '.repeat(999)}"servers": {"other": {"command": "x"}, "unreal-engine": {"command": "old"}}}`);
    expect(runInit(['vscode', '--write'], { cwd: folder, env, platform: 'win32' }).written).toBe(true);
    const config = read(file);
    expect(config.inputs).toEqual([]);
    expect(config.servers.other).toEqual({ command: 'x' });
    expect(config.servers['unreal-engine']).toEqual({ type: 'stdio', command: 'cmd', args: ['/c', 'npx', '-y', PACKAGE.name] });
    expect(readFileSync(file, 'utf8').endsWith('}\n')).toBe(true);
  });

  // root writes a read-only file
  it.skipIf(process.getuid?.() === 0)('leaves a config it may not write as it is, showing what it should hold', () => {
    const file = join(folder, '.mcp.json');
    const held = '{"mcpServers": {"other": {"command": "x"}}}';
    writeFileSync(file, held);
    chmodSync(file, 0o444);
    try {
      const refused = runInit(['claude', '--write'], { cwd: folder, env, platform: 'linux' });
      expect(refused).toMatchObject({ ok: false, written: false, file });
      expect(refused.message).toContain('could not be written');
      expect(Object.keys(JSON.parse(refused.content).mcpServers)).toEqual(['other', 'unreal-engine']);
      expect(readFileSync(file, 'utf8')).toBe(held);
    } finally { chmodSync(file, 0o666); }
  });

  // prlimit (Linux) stops a file growing at a size, as a full disk does: some of the new text goes in, then no more.
  it.skipIf(spawnSync('prlimit', ['--version']).status !== 0)('puts back what a config held when the new text does not all fit', () => {
    const file = join(folder, '.mcp.json');
    const limit = (...options: string[]) => spawnSync('prlimit', [`--pid=${process.pid}`, ...options], { encoding: 'utf8' });
    const before = limit('--fsize', '--noheadings', '--output=SOFT').stdout.trim();
    const writeOver = (held: string, room: number): InitResult => {
      writeFileSync(file, held);
      expect(limit(`--fsize=${Buffer.byteLength(held) + room}:`).status).toBe(0);
      let result: InitResult;
      let lifted: number | null;
      try { result = runInit(['claude', '--write'], { cwd: folder, env, platform: 'linux' }); } finally { lifted = limit(`--fsize=${before}:`).status; }
      expect(lifted).toBe(0);
      return result;
    };
    const held = JSON.stringify({ mcpServers: { other: { command: 'x'.repeat(500) } } });
    const result = writeOver(held, 10);
    expect(result).toMatchObject({ ok: false, written: false });
    expect(result.message).toContain('EFBIG');
    expect(readFileSync(file, 'utf8')).toBe(held);
    // a new text that is shorter needs no room at all, letters of two bytes included
    expect(writeOver(`{"mcpServers": {${' '.repeat(900)}"other": {"command": "${'\u00e9'.repeat(500)}"}}}`, 0).written).toBe(true);
  });

  it.skipIf(process.platform === 'win32')('writes through a linked config, which stays a link', () => {
    writeFileSync(join(folder, 'mine.json'), '{}');
    symlinkSync(join(folder, 'mine.json'), join(folder, '.mcp.json'));
    expect(runInit(['claude', '--write'], { cwd: folder, env, platform: 'linux' }).written).toBe(true);
    expect(lstatSync(join(folder, '.mcp.json')).isSymbolicLink()).toBe(true);
    expect(read(join(folder, 'mine.json')).mcpServers['unreal-engine']).toEqual({ command: 'npx', args: ['-y', PACKAGE.name] });
  });

  it('makes the config and its folder when there is none', () => {
    expect(runInit(['cursor', '--write'], { cwd: folder, env, platform: 'linux' }).written).toBe(true);
    expect(read(join(folder, '.cursor', 'mcp.json')).mcpServers['unreal-engine']).toEqual({ command: 'npx', args: ['-y', PACKAGE.name] });
  });

  it('leaves a config it cannot read alone, saying why and showing the entry to add by hand', () => {
    mkdirSync(join(folder, '.mcp.json')); // a folder: reading it fails, and not because it is missing
    const result = runInit(['claude', '--write'], { cwd: folder, env, platform: 'linux' });
    expect(result).toMatchObject({ ok: false, written: false, file: join(folder, '.mcp.json') });
    expect(result.message).toContain('could not be read (EISDIR');
    expect(JSON.parse(result.content).mcpServers['unreal-engine']).toEqual({ command: 'npx', args: ['-y', PACKAGE.name] });
  });

  it('finds the project from a .uproject in the current folder, else says it left it out', () => {
    expect(runInit(['cursor'], { cwd: folder, env, platform: 'linux' }).message).toContain('UE_PROJECT_PATH is left out');
    writeFileSync(join(folder, 'Demo.uproject'), '{}');
    const entry = JSON.parse(runInit(['cursor'], { cwd: folder, env, platform: 'linux' }).content).mcpServers['unreal-engine'];
    expect(entry.env.UE_PROJECT_PATH).toBe(folder.replace(/\\/gu, '/'));
  });

  it('refuses a config it cannot read as JSON, and an unknown client', () => {
    writeFileSync(join(folder, '.mcp.json'), '{ // a comment\n}');
    expect(runInit(['claude', '--write'], { cwd: folder, env }).ok).toBe(false);
    expect(readFileSync(join(folder, '.mcp.json'), 'utf8')).toBe('{ // a comment\n}');
    expect(() => mergeJson('{"mcpServers": []}', { file: '', key: 'mcpServers' }, {})).toThrow();
    expect(runInit(['zed'], { cwd: folder, env }).message).toMatch(/^usage: .* init <claude\|cursor\|vscode\|gemini\|codex>/u);
  });

  it('appends a Codex section in the home config once, and leaves one already there alone', () => {
    const file = join(folder, '.codex', 'config.toml');
    mkdirSync(join(folder, '.codex'));
    writeFileSync(file, 'model = "x"\n');
    expect(runInit(['codex', '--project', '/games/demo', '--write'], { cwd: folder, home: folder, env, platform: 'linux' }).ok).toBe(true);
    expect(readFileSync(file, 'utf8')).toBe(`model = "x"\n\n${tomlBlock('/games/demo', 'linux')}`);
    expect(runInit(['codex', '--write'], { cwd: folder, home: folder, env, platform: 'linux' }).ok).toBe(false);
    writeFileSync(file, '[mcp_servers."unreal-engine".env]\nUE_PROJECT_PATH = "/x"\n');
    expect(runInit(['codex', '--write'], { cwd: folder, home: folder, env, platform: 'linux' }).ok).toBe(false);
    expect(readFileSync(file, 'utf8')).toBe('[mcp_servers."unreal-engine".env]\nUE_PROJECT_PATH = "/x"\n');
    expect(tomlBlock('/games/demo', 'win32')).toBe(`[mcp_servers.unreal-engine]\ncommand = "cmd"\nargs = ["/c", "npx", "-y", "${PACKAGE.name}"]\n`
      + '\n[mcp_servers.unreal-engine.env]\nUE_PROJECT_PATH = "/games/demo"\n');
  });

  // A table appended to any of the first kind gives a file no TOML parser loads; the second kind only looks like it.
  it('leaves a Codex config alone when it holds the server in any spelling, or an mcp_servers no table can add to', () => {
    const file = join(folder, '.codex', 'config.toml');
    mkdirSync(join(folder, '.codex'));
    const init = (text: string): boolean => {
      writeFileSync(file, text);
      return runInit(['codex', '--write'], { cwd: folder, home: folder, env, platform: 'linux' }).ok;
    };
    for (const taken of ["[mcp_servers.'unreal-engine']", '[ "mcp_servers" . unreal-engine . env ]', '\uFEFF[mcp_servers.unreal-engine]',
      '[mcp_servers]\nunreal-engine = { command = "npx" }', '[mcp_servers]\r\nunreal-engine.command = "npx"',
      'mcp_servers.unreal-engine.command = "npx"', 'mcp_servers = { other = { command = "x" } }',
      // a header inside a string or a list changes no table, and quotes inside a string open none
      '[mcp_servers]\nnote = """\n[other]\n"""\nunreal-engine = { command = "npx" }', 'a = \'"""\'\n[mcp_servers.unreal-engine] # \'\'\'\nb = \'"""\'',
      '[mcp_servers]\nother = { list = [ """x"""", ["y"],\n  ["z"]\n] }\nunreal-engine = { command = "npx" }', '[mcp_servers."unreal\\u002Dengine"]']) {
      expect(init(taken), taken).toBe(false);
      expect(readFileSync(file, 'utf8')).toBe(taken);
    }
    for (const free of ['[mcp_servers.unreal-engine2]', '# [mcp_servers.unreal-engine]', '[projects."/home/me/unreal-engine"]',
      '[mcp_servers]\nother = { command = "unreal-engine" }', 'mcp_servers.other.command = "x"',
      // the name in another table, in none, in a string, or as one quoted key is not the server, nor is one spelled nearly so
      '"mcp servers" = {}', '["mcp.servers".unreal-engine]', '[unreal-engine]', 'unreal-engine = "x"', '[mcp_servers]\n[features]\nunreal-engine = true', '[profiles.work]\nmcp_servers = { other = { command = "x" } }',
      'developer_instructions = """\nmcp_servers = {}\n[mcp_servers.unreal-engine]\n"""', '["mcp_servers.unreal-engine"]', 'a = [\n  ["mcp_servers"]\n]\nunreal-engine = 1']) {
      expect(init(free), free).toBe(true);
      expect(readFileSync(file, 'utf8')).toBe(`${free}\n\n${tomlBlock(undefined, 'linux')}`);
    }
  });

  it('answers with the usage and writes nothing for --project without a folder, or an unknown option', () => {
    for (const argv of [['claude', '--project', '--write'], ['claude', '--write', '--project'], ['claude', '--write', '--projet', '/x']]) {
      const result = runInit(argv, { cwd: folder, env, platform: 'linux' });
      expect(result, argv.join(' ')).toMatchObject({ ok: false, written: false });
      expect(result.message).toMatch(/'--proje.*\n?.*usage: /su);
    }
    expect(readdirSync(folder)).toEqual([]);
    const project = (argument: string): unknown => JSON.parse(runInit(['claude', argument], { cwd: folder,
      env: { UE_PROJECT_PATH: '/games/env' }, platform: 'linux' }).content).mcpServers['unreal-engine'].env.UE_PROJECT_PATH;
    expect([project('--project=/games/demo'), project('--project=')]).toEqual(['/games/demo', '/games/env']); // an empty one is none
  });

  it('starts npx through cmd only on Windows', () => {
    expect(launch('win32').command).toBe('cmd');
    expect(launch('darwin')).toEqual({ command: 'npx', args: ['-y', PACKAGE.name] });
  });
});

describe('doctor', () => {
  it('holds Node to the package floor', () => {
    expect(nodeLine('20.19.0').level).toBe('ok');
    expect(nodeLine('22.1.0').level).toBe('ok');
    expect(nodeLine('20.18.3').level).toBe('FAIL');
    expect(nodeLine('18.20.0').level).toBe('FAIL');
  });

  // HTTP carries the token in clear text, so the proxy and doctor send it to this machine only unless the user opts in.
  it('sends the token to a loopback upstream only, unless UNREAL_MCP_ALLOW_REMOTE_TOKEN is 1', () => {
    const before = process.env.UNREAL_MCP_ALLOW_REMOTE_TOKEN;
    delete process.env.UNREAL_MCP_ALLOW_REMOTE_TOKEN;
    try {
      expect(['http://127.0.0.1:3000/mcp', 'http://localhost:3000/mcp', 'http://[::1]:3000/mcp'].map((url) => sendsTokenTo(url)))
        .toEqual([true, true, true]);
      expect(sendsTokenTo('http://192.168.1.20:3000/mcp')).toBe(false);
      expect(sendsTokenTo('http://127.0.0.1.example.com:3000/mcp')).toBe(false);
      process.env.UNREAL_MCP_ALLOW_REMOTE_TOKEN = '1';
      expect(sendsTokenTo('http://192.168.1.20:3000/mcp')).toBe(true);
    } finally {
      if (before === undefined) delete process.env.UNREAL_MCP_ALLOW_REMOTE_TOKEN;
      else process.env.UNREAL_MCP_ALLOW_REMOTE_TOKEN = before;
    }
  });

  it('fails when nothing answers, and never prints the token, at an explicit URL', async () => {
    const before = process.env.MCP_AUTOMATION_CAPABILITY_TOKEN;
    process.env.MCP_AUTOMATION_CAPABILITY_TOKEN = 'a'.repeat(64);
    try {
      const lines = await doctorLines('http://127.0.0.1:1/mcp');
      expect(lines.map((line) => line.level)).toEqual(['ok', 'ok', 'FAIL']);
      expect(JSON.stringify(lines)).not.toContain('a'.repeat(64));
    } finally {
      if (before === undefined) delete process.env.MCP_AUTOMATION_CAPABILITY_TOKEN;
      else process.env.MCP_AUTOMATION_CAPABILITY_TOKEN = before;
    }
  });
});

// The formats the plugin writes under Saved/MCP (the plugin side follows these fixtures).
const mcpFile = (name: string, value: unknown): void => {
  mkdirSync(join(folder, 'Saved', 'MCP'), { recursive: true });
  writeFileSync(join(folder, 'Saved', 'MCP', name), JSON.stringify(value));
};
const crashFolder = (name: string, pid: number, type: string, message: string): void => {
  mkdirSync(join(folder, 'Saved', 'Crashes', name), { recursive: true });
  writeFileSync(join(folder, 'Saved', 'Crashes', name, 'CrashContext.runtime-xml'), '<?xml version="1.0" encoding="UTF-8"?>\n'
    + `<FGenericCrashContext><RuntimeProperties><ProcessId>${pid}</ProcessId><CrashType>${type}</CrashType>`
    + `<ErrorMessage>${message}</ErrorMessage><TimeOfCrash>638990000000000000</TimeOfCrash>`
    + '<EngineVersion>5.8.0-0+UE5</EngineVersion></RuntimeProperties></FGenericCrashContext>');
};
/** The pid of a real process that has exited. */
const deadPid = (): number => {
  const child = spawnSync(process.execPath, ['-e', '']);
  if (!child.pid) throw new Error('no child pid');
  return child.pid;
};
const listening = (pid: number, port = 3123): EndpointFile => ({ pid, port, state: 'listening', pluginVersion: '0.6.1',
  startedAtUtc: new Date().toISOString() });

describe('endpoint discovery', () => {
  it('reads a file written before the machine last booted as stale, whatever its pid answers now', () => {
    const now = Date.parse('2026-11-20T12:00:00Z');
    const file = { ...listening(process.pid), startedAtUtc: '2026-11-19T10:00:00Z' };
    expect(startedBeforeBoot(file, now, 3600)).toBe(true);
    expect(startedBeforeBoot(file, now, 3 * 86400)).toBe(false);
    expect(startedBeforeBoot({ ...file, startedAtUtc: undefined }, now, 3600)).toBe(false);
    mcpFile('endpoint.json', { ...listening(process.pid), startedAtUtc: '2000-01-01T00:00:00Z' });
    const stale = chooseEndpoint(undefined, folder, () => 'alive');
    expect(stale.upstream).toBeUndefined();
    expect(stale.state).toBe('editor_terminated_unknown');
  });

  it('keeps the old default without a file, and an explicit URL turns discovery off', () => {
    expect(chooseEndpoint(undefined, undefined)).toEqual({ upstream: DEFAULT_UPSTREAM, port: '3000', inflight: [] });
    expect(chooseEndpoint(undefined, folder).upstream).toBe('http://127.0.0.1:3000/mcp');
    mcpFile('endpoint.json', listening(process.pid));
    expect(chooseEndpoint('http://127.0.0.1:1/mcp', folder)).toEqual({ upstream: 'http://127.0.0.1:1/mcp', port: '1', inflight: [] });
  });

  it('follows a listening editor to its port, and reads a malformed file as no file', () => {
    mcpFile('endpoint.json', listening(process.pid, 3123));
    const found = chooseEndpoint(undefined, folder);
    expect(found).toMatchObject({ upstream: 'http://127.0.0.1:3123/mcp', port: '3123' });
    expect(found.state).toBeUndefined();
    for (const bad of [{ ...listening(process.pid), port: 70000 }, { ...listening(process.pid), state: 'starting' }, { port: 3123 }]) {
      mcpFile('endpoint.json', bad);
      expect(chooseEndpoint(undefined, folder).upstream).toBe(DEFAULT_UPSTREAM);
    }
  });

  it('gives no upstream for a closed editor or a dead pid, and tells crashed from ended', () => {
    mcpFile('endpoint.json', { ...listening(process.pid), state: 'closed_cleanly' });
    const closed = chooseEndpoint(undefined, folder);
    expect(closed).toMatchObject({ port: '3123', state: 'editor_closed' });
    expect(closed.upstream).toBeUndefined();
    const pid = deadPid();
    expect(probePid(pid)).toBe('dead');
    expect(probePid(process.pid)).toBe('alive');
    mcpFile('endpoint.json', listening(pid));
    mcpFile('inflight.json', { entries: [
      { requestId: 'a', capability: 'control_actor.spawn', targetsDigest: 'x', phase: 'dispatch', startedAtUtc: '2026-11-19T10:01:00Z', pid },
      { requestId: 'b', capability: 'control_editor.play', phase: 'dispatch', pid: pid + 1 }] });
    crashFolder('UECC-ensure', pid, 'Ensure', 'an ensure');
    const ended = chooseEndpoint(undefined, folder);
    expect(ended.state).toBe('editor_terminated_unknown');
    expect(ended.upstream).toBeUndefined();
    expect(ended.inflight.map((entry) => entry.capability)).toEqual(['control_actor.spawn']);
    crashFolder('UECC-crash', pid, 'Crash', 'Assertion failed: x &amp; y');
    expect(chooseEndpoint(undefined, folder)).toMatchObject({ state: 'editor_crashed',
      crash: { processId: pid, crashType: 'Crash', errorMessage: 'Assertion failed: x & y' } });
    mcpFile('last-crash.json', { processId: pid, crashType: 'Assert', errorMessage: 'from the next start', timeOfCrash: 't',
      engineVersion: '5.8', inflight: [{ capability: 'manage_level.load', phase: 'dispatch' }] });
    expect(chooseEndpoint(undefined, folder).crash).toMatchObject({ crashType: 'Assert', inflight: [{ capability: 'manage_level.load' }] });
  });

  it('counts EPERM as a live process and decides only from the probe it is given', () => {
    expect(editorState(listening(1), 'eperm')).toBeUndefined();
    expect(editorState(listening(1), 'alive')).toBeUndefined();
    expect(editorState(listening(1), 'dead')).toBe('editor_terminated_unknown');
    expect(editorState(listening(1), 'dead', { processId: 1, crashType: 'Ensure' })).toBe('editor_terminated_unknown');
    // last-crash.json without a crash type: the next start found the calls but no crash report.
    expect(editorState(listening(1), 'dead', { processId: 1, inflight: [] })).toBe('editor_terminated_unknown');
    expect(editorState(listening(1), 'dead', { processId: 1, crashType: 'Crash' })).toBe('editor_crashed');
    expect(editorState({ ...listening(1), state: 'closed_cleanly' }, 'alive')).toBe('editor_closed');
    mcpFile('endpoint.json', listening(4242));
    expect(chooseEndpoint(undefined, folder, () => 'eperm').upstream).toBe('http://127.0.0.1:3123/mcp');
  });

  it('names the dispatch call first, the newest start on a tie, latent calls after', () => {
    expect(orderInflight([
      { capability: 'late', phase: 'latent', startedAtUtc: '2026-11-19T10:05:00Z' },
      { capability: 'old', phase: 'dispatch', startedAtUtc: '2026-11-19T10:00:00Z' },
      { capability: 'new', phase: 'dispatch', startedAtUtc: '2026-11-19T10:02:00Z' }]).map((entry) => entry.capability))
      .toEqual(['new', 'old', 'late']);
  });

  it('doctor sends nothing to a closed or stale endpoint file and says what it reports', async () => {
    const saved = { url: process.env.UNREAL_MCP_URL, project: process.env.UE_PROJECT_PATH };
    delete process.env.UNREAL_MCP_URL;
    process.env.UE_PROJECT_PATH = folder;
    try {
      mcpFile('endpoint.json', listening(deadPid()));
      const stale = await doctorLines();
      expect(stale.at(-1)?.level).toBe('FAIL');
      expect(stale.at(-1)?.text).toMatch(/^Stale endpoint file: Saved\/MCP\/endpoint.json says the editor \(pid \d+\) listened on port 3123/u);
      expect(stale.at(-1)?.text).toContain('Nothing was sent');
      expect(stale.map((line) => line.text).join('\n')).not.toContain('Nothing answers');
      mcpFile('endpoint.json', { ...listening(process.pid), state: 'closed_cleanly' });
      expect((await doctorLines()).at(-1)?.text).toMatch(/^Saved\/MCP\/endpoint.json says the editor closed \(pid \d+, port 3123\)/u);
    } finally {
      if (saved.url === undefined) delete process.env.UNREAL_MCP_URL;
      else process.env.UNREAL_MCP_URL = saved.url;
      if (saved.project === undefined) delete process.env.UE_PROJECT_PATH;
      else process.env.UE_PROJECT_PATH = saved.project;
    }
  });

  it('keeps the old NOT_CONNECTED text without a file, and says what the file reports with one', () => {
    expect(notConnectedText(chooseEndpoint('http://127.0.0.1:1/mcp', undefined))).toBe('NOT_CONNECTED: the Unreal Editor is '
      + 'not running (nothing answers at http://127.0.0.1:1/mcp). Start the editor and call again; this server stays '
      + 'connected, no reconnect is needed. If the editor is running, turn on Project Settings > EngineWire > Enable '
      + 'Native MCP Server and restart it.');
    const file = listening(7);
    const texts = [
      notConnectedText({ port: '3123', file, state: 'editor_closed', inflight: [] }),
      notConnectedText({ port: '3123', file, state: 'editor_terminated_unknown', inflight: [{ capability: 'a.b', phase: 'latent' }] }),
      notConnectedText({ port: '3123', file, state: 'editor_crashed', inflight: [],
        crash: { processId: 7, crashType: 'Crash', errorMessage: 'line one\nline two', inflight: [{ capability: 'c.d', phase: 'dispatch' }] } }),
      notConnectedText({ upstream: 'http://127.0.0.1:3123/mcp', port: '3123', file, inflight: [] })];
    for (const text of texts) {
      expect(text.startsWith('NOT_CONNECTED: Start the editor and call again')).toBe(true);
      expect(text).toContain('delete Saved/MCP/endpoint.json or set UNREAL_MCP_URL');
    }
    expect(texts[0]).toContain('says the editor closed (pid 7, port 3123)');
    expect(texts[1]).toContain('It was waiting on a.b');
    expect(texts[2]).toContain('The editor crashed (pid 7, Crash: line one\\u000aline two). It was running c.d');
    expect(texts[3]).toContain('listens on port 3123, but nothing answers there');
  });

  // An explicit URL turned the files off altogether: an editor that crashed under one answered only "not running".
  it('tells why an explicit upstream does not answer from the files about its port, and still sends there', () => {
    const pid = deadPid();
    mcpFile('endpoint.json', listening(pid));
    mcpFile('inflight.json', { entries: [{ requestId: 'a', capability: 'system_control.execute_python', phase: 'dispatch', pid }] });
    crashFolder('UECC-crash', pid, 'Crash', 'EXCEPTION_ACCESS_VIOLATION');
    const explicit = 'http://127.0.0.1:3123/mcp';
    expect(chooseEndpoint(explicit, folder)).toEqual({ upstream: explicit, port: '3123', inflight: [] });
    const behind = reportBehind(explicit, folder);
    expect(behind).toMatchObject({ upstream: explicit, explicit: true, state: 'editor_crashed', crash: { crashType: 'Crash' } });
    const text = notConnectedText(behind ?? chooseEndpoint(explicit, folder));
    expect(text.startsWith('NOT_CONNECTED: Start the editor and call again')).toBe(true);
    expect(text).toContain(`The editor crashed (pid ${pid}, Crash: EXCEPTION_ACCESS_VIOLATION`);
    expect(text).toContain('It was running system_control.execute_python');
    expect(text).toContain('(nothing answers at http://127.0.0.1:3123/mcp)');
    expect(text).not.toContain('set UNREAL_MCP_URL');
    // Files about another port, another machine's URL, or no project folder say nothing of this upstream.
    expect(reportBehind('http://127.0.0.1:3999/mcp', folder)).toBeUndefined();
    expect(reportBehind('http://10.0.0.5:3123/mcp', folder)).toBeUndefined();
    expect(reportBehind(explicit, undefined)).toBeUndefined();
    expect(reportBehind('not a url', folder)).toBeUndefined();
    // An editor that still runs with its listener off is told as that, not as gone.
    mcpFile('endpoint.json', listening(process.pid));
    expect(notConnectedText(reportBehind(explicit, folder) ?? chooseEndpoint(explicit, folder))).toContain('listens on port 3123, but nothing answers there');
  });
});

describe('cold cache', () => {
  it('answers initialize at once with the proxy note when the editor is down and nothing is cached', async () => {
    const input = new PassThrough();
    const output = new PassThrough();
    const cacheFile = join(folder, 'proxy-cold.json');
    const proxy = startNativeProxy({ upstream: 'http://127.0.0.1:1/mcp', cacheFile, input, output, token: async () => undefined });
    const started = Date.now();
    const reply = new Promise<string>((done) => { output.once('data', (chunk: Buffer) => done(chunk.toString())); });
    input.write(`${JSON.stringify({ jsonrpc: '2.0', id: 1, method: 'initialize', params: { protocolVersion: '2025-06-18', capabilities: {} } })}
`);
    const result = JSON.parse(await reply) as { result: { instructions: string } };
    proxy.close();
    expect(result.result.instructions).toContain('reached through the unreal-engine-mcp-server proxy');
    expect(Date.now() - started).toBeLessThan(2500); // a refused connection does not wait out the 3 s
  });
});

// A client settles on one protocol as it starts: sent to initialize because the editor was not up yet, it kept the older
// one for as long as it ran, and had to fetch the result of every long call by hand.
describe('a 2026-07-28 client that starts before the editor', () => {
  const discover = { resultType: 'complete', supportedVersions: ['2026-07-28'], ttlMs: 3600000, cacheScope: 'public',
    capabilities: { tools: {}, extensions: { 'io.modelcontextprotocol/tasks': {} } }, instructions: 'from the editor' };
  const ask = async (cache: object, method: string): Promise<{ result?: Record<string, unknown>; error?: { message: string } }> => {
    const cacheFile = join(folder, 'proxy-early.json');
    writeFileSync(cacheFile, JSON.stringify(cache));
    const input = new PassThrough();
    const output = new PassThrough();
    const proxy = startNativeProxy({ upstream: 'http://127.0.0.1:1/mcp', cacheFile, input, output, token: async () => undefined });
    const reply = new Promise<string>((done) => { output.once('data', (chunk: Buffer) => done(chunk.toString())); });
    input.write(`${JSON.stringify({ jsonrpc: '2.0', id: 1, method, params: { _meta: { 'io.modelcontextprotocol/protocolVersion': '2026-07-28' } } })}\n`);
    try { return JSON.parse(await reply); } finally { await proxy.close(); }
  };

  it('gets the answer the last editor gave to server/discover, and an error where none is kept', async () => {
    expect((await ask({ discover }, 'server/discover')).result).toEqual(discover);
    expect((await ask({ tools: [] }, 'server/discover')).error?.message).toContain('NOT_CONNECTED');
  });

  it('is listed the tools of the last editor as stale at once, so it asks again', async () => {
    const tools = [{ name: 'unreal', description: 'the real one', inputSchema: { type: 'object' } }];
    expect((await ask({ discover, tools }, 'tools/list')).result).toEqual({ resultType: 'complete', ttlMs: 0, cacheScope: 'private', tools });
    expect((await ask({ discover, tools }, 'tools/call')).result).toMatchObject({ resultType: 'complete', isError: true });
  });
});

/**
 * `unreal-engine-mcp-server init <client> [--project <folder>] [--write]`: a client's MCP config with this server in it
 * as "unreal-engine", always shown first and written only with --write. Other servers in the file stay as they are and
 * an "unreal-engine" entry already there is replaced. Project files go in the current folder; Codex keeps one config in
 * the user's home, and a section already there is left for the user to edit (its TOML is not rewritten).
 */
import { mkdirSync, readFileSync, readdirSync, realpathSync, rmSync, writeFileSync } from 'node:fs';
import { homedir } from 'node:os';
import { dirname, isAbsolute, join, resolve } from 'node:path';
import { parseArgs } from 'node:util';

import { PACKAGE } from '../constants.js';

interface ClientConfig { file: string; key?: string; type?: string; home?: boolean; toml?: boolean }

export const CLIENTS: Readonly<Record<string, ClientConfig>> = {
  claude: { file: '.mcp.json', key: 'mcpServers' },
  cursor: { file: '.cursor/mcp.json', key: 'mcpServers' },
  vscode: { file: '.vscode/mcp.json', key: 'servers', type: 'stdio' },
  gemini: { file: '.gemini/settings.json', key: 'mcpServers' },
  codex: { file: '.codex/config.toml', home: true, toml: true },
};
const NAME = 'unreal-engine';

export interface InitOptions { cwd?: string; home?: string; env?: NodeJS.ProcessEnv; platform?: string }
export interface InitResult { ok: boolean; file: string; content: string; written: boolean; message: string }

/** Nothing was written, and why; content is what to add by hand. */
const refused = (message: string, file = '', content = ''): InitResult => ({ ok: false, file, content, written: false, message });

/** The project folder: --project (an empty one is none), else UE_PROJECT_PATH, else the current folder when it holds a .uproject. */
export function projectFor(argument: string | undefined, cwd: string, env: NodeJS.ProcessEnv): string | undefined {
  const named = argument || env.UE_PROJECT_PATH;
  if (named) return (isAbsolute(named) ? named : resolve(cwd, named)).replace(/\\/gu, '/');
  return readdirSync(cwd).some((file) => file.toLowerCase().endsWith('.uproject')) ? cwd.replace(/\\/gu, '/') : undefined;
}

/** npx is a batch file on Windows, which a client starting servers without a shell cannot run: cmd /c runs it. */
export function launch(platform: string): { command: string; args: string[] } {
  const npx = ['-y', PACKAGE.name];
  return platform === 'win32' ? { command: 'cmd', args: ['/c', 'npx', ...npx] } : { command: 'npx', args: npx };
}

export function serverEntry(client: ClientConfig, project: string | undefined, platform: string): Record<string, unknown> {
  return { ...(client.type ? { type: client.type } : {}), ...launch(platform), ...(project ? { env: { UE_PROJECT_PATH: project } } : {}) };
}

const isObject = (value: unknown): value is Record<string, unknown> => typeof value === 'object' && value !== null && !Array.isArray(value);

/** The JSON config with the entry merged in; throws when the file there is not a plain JSON object. */
export function mergeJson(existing: string | undefined, client: ClientConfig, entry: Record<string, unknown>): string {
  const text = existing?.replace(/^\uFEFF/u, '').trim();
  const config: unknown = text ? JSON.parse(text) : {};
  const key = client.key ?? 'mcpServers';
  const servers: unknown = isObject(config) ? config[key] ?? {} : undefined;
  if (!isObject(config) || !isObject(servers)) throw new Error(`not an object with "${key}"`);
  config[key] = { ...servers, [NAME]: entry };
  return `${JSON.stringify(config, null, 2)}\n`;
}

/** TOML basic strings take JSON's escapes, so JSON.stringify quotes each value. */
export function tomlBlock(project: string | undefined, platform: string): string {
  const { command, args } = launch(platform);
  return `[mcp_servers.${NAME}]\ncommand = ${JSON.stringify(command)}\nargs = [${args.map((arg) => JSON.stringify(arg)).join(', ')}]\n`
    + (project ? `\n[mcp_servers.${NAME}.env]\nUE_PROJECT_PATH = ${JSON.stringify(project)}\n` : '');
}

/**
 * Whether TOML already holds the server, in any spelling (its table or one below it, a dotted key, a key of
 * [mcp_servers]), or an inline mcp_servers, which no later table can add to: with ours appended it would not load.
 */
function codexTaken(toml: string): boolean {
  // Read token by token: multi-line strings and comments go, and a quoted name becomes one word. Its \u escapes are read,
  // and whatever no bare name can hold (a space, a dot) becomes ~, so it equals a bare name only when it is that name.
  const plain = toml.replace(/"""(?:\\[\s\S]|[^\\])*?"{3,5}|'''[\s\S]*?'{3,5}|#[^\n]*|"(?:\\.|[^"\\\n])*"|'[^'\n]*'/gu, (token) => {
    if (/^(?:"""|'''|#)/u.test(token)) return '';
    const read = token.startsWith("'") ? token
      : token.replace(/\\(?:(?:u00|U000000)([\da-fA-F]{2})|.)/gu, (_, hex?: string) => (hex ? String.fromCharCode(Number.parseInt(hex, 16)) : '~'));
    return read.slice(1, -1).replace(/[^\w-]/gu, '~') || '~';
  });
  let table = '';
  let open = 0; // brackets: a line that starts within a list or an inline table is part of a value
  return plain.split('\n').some((line) => {
    const within = open > 0;
    open += line.split(/[[{]/u).length - line.split(/[\]}]/u).length;
    if (within) return false;
    const bare = line.replace(/\s/gu, '');
    const [, header] = /^\[\[?([\w.~-]+)\]/u.exec(bare) ?? [];
    if (header) table = `${header}.`;
    const [, key = ''] = /^([\w.~-]+)=/u.exec(bare) ?? [];
    return `${table}${key}.`.startsWith(`mcp_servers.${NAME}.`) || `${table}${key}` === 'mcp_servers';
  });
}

/**
 * Writes a config in place, so a linked one stays linked and keeps its owner and mode. That empties it first, so what it
 * held stays beside it until the new text is in: a full disk fails at the copy, with the config untouched. The copy lies
 * by the file itself, not by a link to it, and only its owner can read it. Answers what to tell of a copy left over.
 */
function overwrite(link: string, text: string): string {
  const file = realpathSync(link);
  const held = readFileSync(file);
  const copy = `${file}.${process.pid}.bak`;
  const removed = (): boolean => { try { rmSync(copy, { force: true }); return true; } catch { return false; } };
  // wx fails when an earlier run left a copy there: it may be all that remains of a config.
  writeFileSync(copy, '', { flag: 'wx', mode: 0o600 });
  try { writeFileSync(copy, held); } catch (error) { removed(); throw error; }
  try { writeFileSync(file, text); } catch (error) {
    let whole = false; // as after a write refused before the file was emptied, a read-only one's
    try { whole = readFileSync(file).equals(held); } catch { /* no telling what it holds now, so the copy stays */ }
    throw new Error(`${(error as Error).message}${whole && removed() ? '' : `; what it held is in ${copy}`}`);
  }
  return removed() ? '' : ` What it held is still in ${copy}, which could not be removed.`;
}

export function runInit(argv: readonly string[], options: InitOptions = {}): InitResult {
  const cwd = options.cwd ?? process.cwd();
  const env = options.env ?? process.env;
  const platform = options.platform ?? process.platform;
  const usage = `usage: ${PACKAGE.name} init <${Object.keys(CLIENTS).join('|')}> [--project <folder>] [--write]`;
  let args: { values: { project?: string; write?: boolean }; positionals: string[] };
  try {
    args = parseArgs({ args: [...argv], allowPositionals: true, options: { project: { type: 'string' }, write: { type: 'boolean' } } });
  } catch (error) {
    return refused(`${(error as Error).message}\n${usage}`); // --project without a folder, or an option there is none of
  }
  const { write = false } = args.values;
  const [name] = args.positionals;
  const client = name ? CLIENTS[name] : undefined;
  if (!client) return refused(usage);
  const project = projectFor(args.values.project, cwd, env);
  const file = join(client.home ? options.home ?? homedir() : cwd, client.file);
  const entry = serverEntry(client, project, platform);
  // A config holding this server alone: what a missing file gets, and what a refusal shows to add by hand.
  const alone = client.toml ? tomlBlock(project, platform) : mergeJson(undefined, client, entry);
  // Read without asking first whether it is there. Only a missing file counts as none: one that cannot be read is not
  // written over.
  let existing: string | undefined;
  try { existing = readFileSync(file, 'utf8'); } catch (error) {
    if ((error as NodeJS.ErrnoException).code !== 'ENOENT') {
      return refused(`${file} could not be read (${(error as Error).message}); it is left as it is, so add the "${NAME}" entry above by hand`, file, alone);
    }
  }
  let content = alone;
  if (client.toml) {
    if (existing && codexTaken(existing)) {
      return refused(`${file} already has mcp_servers.${NAME}, or an inline mcp_servers no table can add to; it is left as it is, so edit it to hold what is above`, file, alone);
    }
    if (existing?.trim()) content = `${existing.trimEnd()}\n\n${alone}`;
  } else {
    try { content = mergeJson(existing, client, entry); } catch {
      return refused(`${file} is not a plain JSON object with "${client.key}" (comments?): add the "${NAME}" entry above by hand`, file, alone);
    }
  }
  let leftover = '';
  if (write) {
    try {
      mkdirSync(dirname(file), { recursive: true });
      if (existing === undefined) writeFileSync(file, content);
      else leftover = overwrite(file, content);
    } catch (error) {
      return refused(`${file} could not be written (${(error as Error).message}); what it should hold is above`, file, content);
    }
  }
  const noProject = project ? '' : ' No project folder was found, so UE_PROJECT_PATH is left out: pass --project <folder>.';
  return { ok: true, file, content, written: write,
    message: (write ? `Written to ${file}.${leftover}` : `Not written: run again with --write to save it to ${file}.`) + noProject };
}

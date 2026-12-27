/**
 * `unreal-engine-mcp-server`: a stdio MCP server in front of the plugin's native HTTP endpoint that survives
 * editor restarts. The client keeps one session for its whole life: while the editor is down every call answers
 * NOT_CONNECTED, and the first call after it is back opens a new upstream session by itself (a client talking to
 * `/mcp` directly loses its session with the editor and needs a manual reconnect). A 2026-07-28 request carries
 * its own version and needs no session, so it goes upstream on its own with that version in its headers. A client
 * settles on one of the two protocols as it starts, for as long as it runs, so while the editor is down its
 * server/discover gets the last editor's answer.
 *
 * Env: UNREAL_MCP_URL (default http://127.0.0.1:3000/mcp); UNREAL_MCP_PROXY_CACHE (the editor's last tool
 * list, instructions, capabilities and server/discover answer, so a session that starts before the editor still gets
 * the real tool);
 * the capability token (MCP_AUTOMATION_CAPABILITY_TOKEN, else the plugin's token file under UE_PROJECT_PATH),
 * sent as X-MCP-Capability-Token, to another machine only with UNREAL_MCP_ALLOW_REMOTE_TOKEN=1 (HTTP is clear text).
 */
import { request } from 'node:http';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { homedir } from 'node:os';
import { basename, dirname, join } from 'node:path';
import { createInterface } from 'node:readline';
import type { Readable, Writable } from 'node:stream';

import { PACKAGE } from '../constants.js';
import { projectRootFromEnv } from '../utils/config/project-root.js';
import { chooseEndpoint, type EndpointChoice, notConnectedText, reportBehind } from './endpoint.js';
import { Logger } from '../utils/logging/logger.js';

type Message = Record<string, unknown> & { id?: unknown; method?: string; params?: Record<string, unknown> };
interface Session { id: string; protocol: string; upstream: string }
interface Upstream { status: number; sessionId?: string; reply?: Message; text: string; upstream: string }

// How many times a call the editor's rate limit refused is sent again, each after the wait the editor asked for, and
// the most seconds one call waits in all; past either the refusal goes to the client, which knows its own deadline.
const RATE_LIMIT_RETRIES = 5;
const RATE_LIMIT_MAX_TOTAL_SECONDS = 60;

/** Resolves after ms, or rejects with an AbortError as soon as signal aborts. */
function waitUnlessAborted(ms: number, signal: AbortSignal): Promise<void> {
  return new Promise((resolve, reject) => {
    const aborted = (): void => { clearTimeout(timer); reject(new DOMException('aborted', 'AbortError')); };
    const timer = setTimeout(() => { signal.removeEventListener('abort', aborted); resolve(); }, ms);
    if (signal.aborted) aborted();
    else signal.addEventListener('abort', aborted, { once: true });
  });
}
const isAbort = (error: unknown): boolean => error instanceof DOMException && error.name === 'AbortError';

/** Whether a message whose send failed can go to the editor's new port: one the old editor refused the connection for
 * never reached it, and one that changes nothing (a read, or the gateway's search and describe) is safe to send twice.
 * Any other call may have run before the connection broke, so sending it again could run it twice. */
export function resendable(message: { method?: string; params?: Record<string, unknown> }, error: unknown): boolean {
  if ((error as { code?: unknown } | undefined)?.code === 'ECONNREFUSED') return true;
  if (message.method !== 'tools/call') return true;
  const operation = (message.params?.arguments as { operation?: unknown } | undefined)?.operation;
  return operation === 'search' || operation === 'describe';
}

/** The answer to a call that may have run on an editor that went away while a new one listens elsewhere: what happened,
 * and where the next call goes (the new editor, which answers), or why nothing answers now. */
export function outcomeUnknownText(failed: string, now: EndpointChoice): string {
  const said = `The connection to the editor broke after this call was sent (${failed}), and the editor now listens on another port: the call may have run before it stopped, so it was not sent again. Check what it changed before sending it again.`;
  return now.upstream ? `${said} The next call goes to the editor at ${now.upstream}.` : `${said} ${notConnectedText(now)}`;
}

/** The seconds to wait before sending again when the editor refused a call for its rate limit (HTTP 429 with the
 * RATE_LIMITED error and a retryAfterSeconds of at most a minute), else undefined. A session-limit 429 is not this. */
export function rateLimitWait(res: Upstream): number | undefined {
  if (res.status !== 429) return undefined;
  const data = (res.reply?.error as { data?: { errorCode?: unknown; retryAfterSeconds?: unknown } } | undefined)?.data;
  const seconds = Number(data?.retryAfterSeconds);
  return data?.errorCode === 'RATE_LIMITED' && Number.isFinite(seconds) && seconds > 0 && seconds <= 60 ? seconds : undefined;
}

/** The seconds to wait before a call the rate limit refused is sent again, after `retries` sends again that waited
 * `waited` seconds in all; undefined hands the refusal to the client (no wait asked, or past the retries or the cap). */
export function rateLimitRetry(res: Upstream, retries: number, waited: number): number | undefined {
  const wait = rateLimitWait(res);
  return wait !== undefined && retries < RATE_LIMIT_RETRIES && waited + wait <= RATE_LIMIT_MAX_TOTAL_SECONDS ? wait : undefined;
}
/** What the proxy adds to the editor's instructions. */
export const AFTER_INSTRUCTIONS = 'Reached through the stdio proxy: once the editor is up, the next call works, with no reconnect.';

interface Cache { tools?: unknown[]; instructions?: string; capabilities?: Record<string, unknown>; discover?: unknown }

/** The versions the native endpoint negotiates; a client asking for another gets the newest. */
const NATIVE_PROTOCOLS = ['2025-11-25', '2025-06-18', '2025-03-26'];
const MODERN_VERSION_KEY = 'io.modelcontextprotocol/protocolVersion';
/** What the proxy's own 2026-07-28 requests carry. */
const MODERN_META = {
  [MODERN_VERSION_KEY]: '2026-07-28',
  'io.modelcontextprotocol/clientInfo': { name: `${PACKAGE.name} proxy`, version: PACKAGE.version },
  'io.modelcontextprotocol/clientCapabilities': {}
};

/**
 * The headers native wants on a 2026-07-28 request (McpModern::HeaderMismatch): the body's version and method, and
 * the name it acts on, base64-wrapped when that is not plain ASCII. Undefined for a request of an earlier version.
 */
function modernHeaders(message: Message): Record<string, string> | undefined {
  const version = (message.params?._meta as Record<string, unknown> | undefined)?.[MODERN_VERSION_KEY];
  if (typeof version !== 'string') return undefined;
  const headers: Record<string, string> = { 'MCP-Protocol-Version': version, 'Mcp-Method': message.method ?? '' };
  const field = message.method === 'resources/read' ? 'uri'
    : message.method === 'tools/call' || message.method === 'prompts/get' ? 'name'
      : message.method?.startsWith('tasks/') ? 'taskId' : undefined;
  const name = field ? message.params?.[field] : undefined;
  if (typeof name === 'string' && name) {
    headers['Mcp-Name'] = /^[!-~](?:[ -~]*[!-~])?$/u.test(name) ? name : `=?base64?${Buffer.from(name, 'utf8').toString('base64')}?=`;
  }
  return headers;
}
const PLACEHOLDER_TOOL = {
  name: 'unreal',
  description: 'Unreal Engine editor: operation search, describe, execute or configure. The editor has not been '
    + 'reached yet, so this is a placeholder; the full contract replaces it once the editor answers.',
  inputSchema: { type: 'object', properties: { operation: { type: 'string', enum: ['search', 'describe', 'execute', 'configure'] } }, required: ['operation'] }
};

export interface NativeProxyOptions {
  upstream?: string;
  cacheFile?: string;
  input?: Readable;
  output?: Writable;
  /** Resolves the capability token for each upstream request; defaults to readCapabilityToken. */
  token?: () => Promise<string | undefined>;
}

/**
 * The capability token: MCP_AUTOMATION_CAPABILITY_TOKEN, else the plugin's token file
 * <UE_PROJECT_PATH>/Saved/MCP/capability-token (64 hex). Read on every request, so a token the editor writes after
 * this server starts is picked up. Anything else is undefined, the request goes without one, and the plugin refuses
 * it. The value is never logged.
 */
export async function readCapabilityToken(): Promise<string | undefined> {
  return (await lookUpCapabilityToken()).token;
}

/** The token readCapabilityToken finds, and where it looked: the environment, else the token file (file is unset without UE_PROJECT_PATH). */
async function lookUpCapabilityToken(): Promise<{ token?: string; fromEnv: boolean; file?: string }> {
  const fromEnv = process.env.MCP_AUTOMATION_CAPABILITY_TOKEN;
  if (fromEnv) return { token: fromEnv, fromEnv: true };
  const projectRoot = projectRootFromEnv();
  if (!projectRoot) return { fromEnv: false };
  const file = join(projectRoot, 'Saved', 'MCP', 'capability-token');
  try {
    const token = (await readFile(file, 'utf8')).trim().toLowerCase();
    return { token: /^[0-9a-f]{64}$/u.test(token) ? token : undefined, fromEnv: false, file };
  } catch {
    return { fromEnv: false, file };
  }
}

/**
 * The answer to a request the editor refused for its capability token (HTTP 401): the editor is running, so this says
 * which token this server sent, where it came from, and what to change. given: the token came from the caller of
 * startNativeProxy, not from the environment or the token file.
 */
export async function tokenRefusedText(upstream: string, answer: string, given = false): Promise<string> {
  const head = `TOKEN_REFUSED: the Unreal Editor at ${upstream} is running and refused this server's capability token (${answer}).`;
  const restart = 'then start this server again (restarting the MCP client does it)';
  if (!sendsTokenTo(upstream)) {
    return `${head} No token was sent: ${upstream} is not this machine, and the token goes over plain HTTP only to this machine. Set UNREAL_MCP_ALLOW_REMOTE_TOKEN=1 to send it anyway, ${restart}.`;
  }
  if (given) return `${head} The token this server was given is not one this editor accepts.`;
  const { token, fromEnv, file } = await lookUpCapabilityToken();
  const where = 'Saved/MCP/capability-token in the folder of the project the editor has open';
  if (fromEnv) {
    return `${head} It sent MCP_AUTOMATION_CAPABILITY_TOKEN, which is neither this editor's token nor one of its scoped tokens (Project Settings > EngineWire). Correct it, or remove it so the token is read from ${where} (UE_PROJECT_PATH), ${restart}.`;
  }
  if (!file) {
    return `${head} It sent no token: UE_PROJECT_PATH is not set, so the token in ${where} could not be read. Set UE_PROJECT_PATH to that folder (the one holding the .uproject) in this server's environment, or MCP_AUTOMATION_CAPABILITY_TOKEN to the token, ${restart}.`;
  }
  const other = `UE_PROJECT_PATH may name another project than the one the editor has open: set it to that project's folder, ${restart}`;
  return token ? `${head} It sent the token in ${file}, which this editor does not accept: ${other}.`
    : `${head} It sent no token: ${file} is missing or holds no token (64 hex characters). The editor writes it when its native server starts, and it is read again on every call; ${other}.`;
}

/** The editor's own words for a refusal: its JSON-RPC error message, else the start of the body. */
function refusalAnswer(res: { status: number; text: string }): string {
  let said = res.text.trim().slice(0, 200);
  try { said = String((JSON.parse(res.text) as { error?: { message?: unknown } }).error?.message ?? said); } catch { /* not JSON */ }
  return `HTTP ${res.status}${said ? `: ${said}` : ''}`;
}

/**
 * Whether the capability token may go to this upstream. It is a bearer credential and HTTP carries it in clear text,
 * so it goes to another machine only when the user says so (UNREAL_MCP_ALLOW_REMOTE_TOKEN=1), knowing anyone on the
 * way can read it. Every sender (the proxy, doctor) asks this.
 */
export function sendsTokenTo(upstream: string): boolean {
  const host = new URL(upstream).hostname.replace(/^\[|\]$/gu, '');
  return /^(localhost|127(\.\d{1,3}){3}|::1)$/u.test(host) || process.env.UNREAL_MCP_ALLOW_REMOTE_TOKEN === '1';
}

export function startNativeProxy(options: NativeProxyOptions = {}): { close: () => Promise<void> } {
  // Where the editor listens, read again for every request: an explicit upstream (option or UNREAL_MCP_URL), else the
  // project's Saved/MCP/endpoint.json, which the editor rewrites as it starts (any port, 0 included) and stops; a file
  // whose editor closed or died gives no upstream, so nothing, the token included, goes to a port that may have a new
  // owner. No file: port 3000.
  const explicit = options.upstream ?? process.env.UNREAL_MCP_URL;
  const where = (): EndpointChoice => chooseEndpoint(explicit, projectRootFromEnv());
  // What to say of a send that failed. An explicit upstream stays where calls go, but when the project's files are about
  // the editor on its port they tell why it does not answer: it closed, or crashed while running a call.
  const told = (): EndpointChoice => (explicit ? reportBehind(explicit, projectRootFromEnv()) : undefined) ?? where();
  const first = where();
  // The cache is served to the client as its tool list and instructions, so it lives in the user's own cache folder:
  // a fixed name in the shared temp dir could be planted by another account on the machine.
  const cacheFile = options.cacheFile ?? process.env.UNREAL_MCP_PROXY_CACHE
    ?? join(process.env.LOCALAPPDATA ?? process.env.XDG_CACHE_HOME ?? join(homedir(), '.cache'), 'unreal-mcp',
      `proxy-${first.port}.json`);
  const output = options.output ?? process.stdout;
  const log = new Logger('NativeProxy');
  const token = options.token ?? readCapabilityToken;
  if (first.upstream && !sendsTokenTo(first.upstream)) log.warn(`${first.upstream} is not this machine, so the capability token is not sent over plain HTTP; set UNREAL_MCP_ALLOW_REMOTE_TOKEN=1 to send it anyway.`);
  const proxyNote = 'This server is reached through the unreal-engine-mcp-server proxy: while the editor is not '
    + 'running every call answers NOT_CONNECTED; once the editor is up the next call reaches it, with no reconnect.';

  let cache: Cache = {};
  try { cache = JSON.parse(readFileSync(cacheFile, 'utf8')) as Cache; } catch { /* first run */ }
  let servedTools: unknown[] = cache.tools ?? [PLACEHOLDER_TOOL];
  let clientProtocol = NATIVE_PROTOCOLS[0];
  let clientReady = false;
  let session: Session | undefined;
  let opening: Promise<Session> | undefined;

  const write = (message: unknown): void => { output.write(`${JSON.stringify(message)}\n`); };
  const remember = (patch: Cache): void => {
    cache = { ...cache, ...patch };
    try {
      mkdirSync(dirname(cacheFile), { recursive: true, mode: 0o700 });
      writeFileSync(cacheFile, JSON.stringify(cache), { mode: 0o600 });
    } catch (error) { log.warn(`cache not written: ${String(error)}`); }
  };

  // One POST per message with Connection: close (pooled sockets trip a libuv assertion on Windows at exit).
  // An SSE reply is parsed as it streams, so progress notifications reach the client while the call runs.
  const post = async (body: Message, current?: Session, onNotification?: (m: Message) => void,
    modern?: Record<string, string>): Promise<Upstream> => {
    const payload = JSON.stringify(body);
    const headers: Record<string, string | number> = {
      'Content-Type': 'application/json',
      Accept: 'application/json, text/event-stream',
      Connection: 'close',
      'Content-Length': Buffer.byteLength(payload),
      // Several sessions of one client share a token: the editor's replies name each by its folder and process.
      'X-MCP-Client-Label': `${basename(process.cwd()).replace(/[^\w.-]/gu, '')}-${process.pid}`,
      ...modern
    };
    // A session's calls go where it was opened; a new one goes where the editor listens now.
    const choice = current ? undefined : where();
    const upstream = current?.upstream ?? choice?.upstream;
    if (!upstream) throw Object.assign(new Error('no editor listening'), { code: 'NO_EDITOR', choice });
    const capabilityToken = sendsTokenTo(upstream) ? await token() : undefined;
    if (capabilityToken) headers['X-MCP-Capability-Token'] = capabilityToken;
    if (current) {
      headers['Mcp-Session-Id'] = current.id;
      headers['MCP-Protocol-Version'] = current.protocol;
    }
    return new Promise((resolve, reject) => {
      const req = request(upstream, { method: 'POST', agent: false, headers, timeout: 600_000 }, (res) => {
        const sse = String(res.headers['content-type'] ?? '').includes('text/event-stream');
        let reply: Message | undefined;
        let text = '';
        let pending = '';
        // Where the next search for an event's end starts: searching the whole unfinished event again on every chunk
        // grew with the square of its size.
        let scanned = 0;
        const take = (message: Message): void => {
          if (message.id !== undefined && message.id === body.id && ('result' in message || 'error' in message)) reply = message;
          else if (message.method && message.id === undefined) onNotification?.(message);
        };
        const takeEvent = (event: string): void => {
          const data = event.split('\n').filter((line) => line.startsWith('data:')).map((line) => line.slice(5).replace(/^ /, '')).join('\n');
          if (data) try { take(JSON.parse(data) as Message); } catch { /* not JSON */ }
        };
        res.setEncoding('utf8');
        res.on('data', (chunk: string) => {
          if (!sse) { text += chunk; return; }
          if (text.length < 2000) text += chunk;
          pending += chunk.replace(/\r/g, '');
          for (let cut = pending.indexOf('\n\n', scanned); cut >= 0; cut = pending.indexOf('\n\n')) {
            takeEvent(pending.slice(0, cut));
            pending = pending.slice(cut + 2);
          }
          scanned = Math.max(0, pending.length - 1); // a \n last may pair with one first in the next chunk
        });
        res.on('end', () => {
          if (sse && pending.trim()) takeEvent(pending);
          if (!sse && text.trim()) {
            try {
              const parsed = JSON.parse(text) as Message | Message[];
              (Array.isArray(parsed) ? parsed : [parsed]).forEach(take);
            } catch { /* reported by the caller */ }
          }
          const sessionId = res.headers['mcp-session-id'];
          resolve({ status: res.statusCode ?? 0, sessionId: typeof sessionId === 'string' ? sessionId : undefined, reply, text, upstream });
        });
        res.on('error', reject);
      });
      req.on('timeout', () => req.destroy(Object.assign(new Error('the editor did not answer within 10 minutes'), { code: 'ETIMEDOUT' })));
      req.on('error', reject);
      req.end(payload);
    });
  };

  const adoptTools = (tools: unknown[], announce: boolean): void => {
    if (JSON.stringify(tools) === JSON.stringify(servedTools)) return;
    servedTools = tools;
    remember({ tools });
    if (announce && clientReady) write({ jsonrpc: '2.0', method: 'notifications/tools/list_changed' });
  };

  // What the next client is told before its editor is up, asked of the editor itself: the discover answer that lets
  // that client keep 2026-07-28 (and follow long calls as tasks), and the tool list, which a 2026-07-28 client opens no
  // session to refresh. A plugin that does not speak it answers with an error, and the answer kept from another goes.
  const learn = async (methods: string[]): Promise<void> => {
    for (const method of methods) {
      const ask: Message = { jsonrpc: '2.0', id: `proxy-${method}`, method, params: { _meta: MODERN_META } };
      const res = await post(ask, undefined, undefined, modernHeaders(ask));
      if (res.status === 401 || res.status === 429) throw new Error(`HTTP ${res.status}`); // its token or its rate: says nothing of the plugin
      const result = res.reply?.result as { tools?: unknown } | undefined;
      if (method === 'server/discover') remember({ discover: result });
      else if (Array.isArray(result?.tools)) adoptTools(result.tools, false);
    }
  };
  // Whether the editor there is now was asked: one that went away may come back as another version.
  let learned = false;

  const openSession = (): Promise<Session> => {
    if (session) return Promise.resolve(session);
    opening ??= (async () => {
      try {
        const init = await post({ jsonrpc: '2.0', id: 'proxy-initialize', method: 'initialize', params: { protocolVersion: clientProtocol, capabilities: {}, clientInfo: { name: `${PACKAGE.name} proxy`, version: PACKAGE.version } } });
        // The editor answered and refused the token: it is running, so the call is answered with why, not NOT_CONNECTED.
        if (init.status === 401) {
          throw Object.assign(new Error('capability token refused'), { code: 'TOKEN_REFUSED', why: await tokenRefusedText(init.upstream, refusalAnswer(init), options.token !== undefined) });
        }
        const result = init.reply?.result as { protocolVersion?: string; instructions?: string; capabilities?: Record<string, unknown>; serverInfo?: { name?: string; version?: string } } | undefined;
        if (!result || !init.sessionId) throw new Error(`initialize answered HTTP ${init.status}: ${init.text.slice(0, 200)}`);
        const opened = { id: init.sessionId, protocol: result.protocolVersion ?? clientProtocol, upstream: init.upstream };
        await post({ jsonrpc: '2.0', method: 'notifications/initialized' }, opened);
        session = opened;
        log.info(`connected to ${opened.upstream} (${result.serverInfo?.name ?? '?'} ${result.serverInfo?.version ?? ''})`);
        remember({ instructions: result.instructions, capabilities: result.capabilities });
        // A session that began on the placeholder (or an older cache) learns the real tool now.
        post({ jsonrpc: '2.0', id: 'proxy-tools', method: 'tools/list', params: {} }, opened)
          .then((res) => {
            const tools = (res.reply?.result as { tools?: unknown } | undefined)?.tools;
            if (Array.isArray(tools)) adoptTools(tools, true);
          })
          .catch(() => { /* the next tools/list asks again */ });
        learn(['server/discover']).catch(() => { /* the next session asks again */ });
        return opened;
      } finally {
        opening = undefined;
      }
    })();
    return opening;
  };

  // Each call waiting out the editor's rate limit, by its id: notifications/cancelled for it, or close(), ends the wait.
  const closing = new AbortController();
  const waiting = new Map<unknown, AbortController>();

  const forward = async (message: Message): Promise<Upstream> => {
    const modern = modernHeaders(message);
    if (modern) return post(message, undefined, write, modern);
    const progressToken = (message.params?._meta as { progressToken?: unknown } | undefined)?.progressToken;
    // Once the wait is reported as progress 0, a relayed progress the editor sends must still go up from there.
    let reported = Number.NEGATIVE_INFINITY;
    const relay = (notification: Message): void => {
      const params = notification.params as { progressToken?: unknown; progress?: unknown } | undefined;
      if (notification.method === 'notifications/progress' && params?.progressToken === progressToken
        && typeof params?.progress === 'number' && params.progress <= reported) return;
      write(notification);
    };
    // Each resend has its own allowance: one after the editor moved port, one after it forgot the session (a 404, which
    // can also come after a rate-limit wait), and RATE_LIMIT_RETRIES for the rate limit. One shared counter left a 404
    // after a wait unanswered and cut the rate-limit retries short after a 404.
    let waited = 0;
    let moved = false;
    let renewed = false;
    let reopened = false;
    let rateRetries = 0;
    for (;;) {
      const current = await openSession();
      let res: Upstream;
      try {
        res = await post(message, current, relay);
      } catch (error) {
        if (session === current) { session = undefined; log.warn(`lost ${current.upstream}: ${String(error)}`); }
        // The editor restarted on another port (endpoint.json moved): a call the old one never took, or a read, goes there.
        // One that may have run is answered as such instead of being sent again.
        const now = where().upstream;
        if (!moved && now && now !== current.upstream && !isAbort(error)) {
          if (resendable(message, error)) { moved = true; continue; }
          throw Object.assign(error instanceof Error ? error : new Error(String(error)), { outcomeUnknown: true });
        }
        throw error;
      }
      // 404 = the editor restarted and forgot the session; the call never ran, so open a new one and resend.
      if (res.status === 404 && !renewed) {
        renewed = true;
        if (session === current) session = undefined;
        continue;
      }
      // 401 = the token changed since the session opened (the editor refuses a session another token opened), and the
      // call never ran: a new session with the token there is now, once. A token it refuses fails initialize, saying why.
      if (res.status === 401 && !reopened) {
        reopened = true;
        if (session === current) session = undefined;
        continue;
      }
      // The editor's per-client rate limit refused the call before it ran and said when to come back: wait that long
      // and send it again, as the error asks, instead of handing every client a failure to retry by hand. The wait is
      // reported as progress, ends on the client's notifications/cancelled or close(), and stops at the total cap.
      const wait = rateLimitRetry(res, rateRetries, waited);
      if (wait !== undefined) {
        rateRetries += 1;
        const note = `Rate limited by the editor: sending the call again in ${wait} s.`;
        log.info(note);
        if (progressToken !== undefined && typeof progressToken !== 'object') {
          reported = 0;
          write({ jsonrpc: '2.0', method: 'notifications/progress', params: { progressToken, progress: 0, message: note } });
        }
        const cancel = new AbortController();
        waiting.set(message.id, cancel);
        try {
          await waitUnlessAborted(wait * 1000, AbortSignal.any([cancel.signal, closing.signal]));
        } finally {
          waiting.delete(message.id);
        }
        waited += wait;
        continue;
      }
      return res;
    }
  };

  const offline = (message: Message, error: unknown): Message => {
    const { code, choice, outcomeUnknown, why: refused } = (error ?? {}) as { code?: unknown; choice?: EndpointChoice; outcomeUnknown?: boolean; why?: string };
    // No editor to send to (endpoint.json says it closed or died): what the file says. The editor refused the token:
    // why (tokenRefusedText). Else why the send failed.
    const failed = typeof code === 'string' ? code : String(error);
    const why = code === 'TOKEN_REFUSED' && refused ? refused
      : code === 'NO_EDITOR' && choice ? notConnectedText(choice)
      : outcomeUnknown ? outcomeUnknownText(failed, where())
      : `${notConnectedText(told())} (${failed})`;
    const results: Record<string, unknown> = {
      // Without an answer kept from an editor this fails, which sends the client to initialize.
      'server/discover': cache.discover,
      'tools/list': { tools: servedTools },
      'tools/call': { content: [{ type: 'text', text: why }], isError: true },
      'resources/list': { resources: [] },
      'resources/templates/list': { resourceTemplates: [] },
      'prompts/list': { prompts: [] },
      'logging/setLevel': {}
    };
    const result = results[message.method ?? ''];
    if (!result) return { jsonrpc: '2.0', id: message.id, error: { code: -32000, message: why } };
    if (!modernHeaders(message)) return { jsonrpc: '2.0', id: message.id, result };
    // A 2026-07-28 result must say it is complete, and a listing how long it holds: not at all, the editor may be up next.
    return { jsonrpc: '2.0', id: message.id, result: { resultType: 'complete', ...(message.method?.endsWith('/list') ? { ttlMs: 0, cacheScope: 'private' } : {}), ...result } };
  };

  const handle = async (message: Message): Promise<void> => {
    const { id, method } = message;
    if (method === undefined) return; // a response; this proxy never sends the client a request
    if (id === undefined) {
      if (method === 'notifications/initialized') {
        clientReady = true;
        openSession().catch(() => { /* warm-up only */ });
      } else if (modernHeaders(message)) {
        // ponytail: 2026-07-28 has no client notifications over HTTP (closing a call's stream cancels it), so a
        // cancelled modern call runs to the end; destroy its upstream request here if that ever matters.
      } else {
        // A call still waiting out the rate limit never reached the editor: the wait ends and nothing is answered.
        if (method === 'notifications/cancelled') waiting.get(message.params?.requestId)?.abort();
        if (session) post(message, session).catch(() => { /* best effort, e.g. notifications/cancelled */ });
      }
      return;
    }
    if (method === 'initialize') {
      const requested = message.params?.protocolVersion;
      clientProtocol = typeof requested === 'string' && NATIVE_PROTOCOLS.includes(requested) ? requested : NATIVE_PROTOCOLS[0];
      // A cold cache (the first session on this port) asks the editor for its instructions first, for at most 3 s, so
      // that session gets them too and not only the proxy's note. It is the warm-up notifications/initialized starts,
      // started sooner; an editor that is down answers at once and the reply is as before.
      if (!cache.instructions) {
        await Promise.race([openSession().catch(() => undefined), new Promise<void>((done) => { setTimeout(done, 3000).unref(); })]);
      }
      // Resource updates ride the upstream session's GET stream, which this proxy never opens (and a restart replaces
      // that session), so it does not offer resources/subscribe.
      const upstreamCapabilities = cache.capabilities ?? { resources: {}, prompts: {}, completions: {} };
      const { subscribe: _unrelayed, ...resources } = (upstreamCapabilities.resources ?? {}) as Record<string, unknown>;
      write({
        jsonrpc: '2.0',
        id,
        result: {
          protocolVersion: clientProtocol,
          capabilities: { ...upstreamCapabilities, ...('resources' in upstreamCapabilities ? { resources } : {}), tools: { listChanged: true } },
          serverInfo: { name: `${PACKAGE.name} proxy`, version: PACKAGE.version },
          // After the editor's own text, which says what NOT_CONNECTED means, only what it cannot know: a client may cut the two at 2,048 characters.
          instructions: cache.instructions ? `${cache.instructions}\n\n${AFTER_INSTRUCTIONS}` : proxyNote
        }
      });
      return;
    }
    if (method === 'ping') { write({ jsonrpc: '2.0', id, result: {} }); return; }
    try {
      const res = await forward(message);
      // Refused for its token after a new session (or a 2026-07-28 request, which has none): answered with why.
      if (res.status === 401 && !res.reply) {
        write(offline(message, { code: 'TOKEN_REFUSED', why: await tokenRefusedText(res.upstream, refusalAnswer(res), options.token !== undefined) }));
        return;
      }
      const tools = method === 'tools/list' ? (res.reply?.result as { tools?: unknown } | undefined)?.tools : undefined;
      if (Array.isArray(tools)) adoptTools(tools, false); // the client is reading this list already
      if (!learned && modernHeaders(message)) {
        learned = true;
        learn(['server/discover', 'tools/list']).catch(() => { learned = false; });
      }
      write(res.reply ?? { jsonrpc: '2.0', id, error: { code: -32603, message: `the editor answered HTTP ${res.status} with no JSON-RPC reply: ${res.text.slice(0, 300)}` } });
    } catch (error) {
      // Cancelled by the client, or the proxy is closing: a cancelled request is not answered.
      if (isAbort(error)) return;
      learned = false;
      write(offline(message, error));
    }
  };

  const lines = createInterface({ input: options.input ?? process.stdin, crlfDelay: Infinity });
  lines.on('line', (line) => {
    if (!line.trim()) return;
    let parsed: Message | Message[];
    try { parsed = JSON.parse(line) as Message | Message[]; } catch { write({ jsonrpc: '2.0', id: null, error: { code: -32700, message: 'Parse error' } }); return; }
    for (const message of Array.isArray(parsed) ? parsed : [parsed]) {
      handle(message).catch((error: unknown) => log.error(`unhandled: ${String(error)}`));
    }
  });
  // The editor holds a slot for every session until it is closed or has sat idle for two minutes, and it holds only
  // sixteen: a client that starts and stops this server often (a test run, an agent per task) filled them all and
  // every later initialize was refused. Closing ends the session with DELETE, as the MCP transport asks, before exit.
  const endSession = async (): Promise<void> => {
    const current = session;
    session = undefined;
    if (!current) return;
    const headers: Record<string, string> = { 'Mcp-Session-Id': current.id, 'MCP-Protocol-Version': current.protocol, Connection: 'close' };
    let capabilityToken: string | undefined;
    try {
      capabilityToken = sendsTokenTo(current.upstream) ? await token() : undefined;
    } catch (error) {
      log.warn(`session not ended: the capability token could not be read (${String(error)})`);
      return;
    }
    if (capabilityToken) headers['X-MCP-Capability-Token'] = capabilityToken;
    // 'close' follows the reply's end, an error, and the destroy a stalled reply gets at the timeout alike.
    await new Promise<void>((resolve) => {
      const req = request(current.upstream, { method: 'DELETE', agent: false, headers, timeout: 1500 }, (res) => { res.resume(); });
      req.on('timeout', () => req.destroy());
      req.on('error', () => { /* the editor is gone or stalled: there is no session left to end */ });
      req.on('close', () => resolve());
      req.end();
    });
  };
  return { close: async () => { closing.abort(); lines.close(); await endSession(); } };
}

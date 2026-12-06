// The editor's per-client rate limit refuses a call before it runs (HTTP 429, RATE_LIMITED, retryAfterSeconds): the
// proxy waits as asked and sends it again; a 429 for the session limit, or one without a wait, is handed back.
import { createServer, type Server } from 'node:http';
import { mkdtempSync, rmSync } from 'node:fs';
import { type AddressInfo } from 'node:net';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { PassThrough } from 'node:stream';

import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';

import { rateLimitWait, startNativeProxy } from '../../src/proxy/native-proxy.js';

const refused = (data: Record<string, unknown> | undefined, status = 429) =>
  ({ status, text: '', upstream: 'http://127.0.0.1:3000/mcp', reply: { jsonrpc: '2.0', id: 1, error: { code: -32029, message: 'limit', ...(data ? { data } : {}) } } });

describe('rate limit wait', () => {
  it('waits the seconds a RATE_LIMITED refusal asks for', () => {
    expect(rateLimitWait(refused({ errorCode: 'RATE_LIMITED', retryAfterSeconds: 12 }))).toBe(12);
  });
  it('hands back a session-limit 429, a refusal with no or an unbounded wait, and any other status', () => {
    expect(rateLimitWait(refused(undefined))).toBeUndefined();
    expect(rateLimitWait(refused({ errorCode: 'RATE_LIMITED' }))).toBeUndefined();
    expect(rateLimitWait(refused({ errorCode: 'RATE_LIMITED', retryAfterSeconds: 3600 }))).toBeUndefined();
    expect(rateLimitWait(refused({ errorCode: 'RATE_LIMITED', retryAfterSeconds: 5 }, 200))).toBeUndefined();
  });
});

// The proxy in front of a stand-in editor whose rate limit refuses every tools/call, asking for `retryAfter` seconds.
interface Harness { proxy: { close: () => Promise<void> }; input: PassThrough; written: Message[]; calls: () => number }
type Message = { id?: unknown; method?: string; params?: Record<string, unknown>; error?: unknown };

let folder = '';
let server: Server | undefined;
beforeEach(() => { folder = mkdtempSync(join(tmpdir(), 'ew-proxy-rl-')); });
afterEach(async () => {
  vi.useRealTimers();
  await new Promise<void>((done) => (server ? server.close(() => done()) : done()));
  server = undefined;
  rmSync(folder, { recursive: true, force: true });
});

async function start(retryAfter: number): Promise<Harness> {
  let toolCalls = 0;
  const listening = createServer((req, res) => {
    let text = '';
    req.on('data', (chunk: Buffer) => { text += chunk.toString(); });
    req.on('end', () => {
      if (req.method === 'DELETE') { res.writeHead(200).end(); return; }
      const message = JSON.parse(text) as Message;
      if (message.id === undefined) { res.writeHead(202).end(); return; }
      if (message.method === 'tools/call') {
        toolCalls += 1;
        res.writeHead(429, { 'Content-Type': 'application/json' }).end(JSON.stringify({ jsonrpc: '2.0', id: message.id,
          error: { code: -32029, message: 'limit', data: { errorCode: 'RATE_LIMITED', retryAfterSeconds: retryAfter } } }));
        return;
      }
      const result = message.method === 'initialize'
        ? { protocolVersion: '2025-06-18', capabilities: { tools: {} }, instructions: 'x', serverInfo: { name: 'fake', version: '1' } }
        : { tools: [] };
      res.writeHead(200, { 'Content-Type': 'application/json', 'Mcp-Session-Id': 'session-1' })
        .end(JSON.stringify({ jsonrpc: '2.0', id: message.id, result }));
    });
  });
  server = listening;
  await new Promise<void>((done) => listening.listen(0, '127.0.0.1', () => done()));
  const upstream = `http://127.0.0.1:${(listening.address() as AddressInfo).port}/mcp`;
  const input = new PassThrough();
  const output = new PassThrough();
  const written: Message[] = [];
  output.on('data', (chunk: Buffer) => {
    for (const line of chunk.toString().split('\n')) if (line.trim()) written.push(JSON.parse(line) as Message);
  });
  const proxy = startNativeProxy({ upstream, cacheFile: join(folder, 'cache.json'), input, output, token: async () => undefined });
  const send = (message: Message): void => { input.write(`${JSON.stringify({ jsonrpc: '2.0', ...message })}\n`); };
  send({ id: 1, method: 'initialize', params: { protocolVersion: '2025-06-18', capabilities: {} } });
  await vi.waitFor(() => { expect(written.some((m) => m.id === 1)).toBe(true); });
  return { proxy, input, written, calls: () => toolCalls };
}
const call = (id: number) => `${JSON.stringify({ jsonrpc: '2.0', id, method: 'tools/call',
  params: { name: 'unreal', arguments: {}, _meta: { progressToken: `p${id}` } } })}\n`;

describe('waiting out the rate limit', () => {
  it('reports the wait as progress, and a cancel ends it with no answer and no second send', async () => {
    const { proxy, input, written, calls } = await start(30);
    input.write(call(2));
    await vi.waitFor(() => {
      expect(written.find((m) => m.method === 'notifications/progress')?.params).toMatchObject({ progressToken: 'p2', progress: 0 });
    });
    const started = Date.now();
    input.write(`${JSON.stringify({ jsonrpc: '2.0', method: 'notifications/cancelled', params: { requestId: 2 } })}\n`);
    await new Promise((done) => setTimeout(done, 200));
    expect(Date.now() - started).toBeLessThan(5000);
    expect(calls()).toBe(1);
    expect(written.some((m) => m.id === 2)).toBe(false);
    await proxy.close();
  });

  it('ends the wait when the proxy closes, answering nothing and never sending again', async () => {
    const { proxy, input, written, calls } = await start(30);
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout'] });
    input.write(call(3));
    await vi.waitFor(() => { expect(calls()).toBe(1); });
    await proxy.close();
    await vi.advanceTimersByTimeAsync(30_000);
    vi.useRealTimers();
    await new Promise((done) => setTimeout(done, 200));
    expect(calls()).toBe(1);
    expect(written.some((m) => m.id === 3)).toBe(false);
  });

  it('hands the refusal to the client once another wait would pass the total cap', async () => {
    const { proxy, input, written, calls } = await start(40);
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout'] });
    input.write(call(4));
    await vi.waitFor(() => { expect(calls()).toBe(1); });
    await vi.advanceTimersByTimeAsync(40_000);
    vi.useRealTimers();
    await vi.waitFor(() => { expect(written.some((m) => m.id === 4)).toBe(true); });
    expect(calls()).toBe(2); // 40 s waited; a second 40 s would pass 60 s in all
    expect(written.find((m) => m.id === 4)?.error).toMatchObject({ data: { errorCode: 'RATE_LIMITED' } });
    await proxy.close();
  });
});

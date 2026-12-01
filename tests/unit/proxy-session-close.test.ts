// The proxy ends its editor session when it closes: the editor keeps a limited number of session slots, and a
// session that is never ended holds one until it has sat idle, so clients that start and stop the proxy often
// filled them all. A local HTTP server stands in for the editor's /mcp endpoint.
import { createServer, type IncomingMessage, type Server } from 'node:http';
import { mkdtempSync, rmSync } from 'node:fs';
import { type AddressInfo } from 'node:net';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { PassThrough } from 'node:stream';

import { afterEach, beforeEach, describe, expect, it } from 'vitest';

import { startNativeProxy } from '../../src/proxy/native-proxy.js';

let folder = '';
let server: Server | undefined;
beforeEach(() => { folder = mkdtempSync(join(tmpdir(), 'ew-proxy-')); });
afterEach(async () => {
  await new Promise<void>((done) => (server ? server.close(() => done()) : done()));
  server = undefined;
  rmSync(folder, { recursive: true, force: true });
});

const body = (req: IncomingMessage): Promise<string> => new Promise((done) => {
  let text = '';
  req.on('data', (chunk: Buffer) => { text += chunk.toString(); });
  req.on('end', () => done(text));
});

describe('session close', () => {
  it('sends DELETE with its session id when it closes, and nothing when it never opened one', async () => {
    const deleted: Array<string | undefined> = [];
    const listening = createServer((req, res) => {
      void body(req).then((text) => {
        if (req.method === 'DELETE') {
          deleted.push(req.headers['mcp-session-id'] as string | undefined);
          res.writeHead(200).end();
          return;
        }
        const message = JSON.parse(text) as { id?: unknown; method?: string };
        if (message.id === undefined) { res.writeHead(202).end(); return; }
        const result = message.method === 'initialize'
          ? { protocolVersion: '2025-06-18', capabilities: { tools: {} }, serverInfo: { name: 'fake', version: '1' } }
          : { tools: [] };
        res.writeHead(200, { 'Content-Type': 'application/json', 'Mcp-Session-Id': 'session-1' })
          .end(JSON.stringify({ jsonrpc: '2.0', id: message.id, result }));
      });
    });
    server = listening;
    await new Promise<void>((done) => listening.listen(0, '127.0.0.1', () => done()));
    const upstream = `http://127.0.0.1:${(listening.address() as AddressInfo).port}/mcp`;

    const idle = startNativeProxy({ upstream, cacheFile: join(folder, 'idle.json'), input: new PassThrough(),
      output: new PassThrough(), token: async () => undefined });
    await idle.close();
    expect(deleted).toEqual([]);

    const input = new PassThrough();
    const output = new PassThrough();
    const proxy = startNativeProxy({ upstream, cacheFile: join(folder, 'used.json'), input, output, token: async () => undefined });
    const listed = new Promise<void>((done) => {
      output.on('data', (chunk: Buffer) => { if (chunk.toString().includes('"id":2')) done(); });
    });
    input.write(`${JSON.stringify({ jsonrpc: '2.0', id: 1, method: 'initialize', params: { protocolVersion: '2025-06-18', capabilities: {} } })}\n`);
    input.write(`${JSON.stringify({ jsonrpc: '2.0', id: 2, method: 'tools/list', params: {} })}\n`);
    await listed;
    await proxy.close();
    expect(deleted).toEqual(['session-1']);
  });
});

describe('session close when the editor misbehaves', () => {
  const editor = async (onDelete: (res: import('node:http').ServerResponse) => void): Promise<string> => {
    const listening = createServer((req, res) => {
      void body(req).then((text) => {
        if (req.method === 'DELETE') { onDelete(res); return; }
        const message = JSON.parse(text) as { id?: unknown; method?: string };
        if (message.id === undefined) { res.writeHead(202).end(); return; }
        const result = message.method === 'initialize'
          ? { protocolVersion: '2025-06-18', capabilities: { tools: {} }, instructions: 'x', serverInfo: { name: 'fake', version: '1' } }
          : { tools: [] };
        res.writeHead(200, { 'Content-Type': 'application/json', 'Mcp-Session-Id': 'session-1' })
          .end(JSON.stringify({ jsonrpc: '2.0', id: message.id, result }));
      });
    });
    server = listening;
    await new Promise<void>((done) => listening.listen(0, '127.0.0.1', () => done()));
    return `http://127.0.0.1:${(listening.address() as AddressInfo).port}/mcp`;
  };
  const opened = async (upstream: string, token: () => Promise<string | undefined>) => {
    const input = new PassThrough();
    const output = new PassThrough();
    const proxy = startNativeProxy({ upstream, cacheFile: join(folder, 'cache.json'), input, output, token });
    const listed = new Promise<void>((done) => {
      output.on('data', (chunk: Buffer) => { if (chunk.toString().includes('"id":2')) done(); });
    });
    input.write(`${JSON.stringify({ jsonrpc: '2.0', id: 1, method: 'initialize', params: { protocolVersion: '2025-06-18', capabilities: {} } })}\n`);
    input.write(`${JSON.stringify({ jsonrpc: '2.0', id: 2, method: 'tools/list', params: {} })}\n`);
    await listed;
    return proxy;
  };

  it('still closes when the DELETE reply starts and then stalls', async () => {
    let stalled: import('node:http').ServerResponse | undefined;
    const upstream = await editor((res) => { stalled = res; res.writeHead(200, { 'Content-Length': '100' }); res.write('x'); });
    const proxy = await opened(upstream, async () => undefined);
    const started = Date.now();
    await proxy.close();
    expect(stalled).toBeDefined();
    expect(Date.now() - started).toBeLessThan(5000);
  });

  it('closes without a rejection when the token cannot be read, sending no DELETE', async () => {
    let deletes = 0;
    let unreadable = false;
    const upstream = await editor((res) => { deletes += 1; res.writeHead(200).end(); });
    // The session opens with the token; reading it for the DELETE fails.
    const proxy = await opened(upstream, async () => {
      if (unreadable) throw new Error('token file unreadable');
      return undefined;
    });
    unreadable = true;
    await expect(proxy.close()).resolves.toBeUndefined();
    expect(deletes).toBe(0);
  });
});
